#include "applicationcatalog.h"
 #include "searchpanel.h"
#include "shell/menubar/menubarwindow.h"
#include "shell/shellmotion.h"
#include "ui/dialogs/windowtransitions.h"
#include "shell/shellicons.h"
#include "shell/settings/shellpreferences.h"
#include "spotlightanswer.h"
#include "searchquery.h"
#include "rendering/nativewindows.h"
#include "ui/menus/liquidglassmenu.h"
#include "ui/dialogs/macdialog.h"
#include "ui/settings/textcontrols.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDirIterator>
#include <QDrag>
#include <QFileInfo>
#include <QGraphicsBlurEffect>
#include <QGraphicsEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImageReader>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMimeData>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUrl>
#include <QWheelEvent>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#endif

namespace {
// Keep the editor's native widget painting and input handling. Route its pixels
// through the same foreground texture as the rest of Spotlight.
class SpotlightEditorForeground final : public QGraphicsEffect {
public:
    explicit SpotlightEditorForeground(std::function<void(QImage, QPoint)> submit)
        : m_submit(std::move(submit)) {}
protected:
    void draw(QPainter *) override {
        QPoint offset;
        const QPixmap source = sourcePixmap(Qt::LogicalCoordinates, &offset, NoPad);
        if (!source.isNull())
            m_submit(source.toImage(), offset);
    }
private:
    std::function<void(QImage, QPoint)> m_submit;
};

constexpr int clipboardResultKind = 3;
constexpr int clipboardConsentKind = 4;
constexpr int clipboardClearKind = 5;
constexpr int inlineAnswerKind = 6;
constexpr int relatedSearchKind = 7;
constexpr auto clipboardCategory = "clipboard";
constexpr auto clipboardSearchPreference = "shell/search/clipboard";
constexpr auto clipboardRetentionPreference = "shell/search/clipboardRetention";
constexpr auto clearedClipboardIdsPreference = "shell/search/clearedClipboardIds";

QSet<QString> clearedClipboardIds() {
    const auto ids = ShellPreferences::instance()->value(clearedClipboardIdsPreference).toStringList();
    return QSet<QString>(ids.cbegin(), ids.cend());
}

bool clipboardSearchEnabled() {
    return ShellPreferences::instance()->value(clipboardSearchPreference).toBool();
}

qint64 clipboardRetentionMs() {
    constexpr qint64 hour = 60 * 60 * 1000;
    switch (ShellPreferences::instance()->value(clipboardRetentionPreference).toInt()) {
    case 0: return hour / 2;
    case 2: return 7 * 24 * hour;
    default: return 8 * hour;
    }
}

#ifdef Q_OS_WIN
QImage clipboardThumbnail(const winrt::Windows::ApplicationModel::DataTransfer::DataPackageView &content) {
    using winrt::Windows::Storage::Streams::DataReader;
    constexpr quint64 maximumBytes = 8 * 1024 * 1024;
    constexpr qint64 maximumPixels = 20 * 1024 * 1024;
    const QSize thumbnailBounds(128, 128);
    try {
        const auto stream = content.GetBitmapAsync().get().OpenReadAsync().get();
        const quint64 byteCount = stream.Size();
        if (byteCount == 0 || byteCount > maximumBytes)
            return {};
        const auto count = static_cast<uint32_t>(byteCount);
        DataReader data(stream.GetInputStreamAt(0));
        if (data.LoadAsync(count).get() != count)
            return {};
        QByteArray bytes(qsizetype(count), Qt::Uninitialized);
        const auto first = reinterpret_cast<uint8_t *>(bytes.data());
        data.ReadBytes(winrt::array_view<uint8_t>(first, first + count));
        QBuffer buffer(&bytes);
        if (!buffer.open(QIODevice::ReadOnly))
            return {};
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        if (size.isEmpty() || qint64(size.width()) * size.height() > maximumPixels)
            return {};
        if (size.width() > thumbnailBounds.width() || size.height() > thumbnailBounds.height())
            reader.setScaledSize(size.scaled(thumbnailBounds, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
        return reader.read();
    } catch (const winrt::hresult_error &) {
        return {};
    }
}
#endif
}

SearchPanel::ClipboardHistory SearchPanel::readClipboardHistory(const std::atomic_bool &canceled) {
#ifdef Q_OS_WIN
    using namespace winrt::Windows::ApplicationModel::DataTransfer;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        const auto uninitialize = qScopeGuard([] { winrt::uninit_apartment(); });
        if (canceled.load(std::memory_order_relaxed))
            return {};
        const auto history = Clipboard::GetHistoryItemsAsync().get();
        switch (history.Status()) {
        case ClipboardHistoryItemsResultStatus::ClipboardHistoryDisabled:
            return {{}, QStringLiteral("Windows 剪贴板历史记录未开启")};
        case ClipboardHistoryItemsResultStatus::AccessDenied:
            return {{}, QStringLiteral("Windows 拒绝了剪贴板历史记录访问")};
        case ClipboardHistoryItemsResultStatus::Success:
            break;
        default:
            return {{}, QStringLiteral("剪贴板历史记录不可用")};
        }
        ClipboardHistory result;
        for (const auto &item : history.Items()) {
            if (canceled.load(std::memory_order_relaxed))
                return {};
            try {
                const auto id = item.Id();
                if (id.empty())
                    continue;
                const auto timestamp = std::chrono::floor<std::chrono::milliseconds>(
                    winrt::clock::to_sys(item.Timestamp())).time_since_epoch().count();
                const auto content = item.Content();
                const bool hasText = content.Contains(StandardDataFormats::Text());
                const bool hasImage = content.Contains(StandardDataFormats::Bitmap());
                const bool hasRichText = content.Contains(StandardDataFormats::Html())
                    || content.Contains(StandardDataFormats::Rtf());
                if (!hasText && !hasImage && !hasRichText)
                    continue;
                const auto text = hasText ? content.GetTextAsync().get() : winrt::hstring{};
                const QString format = hasImage ? QStringLiteral("图像")
                    : hasRichText ? QStringLiteral("富文本") : QString{};
                result.items.append({QString::fromStdWString(std::wstring(id)),
                    QString::fromStdWString(std::wstring(text)), format,
                    hasImage ? clipboardThumbnail(content) : QImage{},
                    [reference = winrt::make_agile(item)]() -> QString {
                        try {
                            winrt::init_apartment(winrt::apartment_type::single_threaded);
                            const auto uninitialize = qScopeGuard([] { winrt::uninit_apartment(); });
                            switch (Clipboard::SetHistoryItemAsContent(reference.get())) {
                            case SetHistoryItemAsContentStatus::Success: return {};
                            case SetHistoryItemAsContentStatus::AccessDenied:
                                return QStringLiteral("Windows 拒绝了剪贴板历史记录访问");
                            case SetHistoryItemAsContentStatus::ItemDeleted:
                                return QStringLiteral("该剪贴板记录已被删除");
                            }
                        } catch (const winrt::hresult_access_denied &) {
                            return QStringLiteral("Windows 拒绝了剪贴板历史记录访问");
                        } catch (const winrt::hresult_error &) {
                        }
                        return QStringLiteral("无法恢复所选剪贴板记录");
                    }, timestamp});
            } catch (const winrt::hresult_error &) {
                // A history entry can disappear while its content is being read.
            }
        }
        return result;
    } catch (const winrt::hresult_access_denied &) {
        return {{}, QStringLiteral("Windows 拒绝了剪贴板历史记录访问")};
    } catch (const winrt::hresult_error &) {
        return {{}, QStringLiteral("剪贴板历史记录不可用")};
    }
#else
    Q_UNUSED(canceled);
    return {{}, QStringLiteral("剪贴板历史记录不可用")};
#endif
}

namespace {
constexpr int spotlightQuickButtonSpacing = 10;
constexpr int scopedSearchInset = 62;
constexpr int spotlightSearchInset = 18;
constexpr int spotlightSearchMinimum = 90;
constexpr int searchFieldIconSize = 25;
constexpr int searchFieldIconGap = 9;
constexpr int spotlightHeaderHeight = 56;
constexpr int filterBandHeight = 47;
constexpr int filterHeight = 26;
constexpr int filterGap = 8;
constexpr int resultSideMargin = 20;
constexpr int listSideMargin = 2;
constexpr int gridTopPadding = 11;
constexpr int gridRowSpacing = 10;
constexpr int gridSectionSpacing = 15;
constexpr int appsGridRowHeight = 92;
constexpr int filesGridRowHeight = 117;
constexpr int spotlightListRowHeight = 56;
constexpr int spotlightResultPadding = 10;
constexpr int spotlightSectionSpacing = 2;
constexpr int spotlightRelatedSearchRows = 3;
constexpr int actionSectionHeaderHeight = 34;
constexpr int suggestedActionCount = 5;
constexpr int resultResizeGripHeight = 7;
constexpr auto windowPlacementPreference = "shell/search/windowPlacements";

const QStringList &appBrowseFilters() {
    static const QStringList filters = {
        QStringLiteral("开发者工具"), QStringLiteral("社交"), QStringLiteral("效率与财务"),
        QStringLiteral("工具"), QStringLiteral("娱乐"), QStringLiteral("创意"),
        QStringLiteral("信息与阅读"), QStringLiteral("其他"),
    };
    return filters;
}
const QStringList &browseScopes() {
    static const QStringList scopes = {
        QStringLiteral("应用程序"), QStringLiteral("文件"), QStringLiteral("操作"),
        QLatin1String(clipboardCategory),
    };
    return scopes;
}

QString fileProvider(const QString &suffix) {
    if (suffix.isEmpty())
        return {};
#ifdef Q_OS_WIN
    const auto extension = QStringLiteral(".") + suffix;
    wchar_t name[256]{};
    DWORD size = DWORD(std::size(name));
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYAPPNAME,
                                    reinterpret_cast<LPCWSTR>(extension.utf16()), nullptr, name, &size)))
        return QString::fromWCharArray(name);
#endif
    const auto mime = QMimeDatabase().mimeTypeForFile(QStringLiteral("file.") + suffix,
                                                     QMimeDatabase::MatchExtension);
    return mime.isDefault() ? suffix.toUpper() : mime.comment();
}

struct SpotlightSpring {
    SpotlightSpring(qreal perceptualDuration, qreal bounce) {
        constexpr qreal fullTurn = 6.283185307179586;
        const qreal omega = fullTurn / perceptualDuration;
        const qreal dampingRatio = 1 - bounce;
        decay = omega * dampingRatio;
        frequency = omega * std::sqrt(1 - dampingRatio * dampingRatio);
        duration = std::log((1 + decay / frequency) / .001) / decay;
    }

    qreal residual(qreal seconds) const {
        if (seconds >= duration)
            return 0;
        const qreal angle = frequency * seconds;
        return std::exp(-decay * seconds) * (std::cos(angle) + decay / frequency * std::sin(angle));
    }

    qreal velocityResponse(qreal seconds) const {
        return std::exp(-decay * seconds) * std::sin(frequency * seconds) / frequency;
    }

    qreal velocity(qreal seconds, qreal displacement, qreal initialVelocity) const {
        const qreal response = velocityResponse(seconds);
        const qreal responseRate = std::exp(-decay * seconds) * std::cos(frequency * seconds)
            - decay * response;
        return initialVelocity * responseRate - displacement * (decay * decay + frequency * frequency) * response;
    }

    qreal decay, frequency, duration;
};

const SpotlightSpring &resultResizeSpring() {
    // SpotlightUIShared's default axis animation, for both expansion and collapse.
    static const SpotlightSpring spring(.30, .20);
    return spring;
}

std::array<qreal, 4> geometryComponents(const QRect &geometry) {
    return {qreal(geometry.x()), qreal(geometry.y()), qreal(geometry.width()), qreal(geometry.height())};
}

enum class SpotlightPhase { Invoke, Dismiss };

struct SpotlightLayerState {
    qreal scaleX = 1.;
    qreal scaleY = 1.;
    qreal opacity = 1.;
    qreal blur = 0.;
};

class SpotlightTransition final : public QtGlassFlowScene {
public:
    SpotlightTransition(QtGlassFlowScene& panel, const QRect &source, QScreen *output,
                        bool verticallyCollapsed, SpotlightPhase phase,
                        std::optional<SpotlightLayerState> previous)
        : m_source(source),
          m_layout(panel.glassLayout()),
          m_horizontalSpring(phase == SpotlightPhase::Invoke
                                 ? SpotlightSpring(.28, verticallyCollapsed ? .41 : .32)
                                 : SpotlightSpring(.45, .05)),
          m_verticalSpring(phase == SpotlightPhase::Invoke ? SpotlightSpring(.28, .32)
                                                            : m_horizontalSpring),
          m_initial(previous.value_or(phase == SpotlightPhase::Invoke
                                         ? SpotlightLayerState{1.12, verticallyCollapsed ? .95 : 1.12, 0.}
                                         : SpotlightLayerState{})),
          m_target(phase == SpotlightPhase::Invoke
                       ? SpotlightLayerState{}
                       : SpotlightLayerState{1.12, verticallyCollapsed ? .95 : 1.12, 0., blurRadius}) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                       | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        setObjectName(QStringLiteral("spotlightLiveTransition"));
        setProperty("windowTransitionsExcluded", true);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        copyTransitionMaterial(panel);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_DeleteOnClose);
        setFocusPolicy(Qt::NoFocus);

        const int blurMargin = qCeil(2 * qMax(m_initial.blur, m_target.blur));
        const int horizontalMargin = qCeil(source.width() * .07) + blurMargin;
        const int verticalMargin = qCeil(source.height() * .07) + blurMargin;
        const QRect area = source.adjusted(-horizontalMargin, -verticalMargin,
                                          horizontalMargin, verticalMargin);
        if (output) {
            winId();
            windowHandle()->setScreen(output);
        }
        setGeometry(area);
        m_scene.setSceneRect(QRectF(QPointF(), QSizeF(area.size())));
        seedTransitionBackdrop(panel);
        m_layer = m_scene.addPixmap(QPixmap::fromImage(panel.transitionInk()));
        m_layer->setTransformationMode(Qt::SmoothTransformation);
        m_layer->setPos(horizontalMargin, verticalMargin);
        qreal duration = qMax(m_alphaSpring.duration,
                              qMax(m_horizontalSpring.duration, m_verticalSpring.duration));
        if (blurMargin > 0) {
            m_blur = new QGraphicsBlurEffect;
            m_blur->setBlurHints(QGraphicsBlurEffect::QualityHint);
            m_layer->setGraphicsEffect(m_blur);
            duration = qMax(duration, m_blurSpring.duration);
        }

        m_animation.setStartValue(0.);
        m_animation.setEndValue(duration);
        m_animation.setDuration(qCeil(duration * 1000));
        connect(&m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &time) { updateLayer(time.toReal()); });
        updateLayer(0);
    }

    ~SpotlightTransition() override {
        NativeWindows::unregisterGlassWindow(internalWinId());
    }

    std::optional<SpotlightLayerState> stateFor(const QRect &source) const {
        if (source != m_source)
            return std::nullopt;
        return m_state;
    }

    void hold() {
        m_firstFrame.cancel();
        if (m_animation.state() == QAbstractAnimation::Running)
            m_animation.pause();
    }

    void start(std::function<void()> finished, std::function<void()> composed) {
        connect(&m_animation, &QVariantAnimation::finished, this, [this, finished = std::move(finished)] {
            if (finished)
                finished();
            close();
        });
        NativeWindows::registerGlassWindow(winId());
        show();
        NativeWindows::placeDragging(winId());
        const QPoint origin = mapToGlobal(QPoint());
        const int margin = backdropSamplingMargin();
        const QRect area = QRect(origin, size()).adjusted(-margin, -margin, margin, margin)
            .intersected(screen()->geometry());
        WindowTransitions::sampleBackdrop(this, area, devicePixelRatioF() * backdropRenderScale(),
            [this, bounds = area.translated(-origin)](const QImage& image) {
                setBackgroundImage(image, bounds);
            });
        m_firstFrame.wait(this, this, [this, composed = std::move(composed)] {
            if (composed)
                composed();
            m_animation.start();
        });
    }

protected:
    void paintOverlay(QPainter &painter) override {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        m_scene.render(&painter, QRectF(rect()), m_scene.sceneRect());
    }

private:
    void updateLayer(qreal seconds) {
        const auto interpolate = [seconds](qreal initial, qreal target, const SpotlightSpring &spring) {
            return target + (initial - target) * spring.residual(seconds);
        };
        m_state.scaleX = interpolate(m_initial.scaleX, m_target.scaleX, m_horizontalSpring);
        m_state.scaleY = interpolate(m_initial.scaleY, m_target.scaleY, m_verticalSpring);
        m_state.opacity = qBound(0., interpolate(m_initial.opacity, m_target.opacity, m_alphaSpring), 1.);
        m_state.blur = qMax(0., interpolate(m_initial.blur, m_target.blur, m_blurSpring));
        const QPointF pivot = m_layer->boundingRect().center();
        QTransform transform;
        transform.translate(pivot.x(), pivot.y());
        transform.scale(m_state.scaleX, m_state.scaleY);
        transform.translate(-pivot.x(), -pivot.y());
        m_layer->setTransform(transform);
        m_layer->setOpacity(m_state.opacity);
        const auto origin = m_layer->pos();
        setTransitionLayout(m_layout, transform * QTransform::fromTranslate(origin.x(), origin.y()));
        setGlassPresentationOpacity(float(m_state.opacity));
        setSpotlightTransitionBlur(float(m_state.blur));
        if (m_blur)
            m_blur->setBlurRadius(m_state.blur * devicePixelRatioF());
        update();
    }

    static constexpr int blurRadius = 25;
    const QRect m_source;
    const GlassLayout m_layout;
    const SpotlightSpring m_horizontalSpring;
    const SpotlightSpring m_verticalSpring;
    const SpotlightSpring m_alphaSpring{.28, .41};
    const SpotlightSpring m_blurSpring{.51, .05};
    const SpotlightLayerState m_initial;
    const SpotlightLayerState m_target;
    SpotlightLayerState m_state;
    QGraphicsScene m_scene;
    QGraphicsPixmapItem *m_layer = nullptr;
    QGraphicsBlurEffect *m_blur = nullptr;
    QVariantAnimation m_animation;
    WindowTransitions::FrameGate m_firstFrame;
};
}

SearchPanel::SearchPanel(ApplicationCatalog *apps, std::function<void(const QString &)> action,
                         MenuBarWindow *menuBar)
    : ShellSurface("desktopSpotlight", true), m_apps(apps), m_menuBar(menuBar),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("聚焦搜索与启动台"));
    setProperty("windowTransitionsExcluded", true);
    enableShapeInput();
    setGlassObjectContinuousCorners(0, true);
    setDismissOnOutside(true);
    for (int i = 0; i < 4; ++i) {
        m_quickObjects.append(addGlassObject({}, {}));
        // Spotlight's omitted cornerRadius uses Capsule with the default
        // RoundedCornerStyle.continuous (26B131, 0x2adf1123c / 0x2adf127a0).
        setGlassObjectContinuousCorners(m_quickObjects.back(), true);
    }
    const auto resizeDuration = qCeil(resultResizeSpring().duration * 1000);
    m_resultResize.setDuration(resizeDuration);
    m_resultResize.setStartValue(0.0);
    m_resultResize.setEndValue(resizeDuration / 1000.0);
    connect(&m_resultResize, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const auto &spring = resultResizeSpring();
        const qreal seconds = value.toReal();
        if (seconds >= spring.duration) {
            if (geometry() != m_resultResizeTarget)
                applyResultGeometry(m_resultResizeTarget);
            return;
        }
        const auto target = geometryComponents(m_resultResizeTarget);
        std::array<int, 4> frame;
        for (size_t axis = 0; axis < frame.size(); ++axis) {
            const qreal displacement = m_resultResizeStart[axis] - target[axis];
            frame[axis] = qRound(target[axis] + displacement * spring.residual(seconds)
                + m_resultResizeVelocity[axis] * spring.velocityResponse(seconds));
        }
        const QRect area(frame[0], frame[1], frame[2], frame[3]);
        if (geometry() != area)
            applyResultGeometry(area);
    });
    connect(&m_resultResize, &QVariantAnimation::finished, this, [this] {
        setSpotlightShapeSmoothness(0.f);
        if (m_revealSelection)
            ensureSelectedVisible();
    });
    m_resultFade.setStartValue(0.);
    m_resultFade.setEndValue(1.);
    m_resultFade.setDuration(ShellMotion::duration("motion.searchResultsMs"));
    m_resultFade.setEasingCurve(ShellMotion::curve("out"));
    connect(&m_resultFade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_resultOpacity = v.toReal();
        update();
    });
    m_search = new AppText::LineEdit(this);
    m_searchForeground = new SpotlightEditorForeground([this](QImage ink, QPoint offset) {
        if (m_searchInk == ink && m_searchInk.devicePixelRatio() == ink.devicePixelRatio()
            && m_searchInkOffset == offset)
            return;
        m_searchInk = std::move(ink);
        m_searchInkOffset = offset;
        update();
    });
    m_search->setGraphicsEffect(m_searchForeground);
    m_resultScrollBar = new QScrollBar(Qt::Vertical, this);
    m_resultScrollBar->setFocusPolicy(Qt::NoFocus);
    m_resultScrollBar->setAccessibleName(QStringLiteral("搜索结果"));
    m_resultScrollBar->setSingleStep(24);
    m_resultScrollBar->setStyleSheet(QStringLiteral(
        "QScrollBar:vertical { background: transparent; border: 0; margin: 4px 3px 4px 7px; }"
        "QScrollBar::handle:vertical { background: rgba(126,126,134,145); min-height: 26px; border-radius: 3px; }"
        "QScrollBar::handle:vertical:hover { background: rgba(126,126,134,210); }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"));
    m_resultScrollBar->hide();
    connect(m_resultScrollBar, &QScrollBar::valueChanged, this, [this](int value) {
        m_scroll = value;
        m_revealSelection = false;
        update();
    });
    m_search->setObjectName("spotlightSearch");
    m_search->setAccessibleName(QStringLiteral("聚焦搜索"));
    m_search->setPlaceholderText(QStringLiteral("聚焦搜索"));
    m_search->setClearButtonEnabled(true);
    QFont f = font();
    f.setPixelSize(24);
    m_search->setFont(f);
    const auto synchronizeEditorInk = [this] {
        m_search->setStyleSheet(QStringLiteral("QLineEdit { border:none;background:transparent;color:%1;"
            "padding:0px;selection-background-color:#0a84ff;selection-color:white; }").arg(ink().name()));
    };
    synchronizeEditorInk();
    connect(this, &QtGlassFlowScene::darkModeChanged, this, synchronizeEditorInk);
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        m_scroll = 0;
        m_selected = 0;
        m_selectionExplicit = false;
        scheduleFileContents();
        rebuild(false);
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (!compact())
            activateResult(m_selected);
    });
    connect(apps, &ApplicationCatalog::changed, this, [this] { rebuild(); });
    connect(&m_fileWorker, &QFutureWatcherBase::finished, this, [this] {
        m_fileIndexBusy = false;
        if (!m_fileCancel->load(std::memory_order_relaxed) && !m_fileWorker.isCanceled()) {
            m_files = m_fileWorker.result();
            setProperty("fileIndexCount", m_files.size());
            scheduleFileContents();
            rebuild();
        }
        if (m_fileIndexRestart && isVisible())
            ensureFileIndex();
    });
    m_contentDelay.setSingleShot(true);
    m_contentDelay.setInterval(120);
    connect(&m_contentDelay, &QTimer::timeout, this, &SearchPanel::searchFileContents);
    connect(&m_contentWorker, &QFutureWatcherBase::finished, this, [this] {
        const auto request = std::exchange(m_contentRequest, {});
        if (request && !request->load(std::memory_order_relaxed) && canSearchFileContents()) {
            m_contentFiles = m_contentWorker.result();
            rebuild();
        } else if (canSearchFileContents() && !m_contentDelay.isActive()) {
            m_contentDelay.start();
        }
    });
    m_clipboardExpiry.setSingleShot(true);
    m_clipboardExpiry.setTimerType(Qt::PreciseTimer);
    connect(&m_clipboardExpiry, &QTimer::timeout, this, [this] { rebuild(); });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == ShellPreferences::spotlightScaleKey || key == ShellPreferences::launchpadScaleKey) {
                    if (isVisible() && m_layoutDisplay) {
                        updateWindowGeometries(m_layoutDisplay);
                        updatePresentation();
                    }
                    return;
                }
                if (key == clipboardSearchPreference && clipboardMode() && isVisible()) {
                    updateClipboardAccess();
                    rebuild(false);
                    return;
                }
                if (key == "shell/search/directories") {
                    invalidateFileIndex();
                    return;
                }
                if ((m_launchpad || m_category == QStringLiteral("文件")) && key == viewStyleKey()) {
                    m_scroll = 0;
                    m_selectionVisible = false;
                    rebuild(false);
                    return;
                }
                if (key == "shell/iconStyle" || key == "shell/search/categories"
                    || (scoped() && key == "shell/recent")
                    || ((key == clearedClipboardIdsPreference || key == clipboardRetentionPreference)
                        && clipboardMode()))
                    rebuild();
            });
}
SearchPanel::~SearchPanel() {
    clearClipboardHistory();
    delete m_transition.data();
    delete m_transitionCover.data();
    m_fileCancel->store(true, std::memory_order_relaxed);
    disconnect(&m_fileWorker, nullptr, this, nullptr);
    m_fileWorker.cancel();
    m_contentDelay.stop();
    if (m_contentRequest)
        m_contentRequest->store(true, std::memory_order_relaxed);
    disconnect(&m_contentWorker, nullptr, this, nullptr);
}
QVector<SearchPanel::FileEntry> SearchPanel::indexFiles(
    QStringList roots, std::shared_ptr<std::atomic_bool> canceled) {
    QVector<FileEntry> result;
    QSet<QString> seen;
    QHash<QString, QString> providers;
    QElapsedTimer clock;
    clock.start();
    const auto stopped = [&] {
        return canceled && canceled->load(std::memory_order_relaxed);
    };
    for (QString root : roots) {
        if (stopped() || clock.elapsed() >= 2000 || result.size() >= 16000)
            break;
        root = root.trimmed();
        if (root.isEmpty() || !QDir(root).exists())
            continue;
        QList<QString> dirs{root};
        while (!stopped() && !dirs.isEmpty() && result.size() < 16000 && clock.elapsed() < 2000) {
            const auto dir = dirs.takeFirst();
            QDirIterator it(dir,
                            QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
            while (!stopped() && result.size() < 16000 && clock.elapsed() < 2000 && it.hasNext()) {
                const QString file = it.next();
                const auto info = it.fileInfo();
                if (info.fileName().startsWith('.') || seen.contains(file))
                    continue;
                seen.insert(file);
                const QString suffix = info.suffix().toLower();
                if (!info.isDir() && !providers.contains(suffix))
                    providers.insert(suffix, fileProvider(suffix));
                result.append({file, info.fileName(), info.isDir(), info.isDir()
                    ? QStringLiteral("文件夹") : providers.value(suffix)});
                if (info.isDir())
                    dirs.append(file);
            }
        }
    }
    return result;
}
bool SearchPanel::isOutsidePressExempt(const QPoint &point) const {
    const auto *dialog = QApplication::activeModalWidget();
    if (dialog && dialog->parentWidget() == this && dialog->frameGeometry().contains(point))
        return true;
    return m_menuBar && m_menuBar->isItemAt("search", point);
}

void SearchPanel::open(bool launchpad, QScreen *target) {
    m_shortcutResume = {};
    open(launchpad, target, {});
}

void SearchPanel::toggleFromShortcut(QScreen *target) {
    if (isVisible() && !m_launchpad && !m_dismissing) {
        m_shortcutResume = scoped() || compact() ? SearchResume{}
            : SearchResume{m_search->text(), m_manualResultHeight};
        dismiss();
    } else {
        open(false, target, std::exchange(m_shortcutResume, SearchResume{}));
    }
}

void SearchPanel::open(bool launchpad, QScreen *target, const SearchResume &resume) {
    const bool wasVisible = isVisible();
    const auto* departing = static_cast<const SpotlightTransition*>(m_transition.data());
    const bool reversing = m_dismissing && (m_transitionCover || (departing && departing->hasCompleteFrame()));
    const bool animate = ShellMotion::duration("motion.windowOpenMs") > 0 && (!wasVisible || reversing);
    const QRect oldSource(mapToGlobal(QPoint()), size());
    std::optional<SpotlightLayerState> previous;
    if (animate) {
        ++m_invocationGeneration;
        disconnect(m_invocationFrame);
        holdTransitionForReplacement();
        if (m_transitionCover)
            previous = static_cast<SpotlightTransition *>(m_transitionCover.data())->stateFor(oldSource);
        m_dismissing = false;
    } else {
        cancelTransition();
    }
    m_resultResize.stop();
    m_resultFade.stop();
    m_resultOpacity = 1;
    setSpotlightShapeSmoothness(0.f);
    m_launchpad = launchpad;
    m_searchInk = {};
    m_searchInkWasPainted = false;
    m_searchForeground->setEnabled(true);
    m_searchForeground->update();
    setSpotlightCompositionEnabled(true);
    clearClipboardHistory();
    m_category.clear();
    m_filter.clear();
    m_unscopedQuery.clear();
    m_filterScroll = 0;
    m_selectionVisible = false;
    m_selectionExplicit = false;
    m_search->setReadOnly(false);
    m_search->setPlaceholderText(launchpad ? QStringLiteral("搜索应用程序") : QStringLiteral("聚焦搜索"));
    m_revealSelection = false;
    m_scroll = 0;
    m_selected = 0;
    {
        const QSignalBlocker blocker(m_search);
        m_search->setText(resume.query);
    }
    if (!target)
        target = QGuiApplication::primaryScreen();
    if (!target)
        return;
    const bool displayChanged = screen() != target;
    if (displayChanged)
        setScreen(target);
    m_windowDrag = WindowDrag::None;
    m_windowPlacementChanged = false;
    const QRect display = target->geometry();
    const QRect workArea = target->availableGeometry();
    m_panelAnchor = QPoint(workArea.left() + workArea.width() / 2,
                           display.top() + qRound(display.height() * 0.15));
    m_manualResultHeight = qBound(0, resume.resultHeight, workArea.height());
    const auto placement = ShellPreferences::instance()->value(windowPlacementPreference).toMap()
        .value(target->name()).toList();
    if (placement.size() == 2) {
        m_panelAnchor = display.topLeft() + QPoint(
            qBound(0, placement[0].toInt(), display.width()),
            qBound(0, placement[1].toInt(), display.height()));
    }
    updateWindowGeometries(target);
    if (animate) {
        m_invoking = true;
        setWindowOpacity(1. / 255);
        const auto generation = m_invocationGeneration;
        m_invocationFrame = connect(this, &QOpenGLWidget::frameSwapped, this,
            [this, oldSource, previous, generation] {
                if (generation != m_invocationGeneration || !m_invoking || !isVisible() || m_transition)
                    return;
                if (!hasCompleteFrame() || (m_search->isVisible() && !m_searchInkWasPainted))
                    return;
                disconnect(m_invocationFrame);
                const QRect source(mapToGlobal(QPoint()), size());
                auto *animation = new SpotlightTransition(*this, source, screen(), compact(),
                    SpotlightPhase::Invoke, oldSource == source ? previous : std::nullopt);
                m_transition = animation;
                animation->start([this] {
                    m_transition.clear();
                    m_invoking = false;
                    setWindowOpacity(1.);
                }, [this] {
                    delete m_transitionCover.data();
                });
            }, Qt::QueuedConnection);
    }
    present(compact() ? m_compactGeometry : expandedGeometry());
    layoutSurface();
    if (displayChanged && wasVisible)
        refreshDisplayBackdrop();
    m_search->setFocus();
    scheduleFileContents();
    if (!m_launchpad)
        ensureFileIndex();
    rebuild(false);
}
void SearchPanel::holdTransitionForReplacement() {
    auto *transition = static_cast<SpotlightTransition *>(m_transition.data());
    if (transition && transition->hasCompleteFrame()) {
        delete m_transitionCover.data();
        m_transitionCover = transition;
        transition->hold();
    } else {
        delete transition;
    }
    m_transition.clear();
}

void SearchPanel::cancelTransition() {
    ++m_invocationGeneration;
    disconnect(m_invocationFrame);
    delete m_transition.data();
    delete m_transitionCover.data();
    m_dismissing = false;
    if (std::exchange(m_invoking, false) || windowOpacity() < 1.)
        setWindowOpacity(1.);
}

void SearchPanel::dismiss() {
    if (!isVisible() || m_dismissing)
        return;
    m_dismissing = true;
    LiquidGlassMenu::dismissHostedBy(this);
    m_resultResize.stop();
    m_resultFade.stop();

    if (clipboardMode() || !ShellMotion::duration("motion.windowCloseMs") || !isValid() || !hasCompleteFrame()) {
        hide();
        return;
    }

    ++m_invocationGeneration;
    disconnect(m_invocationFrame);
    const QRect source(mapToGlobal(QPoint()), size());
    holdTransitionForReplacement();
    const auto previous = m_transitionCover
        ? static_cast<SpotlightTransition *>(m_transitionCover.data())->stateFor(source)
        : std::nullopt;
    auto *animation = new SpotlightTransition(*this, source, screen(), compact(), SpotlightPhase::Dismiss, previous);
    m_transition = animation;
    animation->start({}, [this] {
        delete m_transitionCover.data();
        m_dismissing = false;
        m_invoking = false;
        hide();
    });
    QTimer::singleShot(350, this, [this, guard = QPointer<SpotlightTransition>(animation)] {
        if (m_dismissing && guard && m_transition == guard.data())
            hide();
    });
}
void SearchPanel::hideEvent(QHideEvent *event) {
    m_windowDrag = WindowDrag::None;
    m_windowPlacementChanged = false;
    unsetCursor();
    m_contentDelay.stop();
    if (m_contentRequest)
        m_contentRequest->store(true, std::memory_order_relaxed);
    m_contentFiles.clear();
    m_resultResize.stop();
    m_resultFade.stop();
    setSpotlightShapeSmoothness(0.f);
    m_resultOpacity = 1.;
    if (m_invoking || m_dismissing)
        cancelTransition();
    if (clipboardMode()) {
        clearClipboardHistory();
        m_results.clear();
        m_hits.clear();
        m_pressedResult = {};
        m_resultPressActive = false;
        const QSignalBlocker blocker(m_search);
        m_search->clear();
    }
    ShellSurface::hideEvent(event);
}

bool SearchPanel::clipboardMode() const {
    return m_category == QLatin1String(clipboardCategory);
}

void SearchPanel::clearClipboardHistory() {
    m_clipboardExpiry.stop();
    if (m_clipboardRequest)
        m_clipboardRequest->store(true, std::memory_order_relaxed);
    m_clipboardRequest.reset();
    m_clipboardItems.clear();
    m_clipboardMessage.clear();
}

void SearchPanel::selectCategory(const QString &category) {
    const bool wasClipboard = clipboardMode();
    const bool wasScoped = scoped();
    const bool applications = category == browseScopes().constFirst();
    const QString nextScope = applications ? QString{} : category;
    if (m_launchpad == applications && m_category == nextScope)
        return;

    if (!wasScoped)
        m_unscopedQuery = m_search->text();
    m_launchpad = applications;
    m_category = nextScope;
    m_filter.clear();
    m_filterScroll = 0;
    m_scroll = 0;
    m_selected = 0;
    m_selectionVisible = false;
    m_selectionExplicit = false;
    m_pressedResult = {};
    m_resultPressActive = false;
    {
        const QSignalBlocker blocker(m_search);
        if (!scoped())
            m_search->setText(m_unscopedQuery);
        else if (wasClipboard || clipboardMode())
            m_search->clear();
    }
    if (wasClipboard)
        clearClipboardHistory();
    if (clipboardMode()) {
        updateClipboardAccess();
    } else {
        m_search->setReadOnly(false);
        m_search->setPlaceholderText(m_launchpad ? QStringLiteral("搜索应用程序")
            : m_category == QStringLiteral("文件") ? QStringLiteral("搜索文件")
            : m_category == QStringLiteral("操作") ? QStringLiteral("搜索操作")
            : QStringLiteral("聚焦搜索"));
    }
    if (m_category == QStringLiteral("文件") || !scoped())
        ensureFileIndex();
    scheduleFileContents();
    rebuild(false);
    m_search->setFocus();
}

void SearchPanel::selectFilter(const QString &filter) {
    m_filter = m_filter == filter ? QString{} : filter;
    m_scroll = 0;
    m_selected = 0;
    m_selectionVisible = false;
    rebuild(false);
}

QString SearchPanel::viewStyleKey() const {
    return m_launchpad ? QStringLiteral("shell/search/appsListView") : QStringLiteral("shell/search/filesListView");
}
bool SearchPanel::scoped() const {
    return m_launchpad || !m_category.isEmpty();
}
bool SearchPanel::gridMode() const {
    return (m_launchpad || m_category == QStringLiteral("文件"))
        && !ShellPreferences::instance()->value(viewStyleKey(), false).toBool();
}
bool SearchPanel::showsFilters() const {
    if (m_launchpad)
        return m_search->text().trimmed().isEmpty() || !m_filter.isEmpty();
    return m_category == QStringLiteral("文件") || (!scoped() && !m_filterChoices.isEmpty());
}
bool SearchPanel::showsViewOptions() const {
    return m_launchpad || m_category == QStringLiteral("文件") || clipboardMode();
}
void SearchPanel::openViewOptions(const QRectF &anchor) {
    auto *menu = LiquidGlassMenu::reusable(this, QStringLiteral("spotlightViewOptions"));
    if (!menu)
        return;
    if (clipboardMode()) {
        auto *clear = menu->addAction(QStringLiteral("清除剪贴板历史…"));
        clear->setEnabled(clipboardSearchEnabled() && !m_clipboardItems.isEmpty());
        connect(clear, &QAction::triggered, menu, [this] { clearClipboardResults(); });
    } else {
        menu->addAction(QStringLiteral("显示内容为"))->setEnabled(false);
        const QString key = viewStyleKey();
        const bool list = !gridMode();
        for (const bool listView : {false, true}) {
            auto *action = menu->addAction(listView ? QStringLiteral("列表") : QStringLiteral("网格"));
            action->setCheckable(true);
            action->setChecked(listView == list);
            connect(action, &QAction::triggered, menu, [this, key, listView] {
                ShellPreferences::instance()->setValue(key, listView);
            });
        }
    }
    const QRect control(mapToGlobal(anchor.topLeft().toPoint()), anchor.size().toSize());
    menu->popup(mapToGlobal(anchor.bottomRight().toPoint()) - QPoint(menu->sizeHint().width(), 0), control);
}

void SearchPanel::clearClipboardResults() {
    if (!clipboardMode() || !isVisible() || !clipboardSearchEnabled() || m_clipboardItems.isEmpty())
        return;

    // Capture the current snapshot before entering the modal event loop.
    QStringList ids;
    ids.reserve(m_clipboardItems.size());
    for (const auto &entry : m_clipboardItems)
        ids.append(entry.id);
    if (!MacMessageDialog::confirm(this, QStringLiteral("从“聚焦”清除剪贴板历史？"),
            QStringLiteral("剪贴板历史将从此设备的“聚焦”搜索结果中移除。"),
            QStringLiteral("清除"), true, MacMessageDialog::Symbol::Trash))
        return;
    if (clipboardMode() && isVisible() && clipboardSearchEnabled()) {
        m_pressedResult = {};
        m_resultPressActive = false;
        ShellPreferences::instance()->setValue(clearedClipboardIdsPreference, ids);
    }
}

void SearchPanel::updateClipboardAccess() {
    const bool enabled = clipboardSearchEnabled();
    m_search->setReadOnly(!enabled);
    m_search->setPlaceholderText(enabled ? QStringLiteral("搜索剪贴板历史")
                                        : QStringLiteral("剪贴板"));
    m_scroll = 0;
    m_selected = 0;
    if (enabled) {
        loadClipboardHistory();
    } else {
        clearClipboardHistory();
        m_pressedResult = {};
        m_resultPressActive = false;
        const QSignalBlocker blocker(m_search);
        m_search->clear();
    }
}

void SearchPanel::loadClipboardHistory() {
    clearClipboardHistory();
    if (!clipboardSearchEnabled())
        return;
    m_clipboardRequest = std::make_shared<std::atomic_bool>(false);
    const auto request = m_clipboardRequest;
    auto *watcher = new QFutureWatcher<ClipboardHistory>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request] {
        watcher->deleteLater();
        if (request != m_clipboardRequest || !clipboardMode() || !isVisible())
            return;
        ClipboardHistory history = watcher->result();
        m_clipboardRequest.reset();
        m_clipboardItems = std::move(history.items);
        m_clipboardMessage = std::move(history.error);
        rebuild();
    });
    watcher->setFuture(QtConcurrent::run([request] { return readClipboardHistory(*request); }));
}

QStringList SearchPanel::fileSearchRoots() {
    QStringList roots;
    const QString configured =
        ShellPreferences::instance()->value("shell/search/directories").toString();
    if (!configured.trimmed().isEmpty())
        roots = configured.split(';', Qt::SkipEmptyParts);
    else
        for (auto location :
             {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation,
              QStandardPaths::DownloadLocation})
            roots.append(QStandardPaths::writableLocation(location));
    return roots;
}

void SearchPanel::ensureFileIndex() {
    if (!isVisible() || m_launchpad || m_fileIndexBusy || (!m_files.isEmpty() && !m_fileIndexRestart))
        return;
    const auto roots = fileSearchRoots();
    m_fileCancel = std::make_shared<std::atomic_bool>(false);
    m_fileIndexRestart = false;
    m_fileIndexBusy = true;
    const auto canceled = m_fileCancel;
    m_fileWorker.setFuture(QtConcurrent::run([roots, canceled] { return indexFiles(roots, canceled); }));
}
void SearchPanel::invalidateFileIndex() {
    m_fileCancel->store(true, std::memory_order_relaxed);
    m_fileIndexRestart = true;
    m_files.clear();
    setProperty("fileIndexCount", 0);
    scheduleFileContents();
    ensureFileIndex();
    rebuild();
}

bool SearchPanel::canSearchFileContents() const {
    const QString query = m_search->text().trimmed();
    return isVisible() && !m_launchpad && !query.isEmpty()
        && (m_category == QStringLiteral("文件")
            || (m_category.isEmpty() && SpotlightAnswer::evaluate(query).isEmpty()));
}

void SearchPanel::scheduleFileContents() {
    m_contentDelay.stop();
    m_contentFiles.clear();
    if (m_contentRequest)
        m_contentRequest->store(true, std::memory_order_relaxed);
    if (canSearchFileContents())
        m_contentDelay.start();
}

void SearchPanel::searchFileContents() {
    if (m_contentRequest || !canSearchFileContents())
        return;
    const DesktopSearch::Query query(m_search->text(), DesktopSearch::Query::Syntax::Spotlight);
    if (!query.needsMetadata())
        return;
    const auto roots = fileSearchRoots();
    const auto candidates = m_files;
    m_contentRequest = std::make_shared<std::atomic_bool>(false);
    const auto request = m_contentRequest;
    m_contentWorker.setFuture(QtConcurrent::run([query, roots, candidates, request] {
        constexpr qsizetype maxMatches = 600;
        const auto canceled = [&] { return request->load(std::memory_order_relaxed); };
        QVector<FileEntry> matches;
        QSet<QString> indexed;
        QHash<QString, QString> providers;
        const auto paths = DesktopSearch::indexedContentPaths(roots, query, true, maxMatches, *request);
        for (const auto &path : paths) {
            if (canceled())
                return QVector<FileEntry>{};
            const QFileInfo file(path);
            if (!file.isFile() || file.isHidden() || file.fileName().startsWith('.'))
                continue;
            const QString suffix = file.suffix().toLower();
            if (!providers.contains(suffix))
                providers.insert(suffix, fileProvider(suffix));
            indexed.insert(DesktopSearch::pathKey(path));
            matches.append({path, file.fileName(), false, providers.value(suffix)});
        }
        QElapsedTimer elapsed;
        elapsed.start();
        for (const auto &candidate : candidates) {
            if (canceled() || elapsed.elapsed() >= 1400 || matches.size() >= maxMatches)
                break;
            if (indexed.contains(DesktopSearch::pathKey(candidate.path)))
                continue;
            const QFileInfo file(candidate.path);
            if (query.matchName(candidate.name, candidate.folder) == DesktopSearch::NoMatch && query.matchesLocalFile(file))
                matches.append(candidate);
        }
        return matches;
    }));
}

void SearchPanel::setQuery(const QString &q) {
    if (m_invoking)
        cancelTransition();
    m_search->setText(q);
}
void SearchPanel::rebuild(bool keepSelection) {
    Result previous = keepSelection ? m_results.value(m_selected) : Result{};
    if (!m_selectionExplicit && previous.kind == relatedSearchKind) {
        previous = {};
        m_selected = 0;
    }
    m_hits.clear();
    m_results.clear();
    m_filterChoices = m_launchpad ? appBrowseFilters() : QStringList{};
    m_suggestionCount = 0;
    m_firstRelatedResult = -1;
    const QString query = m_search->text().trimmed();
    const QString answer = !m_launchpad && m_category.isEmpty() ? SpotlightAnswer::evaluate(query) : QString{};
    m_search->setAccessibleDescription(answer);
    if (!answer.isEmpty()) {
        m_results.append({answer, {}, query, {}, inlineAnswerKind});
        m_selected = 0;
        m_scroll = 0;
        m_revealSelection = false;
        setProperty("spotlightResultCount", m_results.size());
        updatePresentation();
        update();
        return;
    }
    const QStringList words = query.split(' ', Qt::SkipEmptyParts);
    const QStringList recent = ShellPreferences::instance()->value("shell/recent").toStringList();
    const auto addFilter = [this](const QString &filter) {
        if (!filter.isEmpty() && m_filterChoices.size() < 12 && !m_filterChoices.contains(filter))
            m_filterChoices.append(filter);
    };
    if (clipboardMode() && !clipboardSearchEnabled()) {
        m_results.append({QStringLiteral("允许剪贴板的搜索结果"),
                          QStringLiteral("“聚焦”可搜索和显示你拷贝到剪贴板的项目。搜索结果中可能会出现个人和敏感信息。"),
                          QStringLiteral("allowClipboardSearch"), {}, clipboardConsentKind});
        m_results.append({QStringLiteral("聚焦设置…"), {}, QStringLiteral("settings:Windows"), {}, 2});
    } else if (clipboardMode()) {
        const auto clearedIds = clearedClipboardIds();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 retention = clipboardRetentionMs();
        qint64 nextExpiry = std::numeric_limits<qint64>::max();
        bool hasHistory = false;
        for (const auto &entry : m_clipboardItems) {
            const qint64 expiresAt = entry.timestampMs + retention;
            if (expiresAt <= now || clearedIds.contains(entry.id))
                continue;
            nextExpiry = qMin(nextExpiry, expiresAt);
            hasHistory = true;
            if (std::all_of(words.cbegin(), words.cend(), [&entry](const QString &word) {
                    return entry.text.contains(word, Qt::CaseInsensitive)
                        || entry.format.contains(word, Qt::CaseInsensitive);
                })) {
                QString title = entry.text.left(512).simplified();
                if (title.isEmpty())
                    title = entry.format.isEmpty() ? QStringLiteral("空白文本") : entry.format;
                m_results.append({title, title == entry.format ? QString{} : entry.format,
                                  entry.id, entry.thumbnail, clipboardResultKind});
            }
        }
        if (hasHistory && isVisible())
            m_clipboardExpiry.start(int(qMin<qint64>(nextExpiry - now, std::numeric_limits<int>::max())));
        else
            m_clipboardExpiry.stop();
        if (!m_clipboardMessage.isEmpty() || (!m_clipboardRequest && !hasHistory))
            m_results.append({QStringLiteral("打开 Windows 剪贴板历史"),
                              m_clipboardMessage.isEmpty() ? QStringLiteral("没有可显示的记录")
                                                           : m_clipboardMessage,
                              QStringLiteral("clipboard"), {}, 2});
        if (hasHistory && query.isEmpty())
            m_results.append({QStringLiteral("清除剪贴板历史"), {},
                              QStringLiteral("clearClipboardResults"), {}, clipboardClearKind});
    }
    const auto syntax = m_launchpad ? DesktopSearch::Query::Syntax::ApplicationName
                                    : DesktopSearch::Query::Syntax::Spotlight;
    const DesktopSearch::Query terms(query, syntax);
    if (!clipboardMode() && m_category != "文件" && m_category != "操作") {
        const int limit = m_launchpad ? qMax(1, int(m_apps->applications().size())) : 220;
        auto list = m_apps->search(terms, m_launchpad ? m_filter : QString{}, limit);
        if (m_launchpad && query.isEmpty()) {
            QCollator collator;
            collator.setNumericMode(true);
            collator.setCaseSensitivity(Qt::CaseInsensitive);
            std::stable_sort(list.begin(), list.end(), [&collator](const auto &a, const auto &b) {
                return collator.compare(a.name, b.name) < 0;
            });
        }
        if (m_launchpad && m_filter.isEmpty() && query.isEmpty()) {
            const int columns = gridMode() ? 7 : 5;
            for (const auto &id : recent) {
                const auto app = std::find_if(list.cbegin(), list.cend(),
                    [&id](const auto &candidate) { return candidate.id == id; });
                if (app != list.cend()) {
                    m_results.append({app->name, app->category, app->id, ShellIcons::dockIcon(*app), 0, app->folder, true});
                    if (++m_suggestionCount == columns)
                        break;
                }
            }
        }
        for (const auto &app : list) {
            if (!m_launchpad && !query.isEmpty())
                addFilter(app.name);
            if (m_launchpad || m_filter.isEmpty() || app.name == m_filter)
                m_results.append({app.name, app.category, app.id,
                                  m_launchpad ? ShellIcons::dockIcon(app) : app.icon, 0, app.folder});
        }
    }
    if (!m_launchpad && (!query.isEmpty() || m_category == "文件") &&
        (m_category.isEmpty() || m_category == "文件")) {
        QList<QPair<DesktopSearch::NameMatch, const FileEntry *>> files;
        QSet<QString> displayed;
        const auto consider = [&](const FileEntry &file, bool fromContents) {
            auto score = terms.matchName(file.name, file.folder);
            if (score == DesktopSearch::NoMatch) {
                if (!fromContents)
                    return;
                score = DesktopSearch::Contents;
            }
            if (m_category == QStringLiteral("文件"))
                addFilter(file.provider);
            if (!m_filter.isEmpty() && file.provider != m_filter)
                return;
            const QString key = DesktopSearch::pathKey(file.path);
            if (!displayed.contains(key)) {
                displayed.insert(key);
                files.append({score, &file});
            }
        };
        for (const auto &file : std::as_const(m_files))
            consider(file, false);
        for (const auto &file : std::as_const(m_contentFiles))
            consider(file, true);
        const auto count = qMin<qsizetype>(60, files.size());
        std::partial_sort(files.begin(), files.begin() + count, files.end(), [](const auto &a, const auto &b) {
            if (a.first != b.first)
                return a.first < b.first;
            const int byName = a.second->name.compare(b.second->name, Qt::CaseInsensitive);
            return byName == 0 ? a.second->path < b.second->path : byName < 0;
        });
        static const QImage folderIcon(":/desktop/folder.png");
        static const QImage fileIcon(":/desktop/application.png");
        for (qsizetype i = 0; i < count; ++i) {
            const auto &file = *files[i].second;
            m_results.append({file.name, QFileInfo(file.path).absolutePath(), file.path,
                              file.folder ? folderIcon : fileIcon, 1, file.folder});
        }
    }
    if (!m_launchpad && (m_category == "操作" || (m_category.isEmpty() && m_filter.isEmpty()))) {
        for (const auto &pair : QList<QPair<QString, QString>>{{"系统设置", "settings"},
                                                               {"添加小组件", "library"},
                                                               {"控制中心", "panel:control"},
                                                               {"通知中心", "notifications"},
                                                               {"调度中心", "overview"},
                                                               {"显示桌面", "showDesktop"},
                                                               {"任务管理器", "taskmanager"}}) {
            bool match = !query.isEmpty() || m_category == "操作";
            for (const auto &word : words)
                if (!pair.first.contains(word, Qt::CaseInsensitive))
                    match = false;
            if (match)
                m_results.append({pair.first, QStringLiteral("系统操作"), pair.second,
                                  QImage(":/desktop/settings.png"), 2});
        }
    }
    if (!query.isEmpty() && m_filter.isEmpty()) {
        const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(query));
        if (!scoped()) {
            m_firstRelatedResult = int(m_results.size());
            const bool cloudAvailable = !ApplicationCatalog::iCloudDriveFolder().isEmpty();
            m_results.append({QStringLiteral("搜索“iCloud云盘”"),
                              !cloudAvailable ? QStringLiteral("iCloud 云盘不可用") : QString{},
                              QStringLiteral("finder:search-icloud:") + query, {}, relatedSearchKind,
                              false, false, cloudAvailable && bool(m_action)});
            m_results.append({QStringLiteral("在文件资源管理器中搜索"), {},
                              QStringLiteral("finder:search:") + query,
                              QImage(":/desktop/finder.png"), relatedSearchKind,
                              false, false, bool(m_action)});
            m_results.append({QStringLiteral("搜索网页"), {},
                              QStringLiteral("https://www.bing.com/search?q=") + encoded,
                              {}, relatedSearchKind});
        } else if (m_launchpad && m_results.isEmpty()) {
            m_firstRelatedResult = 0;
            m_results.append({QStringLiteral("搜索 Microsoft Store"), {},
                              QStringLiteral("ms-windows-store://search/?query=") + encoded,
                              {}, relatedSearchKind});
        }
    }
    if (!keepSelection && !scoped())
        m_selectionVisible = !query.isEmpty();
    if (!previous.id.isEmpty()) {
        for (qsizetype i = 0; i < m_results.size(); ++i) {
            if (m_results[i].id == previous.id && m_results[i].kind == previous.kind
                && m_results[i].suggested == previous.suggested) {
                m_selected = int(i);
                break;
            }
        }
    }
    m_selected = qBound(0, m_selected, qMax(0, int(m_results.size()) - 1));
    if (!m_results.isEmpty() && !m_results[m_selected].available) {
        const auto available = std::find_if(m_results.cbegin(), m_results.cend(),
            [](const Result &result) { return result.available; });
        if (available != m_results.cend())
            m_selected = int(available - m_results.cbegin());
    }
    setProperty("spotlightResultCount", m_results.size());
    if (!keepSelection || compact() || m_results.isEmpty())
        m_revealSelection = false;
    updatePresentation();
    update();
}
void SearchPanel::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (m_search->isVisible() && !m_searchInk.isNull()) {
        p.save();
        p.setClipRect(m_search->geometry());
        p.drawImage(m_search->pos() + m_searchInkOffset, m_searchInk);
        m_searchInkWasPainted = true;
        p.restore();
    }
    m_hits.clear();
    const qreal expansion = resultExpansion();
    const QRectF back(qMin(17, width()), 12, 34, 30);
    if (scoped()) {
        glyph(p, QRectF(back.center() - QPointF(10, 10), QSizeF(20, 20)), "back", ink());
        addHit(back, QStringLiteral("browse:back"), QStringLiteral("返回聚焦搜索"),
               [this] { selectCategory({}); });
    }
    glyph(p, QRectF(searchIconInset(), 16, searchFieldIconSize, searchFieldIconSize),
          "search", mutedInk());
    if (showsViewOptions()) {
        const QRectF options(width() - 44, 10.5, 23, 34);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(ink());
        for (const int offset : {-5, 0, 5})
            p.drawEllipse(options.center() + QPointF(offset, 0), 1.25, 1.25);
        p.restore();
        addHit(options, QStringLiteral("browse:options"), QStringLiteral("显示选项"),
               [this, options] { openViewOptions(options); });
    }
    if (hasInlineAnswer()) {
        const QRectF rect = inlineAnswerRect();
        constexpr int pixels = 24;
        QFont answerFont = font();
        answerFont.setPixelSize(pixels);
        const QString& answer = m_results.constFirst().name;
        const QString display = QFontMetrics(answerFont).elidedText(
            QStringLiteral("= ") + answer, Qt::ElideMiddle, qFloor(rect.width()));
        label(p, rect, display, pixels, false, {}, Qt::AlignVCenter | Qt::AlignRight);
        addHit(rect, QStringLiteral("result:0"), answer, {});
        const QRectF copy(rect.right() + 8, rect.center().y() - 12, 24, 24);
        glyph(p, copy.adjusted(3, 3, -3, -3), QStringLiteral("copy"), mutedInk());
        addHit(copy, QStringLiteral("answer-copy"), QStringLiteral("拷贝结果"),
               [answer] { QGuiApplication::clipboard()->setText(answer); });
        return;
    }
    const qreal quickOpacity = 1. - expansion;
    if (quickOpacity > 0) {
        const QStringList ids = {"overview", "folder", "control", "copy"};
        const QStringList tips = {"应用程序", "文件", "操作", "剪贴板"};
        p.save();
        p.setOpacity(p.opacity() * quickOpacity);
        for (int i = 0; i < ids.size(); ++i) {
            const QRectF r = quickButtonRect(i);
            if (r.isEmpty())
                break;
            const qreal inset = qMin(14., r.width() / 4);
            glyph(p, r.adjusted(inset, inset, -inset, -inset), ids[i], mutedInk());
            if (compact()) {
                addHit(r, "quick:" + ids[i], tips[i], [this, i] { selectCategory(browseScopes().at(i)); });
            }
        }
        p.restore();
    }
    if (compact())
        return;
    if (height() > spotlightHeaderHeight) {
        QColor divider = mutedInk();
        divider.setAlpha(40);
        p.setPen(divider);
        p.drawLine(QPointF(resultSideMargin, spotlightHeaderHeight),
                   QPointF(width() - resultSideMargin, spotlightHeaderHeight));
    }

    m_filterScrollLimit = 0;
    if (showsFilters() && !m_filterChoices.isEmpty()) {
        const QRectF band(resultSideMargin, spotlightHeaderHeight + 11,
                          qMax(0, width() - 2 * resultSideMargin), filterHeight);
        if (!band.isEmpty()) {
            auto filterFont = font();
            filterFont.setPixelSize(13);
            const QFontMetrics metrics(filterFont);
            const qreal uniform = (band.width() - filterGap * (m_filterChoices.size() - 1))
                / m_filterChoices.size();
            const auto widthFor = [&](const QString &name) {
                const int fitted = metrics.horizontalAdvance(name) + 24;
                return m_launchpad && gridMode() ? qMax(qreal(fitted), uniform) : qreal(fitted);
            };
            qreal total = -filterGap;
            for (const auto &filter : std::as_const(m_filterChoices))
                total += widthFor(filter) + filterGap;
            m_filterScrollLimit = qMax(0, qCeil(total - band.width()));
            m_filterScroll = qMin(m_filterScroll, m_filterScrollLimit);
            qreal x = band.x() - m_filterScroll;
            p.save();
            p.setClipRect(band);
            for (const auto &filter : std::as_const(m_filterChoices)) {
                const qreal w = widthFor(filter);
                const QRectF chip(x, band.y(), w, band.height());
                if (chip.intersects(band)) {
                    button(p, chip, filter, m_filter == filter);
                    addHit(chip.intersected(band), QStringLiteral("filter:") + filter, filter,
                           [this, filter] { selectFilter(filter); });
                }
                x += w + filterGap;
            }
            p.restore();
        }
    }
    const QRectF clip = resultViewport();
    if (clip.isEmpty())
        return;
    p.save();
    p.setClipRect(clip);
    p.setOpacity(m_resultOpacity);
    const bool actionSections = showsActionSections();
    int first = 0;
    if (m_scroll > 0 && !actionSections && m_suggestionCount == 0 && m_firstRelatedResult < 0
        && !m_results.isEmpty()) {
        const int stride = resultHeight() + (gridMode() ? gridRowSpacing : 0);
        const qreal distance = qMax(0., clip.top() - resultCell(0).top());
        first = qFloor(distance / stride) * columnsFor(0);
    }
    for (int i = first; i < m_results.size(); ++i) {
        const QRectF cell = resultCell(i);
        if (actionSections && (i == 0 || i == suggestedActionCount)) {
            const QRectF header(resultSideMargin, cell.top() - actionSectionHeaderHeight,
                                qMax(0, width() - 2 * resultSideMargin), actionSectionHeaderHeight);
            if (header.intersects(clip)) {
                label(p, header.adjusted(0, 0, 0, -1),
                      i == 0 ? QStringLiteral("建议") : QStringLiteral("系统操作"),
                      13, true, mutedInk());
                QColor divider = mutedInk();
                divider.setAlpha(40);
                p.setPen(divider);
                p.drawLine(header.bottomLeft() - QPointF(0, 1), header.bottomRight() - QPointF(0, 1));
            }
        }
        if (cell.top() >= clip.bottom())
            break;
        if (!cell.intersects(clip))
            continue;
        const auto &result = m_results[i];
        if (m_selectionVisible && i == m_selected && result.available) {
            p.setPen(Qt::NoPen);
            QColor selection = ink();
            selection.setAlpha(29);
            p.setBrush(selection);
            p.drawRoundedRect(cell.adjusted(4, 1, -4, -1), 12, 12);
        }
        if ((!gridMode() || isRelatedResult(i)) && i >= m_suggestionCount) {
            const int iconSize = clipboardMode() ? 36 : 28;
            const QRectF icon(cell.left() + 12, cell.center().y() - iconSize / 2., iconSize, iconSize);
            if (result.icon.isNull()) {
                const char *symbol = isRelatedResult(i) ? "search"
                    : result.kind == 1 ? (result.folder ? "folder" : "document") : "copy";
                glyph(p, icon.adjusted(6, 6, -6, -6), symbol, mutedInk());
            } else {
                const QSizeF size = QSizeF(result.icon.size()).scaled(icon.size(), Qt::KeepAspectRatio);
                p.drawImage(QRectF(icon.center() - QPointF(size.width(), size.height()) / 2, size),
                            m_launchpad ? ShellIcons::styled(result.icon, result.folder) : result.icon);
            }
            const QRectF text = cell.adjusted(icon.right() - cell.left() + 12, 0, -14, 0);
            QFont textFont = font();
            textFont.setPixelSize(14);
            const QString name = QFontMetrics(textFont).elidedText(
                result.name, Qt::ElideRight, qFloor(text.width()));
            if (!result.available) {
                label(p, text.adjusted(0, 0, 0, -19), name, 14, false, mutedInk());
                label(p, text.adjusted(0, 20, 0, 0), result.detail, 11, false, mutedInk());
                continue;
            }
            if (result.kind == clipboardConsentKind) {
                label(p, QRectF(text.left(), text.top() + 7, text.width(), 22), name, 14, true);
                label(p, text.adjusted(0, 29, 0, -7), result.detail, 12, false, mutedInk(),
                      Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap);
            } else if (result.detail.isEmpty()) {
                label(p, text, name, 14, false);
            } else {
                label(p, text.adjusted(0, 0, 0, -19), name, 14, false);
                textFont.setPixelSize(11);
                const QString detail = QFontMetrics(textFont).elidedText(
                    result.detail, Qt::ElideRight, qFloor(text.width()));
                label(p, text.adjusted(0, 20, 0, 0), detail, 11, false, mutedInk());
            }
            addHit(cell.intersected(clip), "result:" + QString::number(i), name,
                   [this, i] { activateResult(i); });
            continue;
        }
        const qreal iconSize = qMax(1., qMin(m_launchpad ? 60. : 66., cell.width() - 16));
        const QRectF icon(cell.center().x() - iconSize / 2, cell.top() + 4, iconSize, iconSize);
        if (result.icon.isNull()) {
            glyph(p, icon.adjusted(9, 9, -9, -9), result.folder ? "folder" : "document", mutedInk());
        } else {
            p.drawImage(icon, m_launchpad ? ShellIcons::styled(result.icon, result.folder) : result.icon);
        }
        auto titleFont = font();
        titleFont.setPixelSize(13);
        const qreal titleWidth = qMax(1., cell.width() - 12);
        const QString name = QFontMetrics(titleFont).elidedText(result.name, Qt::ElideRight, qFloor(titleWidth));
        label(p, QRectF(cell.left() + 6, icon.bottom() + 2, titleWidth, 20), name, 13, false, {},
              Qt::AlignCenter);
        if (!m_launchpad && !result.detail.isEmpty())
            label(p, QRectF(cell.left() + 6, icon.bottom() + 22, titleWidth, 18),
                  QFontMetrics(titleFont).elidedText(result.detail, Qt::ElideMiddle, qFloor(titleWidth)),
                  11, false, mutedInk(), Qt::AlignCenter);
        addHit(cell.intersected(clip), "result:" + QString::number(i), result.name,
               [this, i] { activateResult(i); });
    }
    p.restore();
    if (m_results.isEmpty())
        label(p, clip,
              clipboardMode() && m_clipboardRequest ? QStringLiteral("正在读取剪贴板历史…")
              : clipboardMode() && m_search->text().trimmed().isEmpty()
                  ? QStringLiteral("没有可显示的剪贴板记录")
              : !clipboardMode() && m_fileIndexBusy ? QStringLiteral("正在索引应用与文件…")
                                                     : QStringLiteral("没有找到匹配项目"),
              18, false, mutedInk(), Qt::AlignCenter);

}
void SearchPanel::activateResult(int index) {
    if (index < 0 || index >= m_results.size())
        return;
    activateResult(m_results[index]);
}
void SearchPanel::activateResult(Result result) {
    if (!result.available)
        return;
    if (result.kind == relatedSearchKind) {
        if (result.id.startsWith(QStringLiteral("finder:"))) {
            if (m_action) {
                dismiss();
                m_action(result.id);
            }
        } else if (QDesktopServices::openUrl(QUrl(result.id, QUrl::StrictMode))) {
            dismiss();
        }
        return;
    }
    if (result.kind == inlineAnswerKind) {
        if (QDesktopServices::openUrl(QUrl(QStringLiteral("ms-calculator:"))))
            dismiss();
        return;
    }
    if (result.kind == clipboardClearKind) {
        clearClipboardResults();
        return;
    }
    if (result.kind == clipboardConsentKind) {
        if (clipboardMode() && isVisible() && !clipboardSearchEnabled())
            ShellPreferences::instance()->setValue(clipboardSearchPreference, true);
        return;
    }
    if (result.kind == clipboardResultKind) {
        if (!clipboardMode() || !isVisible() || !clipboardSearchEnabled()
            || clearedClipboardIds().contains(result.id))
            return;
        const auto entry = std::find_if(m_clipboardItems.cbegin(), m_clipboardItems.cend(),
            [&result](const ClipboardEntry &item) { return item.id == result.id; });
        if (entry == m_clipboardItems.cend())
            return;
        if (entry->timestampMs + clipboardRetentionMs() <= QDateTime::currentMSecsSinceEpoch()) {
            rebuild();
            return;
        }
        const QString error = entry->restore();
        if (error.isEmpty()) {
            dismiss();
        } else {
            m_clipboardMessage = error;
            rebuild();
        }
        return;
    }
    dismiss();
    if (result.kind == 1 && m_action)
        m_action(QStringLiteral("finder:") + result.id);
    else if (result.kind == 0 || result.kind == 1)
        m_apps->launch(result.id);
    else
        m_action(result.id);
}
void SearchPanel::revealResult(const Result &result) {
    if (result.kind == 1 && m_action)
        m_action(QStringLiteral("finder:reveal:") + result.id);
    else
        m_apps->reveal(result.id);
}
bool SearchPanel::compact() const {
    return !scoped() && m_search && m_search->text().trimmed().isEmpty();
}
bool SearchPanel::hasInlineAnswer() const {
    return m_results.size() == 1 && m_results.constFirst().kind == inlineAnswerKind;
}
int SearchPanel::searchIconInset() const {
    return scoped() ? scopedSearchInset : spotlightSearchInset;
}
int SearchPanel::searchTextInset() const {
    return searchIconInset() + searchFieldIconSize + searchFieldIconGap;
}
QRectF SearchPanel::inlineAnswerRect() const {
    constexpr int trailingControls = 58;
    const int answerWidth = qMax(0, qMin(width() * 2 / 5,
        width() - trailingControls - searchTextInset() - spotlightSearchMinimum - 12));
    return QRectF(width() - trailingControls - answerWidth, m_search->y(), answerWidth, m_search->height());
}
const QRect &SearchPanel::expandedGeometry() const {
    if (m_launchpad && gridMode())
        return m_launchpadGeometry;
    return scoped() ? m_browseGeometry : m_spotlightGeometry;
}
void SearchPanel::updateWindowGeometries(QScreen *display) {
    m_layoutDisplay = display;
    const QRect area = display->availableGeometry();
    const auto metric = [](const char *name) { return qRound(ShellAppearance::number(name)); };
    const int margin = qMax(0, qMin(metric("spotlight.margin"), (qMin(area.width(), area.height()) - 1) / 2));
    m_searchWorkArea = area.adjusted(margin, margin, -margin, -margin);
    const QRect &viewport = m_searchWorkArea;
    const int compactHeight = qMin(metric("spotlight.compactHeight"), viewport.height());
    const auto bounds = [&](int preferredWidth, int preferredHeight) {
        const int width = qMin(preferredWidth, viewport.width());
        const int height = qBound(compactHeight, preferredHeight, viewport.height());
        return QRect(qBound(viewport.left(), m_panelAnchor.x() - width / 2, viewport.right() - width + 1),
                     qBound(viewport.top(), m_panelAnchor.y(), viewport.bottom() - height + 1),
                     width, height);
    };
    const auto *preferences = ShellPreferences::instance();
    const qreal scale = preferences->scale(m_launchpad ? ShellPreferences::launchpadScaleKey
                                                      : ShellPreferences::spotlightScaleKey);
    const int standardWidth = qRound(metric("spotlight.windowWidth") * scale);
    const int launchpadWidth = qRound(metric("spotlight.preferredWidth") *
                                     preferences->scale(ShellPreferences::launchpadScaleKey));
    m_compactGeometry = bounds(standardWidth, compactHeight);
    const int resultHeight = metric("spotlight.resultHeight");
    m_spotlightMaximumHeight = qMin(resultHeight, viewport.height());
    m_spotlightGeometry = bounds(standardWidth, qMax(resultHeight, m_manualResultHeight));
    m_browseGeometry = bounds(standardWidth, qMax(metric("spotlight.browseHeight"), m_manualResultHeight));
    m_launchpadGeometry = bounds(launchpadWidth,
                                 qMax(metric("spotlight.preferredHeight"), m_manualResultHeight));
}

int SearchPanel::preferredResultWindowHeight() const {
    if (m_launchpad && gridMode())
        return qRound(ShellAppearance::number("spotlight.preferredHeight"));
    if (scoped())
        return qRound(ShellAppearance::number("spotlight.browseHeight"));
    const int visibleRows = m_results.isEmpty() ? spotlightListRowHeight
        : qCeil(resultCell(int(m_results.size()) - 1).bottom() + m_scroll - resultViewport().top());
    return qMin(m_spotlightMaximumHeight, resultViewport().top() + visibleRows + spotlightResultPadding);
}

SearchPanel::WindowDrag SearchPanel::windowDragAt(QPointF point) const {
    if (!rect().contains(point.toPoint()))
        return WindowDrag::None;
    if (point.y() >= height() - resultResizeGripHeight && !compact() && !hasInlineAnswer())
        return WindowDrag::ResizeResults;
    if (point.y() < spotlightHeaderHeight && point.x() < searchTextInset() && hitAt(point) < 0)
        return WindowDrag::Move;
    return WindowDrag::None;
}

void SearchPanel::finishWindowDrag() {
    const auto drag = std::exchange(m_windowDrag, WindowDrag::None);
    const bool moved = std::exchange(m_windowPlacementChanged, false);
    if (moved && drag == WindowDrag::Move && m_layoutDisplay) {
        auto *preferences = ShellPreferences::instance();
        auto placements = preferences->value(windowPlacementPreference).toMap();
        const QPoint offset = QPoint(x() + width() / 2, y()) - m_layoutDisplay->geometry().topLeft();
        placements.insert(m_layoutDisplay->name(), QVariantList{offset.x(), offset.y()});
        preferences->setValue(windowPlacementPreference, placements);
    }
    updatePresentation();
}

void SearchPanel::updatePresentation() {
    if (!isVisible() || expandedGeometry().isEmpty())
        return;
    if (!scoped() && !compact() && !hasInlineAnswer()) {
        const int height = qMin(m_searchWorkArea.height(),
                                qMax(preferredResultWindowHeight(), m_manualResultHeight));
        m_spotlightGeometry.setHeight(height);
        m_spotlightGeometry.moveTop(qBound(m_searchWorkArea.top(), m_panelAnchor.y(),
                                           m_searchWorkArea.bottom() - height + 1));
    }
    const QRect next = compact() || hasInlineAnswer() ? m_compactGeometry : expandedGeometry();
    if (m_windowDrag != WindowDrag::None) {
        m_resultResize.stop();
        setSpotlightShapeSmoothness(0.f);
        m_resultFade.stop();
        m_resultOpacity = 1;
        applyResultGeometry(next);
        return;
    }
    const bool resizing = m_resultResize.state() == QAbstractAnimation::Running;
    if (resizing && m_resultResizeTarget == next) {
        layoutSurface();
        return;
    }

    const QRect current = geometry();
    auto start = geometryComponents(current);
    std::array<qreal, 4> velocity{};
    if (resizing) {
        const auto &spring = resultResizeSpring();
        const qreal seconds = m_resultResize.currentTime() / 1000.0;
        const auto target = geometryComponents(m_resultResizeTarget);
        for (size_t axis = 0; axis < velocity.size(); ++axis) {
            const qreal displacement = m_resultResizeStart[axis] - target[axis];
            const qreal initialVelocity = m_resultResizeVelocity[axis];
            start[axis] = target[axis] + displacement * spring.residual(seconds)
                + initialVelocity * spring.velocityResponse(seconds);
            velocity[axis] = spring.velocity(seconds, displacement, initialVelocity);
        }
    }
    m_resultResize.stop();
    if (!resizing && current == next) {
        layoutSurface();
        return;
    }
    m_resultResizeStart = start;
    m_resultResizeVelocity = velocity;
    m_resultResizeTarget = next;
    // The Spotlight coordinator arms a 100-point SDF union for mitosis.
    setSpotlightShapeSmoothness(100.f);
    m_resultResize.start();
    if (compact() || hasInlineAnswer()) {
        m_resultFade.stop();
        m_resultOpacity = 1;
    } else if (current.height() <= m_compactGeometry.height()
               && m_resultFade.state() != QAbstractAnimation::Running) {
        const int fadeDuration = ShellMotion::duration("motion.searchResultsMs");
        if (fadeDuration) {
            m_resultOpacity = 0;
            WindowTransitions::startOpacity(m_resultFade, 0., 1., fadeDuration, ShellMotion::curve("out"));
        }
    }
    layoutSurface();
}
void SearchPanel::applyResultGeometry(const QRect &area) {
    if (size() != area.size())
        setFixedSize(area.size());
    else if (pos() == area.topLeft())
        layoutSurface();
    if (pos() != area.topLeft())
        move(area.topLeft());
    update();
}
int SearchPanel::quickButtonSize() const {
    const int count = int(m_quickObjects.size());
    if (count == 0 || m_compactGeometry.isEmpty())
        return 0;

    const int searchWidth = searchTextInset() + spotlightSearchMinimum + 12;
    const int fittingSize = (width() - searchWidth) / count - spotlightQuickButtonSpacing;
    constexpr int nativeSize = spotlightHeaderHeight - 2;
    return qMax(0, qMin(qMin(nativeSize, fittingSize), height() - 2));
}
QRect SearchPanel::quickButtonRect(int index) const {
    const qreal remaining = hasInlineAnswer() ? 0. : 1. - resultExpansion();
    const int button = qRound(quickButtonSize() * remaining);
    if (button <= 0)
        return {};

    const int spacing = qRound(spotlightQuickButtonSpacing * remaining);
    const int stride = button + spacing;
    const int x = width() - 1 - (int(m_quickObjects.size()) - index) * stride + spacing;
    return QRect(x, qMax(1, (m_compactGeometry.height() - button) / 2), button, button);
}
qreal SearchPanel::resultExpansion() const {
    constexpr int relatedSearchHeight =
        spotlightRelatedSearchRows * spotlightListRowHeight + 2 * spotlightResultPadding;
    const int heightRange = qMin(relatedSearchHeight,
        expandedGeometry().height() - m_compactGeometry.height());
    return heightRange > 0
        ? qBound(0., qreal(height() - m_compactGeometry.height()) / heightRange, 1.)
        : (compact() ? 0. : 1.);
}
void SearchPanel::layoutSurface() {
    const int quickButton = hasInlineAnswer() ? 0 : quickButtonSize();
    const int quickStripWidth = quickButton > 0
        ? int(m_quickObjects.size()) * (quickButton + spotlightQuickButtonSpacing) : 0;
    const qreal expansion = resultExpansion();
    if (m_search) {
        constexpr int fieldHeight = 42;
        const int fieldTop = qMax(0, (qMin(spotlightHeaderHeight, height()) - fieldHeight) / 2);
        const int right = hasInlineAnswer()
            ? qFloor(inlineAnswerRect().left()) - 12
            : width() - 20 - (showsViewOptions() ? 37 : 0)
                  - qRound(quickStripWidth * (1. - expansion));
        const int left = searchTextInset();
        m_search->setGeometry(left, fieldTop, qMax(1, right - left), fieldHeight);
    }
    const int viewportWidth = qMax(0, width() - 2 * resultSideMargin);
    const bool grid = gridMode();
    const int preferredColumns = m_launchpad && grid ? 7 : 5;
    m_suggestionColumns = qBound(1, viewportWidth / 88, preferredColumns);
    m_columns = grid ? m_suggestionColumns : 1;
    m_scroll = qMin(m_scroll, maximumResultScroll());
    if (m_revealSelection)
        ensureSelectedVisible();
    syncResultScrollBar();
    const qreal compactRadius = qMin(qreal(spotlightHeaderHeight) / 2, height() / 2.);
    setSurfaceRect(QRectF(1, 0, qMax(1., width() - 2. - quickStripWidth * (1. - expansion)),
                         qMax(1, height() - 1)), compactRadius);
    for (int i = 0; i < m_quickObjects.size(); ++i) {
        const QRect button = quickButtonRect(i);
        setGlassObjectVisible(m_quickObjects[i], !button.isEmpty());
        if (!button.isEmpty()) {
            setGlassObjectOpacity(m_quickObjects[i], float(1. - expansion));
            setGlassObjectGeometry(m_quickObjects[i], button.topLeft(), button.size());
            setGlassObjectCornerRadius(m_quickObjects[i], button.width() / 2.);
        }
    }
    synchronizeInputRegion();
}
void SearchPanel::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    layoutSurface();
}
QRect SearchPanel::resultViewport() const {
    const int top = spotlightHeaderHeight + 1 + (showsFilters() ? filterBandHeight : 0);
    return QRect(0, top, width(), qMax(0, height() - top));
}
int SearchPanel::resultHeight() const {
    if (gridMode())
        return m_launchpad ? appsGridRowHeight : filesGridRowHeight;
    if (clipboardMode() && !clipboardSearchEnabled())
        return 84;
    return spotlightListRowHeight;
}
bool SearchPanel::showsActionSections() const {
    return m_category == QStringLiteral("操作") && m_search->text().trimmed().isEmpty();
}

bool SearchPanel::isRelatedResult(int index) const {
    return m_firstRelatedResult >= 0 && index >= m_firstRelatedResult;
}
int SearchPanel::columnsFor(int index) const {
    if (index < m_suggestionCount)
        return m_suggestionColumns;
    return gridMode() && !isRelatedResult(index) ? m_columns : 1;
}
int SearchPanel::resultRow(int index) const {
    if (index < m_suggestionCount)
        return index / m_suggestionColumns;
    const int suggestionRows = (m_suggestionCount + m_suggestionColumns - 1) / m_suggestionColumns;
    return suggestionRows + (index - m_suggestionCount) / columnsFor(index);
}
int SearchPanel::resultColumn(int index) const {
    const bool suggested = index < m_suggestionCount;
    return (suggested ? index : index - m_suggestionCount) % columnsFor(index);
}
QRectF SearchPanel::resultCell(int index) const {
    const QRect clip = resultViewport();
    const bool suggested = index < m_suggestionCount;
    const bool related = isRelatedResult(index);
    const bool grid = suggested || (gridMode() && !related);
    const int gutter = grid ? resultSideMargin : listSideMargin;
    const int rowHeight = suggested ? appsGridRowHeight : related ? spotlightListRowHeight : resultHeight();
    const int stride = grid ? rowHeight + gridRowSpacing : rowHeight;
    int top = clip.top();
    if (grid)
        top += gridTopPadding;
    else if (clipboardMode() || (!showsFilters() && (!scoped() || related)))
        top += spotlightResultPadding;
    if (showsActionSections()) {
        top += actionSectionHeaderHeight;
        if (index >= suggestedActionCount)
            top += spotlightSectionSpacing + actionSectionHeaderHeight;
    }
    if (m_firstRelatedResult > 1 && index > 0)
        top += spotlightSectionSpacing;
    if (related && m_firstRelatedResult > 0)
        top += spotlightSectionSpacing;
    int localIndex = index;
    if (!suggested && m_suggestionCount > 0) {
        const int suggestionRows = (m_suggestionCount + m_suggestionColumns - 1) / m_suggestionColumns;
        const int offset = suggestionRows * (appsGridRowHeight + gridRowSpacing) + gridSectionSpacing;
        top = clip.top() + gridTopPadding + offset + (grid ? 0 : 1);
        localIndex -= m_suggestionCount;
    }
    const int columns = columnsFor(index);
    const qreal cellWidth = qreal(qMax(0, clip.width() - 2 * gutter)) / columns;
    return QRectF(clip.x() + gutter + resultColumn(index) * cellWidth,
                  top + (localIndex / columns) * stride - m_scroll, cellWidth, rowHeight);
}
int SearchPanel::maximumResultScroll() const {
    const QRect clip = resultViewport();
    if (compact() || m_results.isEmpty() || clip.isEmpty())
        return 0;
    const QRectF last = resultCell(int(m_results.size()) - 1);
    const int padding = scoped() ? 0 : spotlightResultPadding;
    return qMax(0, qCeil(last.bottom() + m_scroll - clip.y() - clip.height()) + padding);
}
void SearchPanel::ensureSelectedVisible() {
    const QRect viewport = resultViewport();
    const bool resizing = m_resultResize.state() == QAbstractAnimation::Running;
    if (compact() || m_results.isEmpty() || (viewport.isEmpty() && !resizing)) {
        m_revealSelection = false;
        return;
    }
    if (viewport.isEmpty())
        return;

    const int visible = viewport.height();
    const int finalHeight = expandedGeometry().height() - viewport.y();
    const QRectF cell = resultCell(m_selected);
    const int rowHeight = qRound(cell.height());
    if (resizing && visible < qMin(rowHeight, finalHeight))
        return;

    const int rowTop = qRound(cell.top()) + m_scroll - viewport.top();
    const int rowBottom = rowTop + rowHeight;
    if (rowTop < m_scroll || visible < rowHeight)
        m_scroll = rowTop;
    else if (rowBottom > m_scroll + visible)
        m_scroll = rowBottom - visible;
    m_scroll = qMin(m_scroll, maximumResultScroll());
    m_revealSelection = resizing;
    syncResultScrollBar();
    update();
}
void SearchPanel::syncResultScrollBar() {
    if (!m_resultScrollBar)
        return;
    const QRect viewport = resultViewport();
    const int top = viewport.top() + 36;
    const int available = height() - top - 44;
    const int maximum = maximumResultScroll();
    m_resultScrollBar->setVisible(maximum > 0 && available >= 26);
    if (maximum <= 0 || available < 26)
        return;

    const QSignalBlocker blocker(m_resultScrollBar);
    m_resultScrollBar->setGeometry(width() - 19, top, 19, available);
    m_resultScrollBar->setRange(0, maximum);
    m_resultScrollBar->setPageStep(viewport.height());
    m_resultScrollBar->setValue(m_scroll);
}
void SearchPanel::wheelEvent(QWheelEvent *e) {
    const QPoint deltaPoint = e->pixelDelta().isNull() ? e->angleDelta() / 2 : e->pixelDelta();
    const int delta = deltaPoint.y();
    if (showsFilters() && m_filterScrollLimit > 0 && e->position().y() >= spotlightHeaderHeight
        && e->position().y() < resultViewport().top()) {
        const int movement = deltaPoint.x() ? deltaPoint.x() : delta;
        m_filterScroll = qBound(0, m_filterScroll - movement, m_filterScrollLimit);
        update();
        e->accept();
        return;
    }
    const int maximum = maximumResultScroll();
    if (!maximum || !delta) {
        e->ignore();
        return;
    }
    m_revealSelection = false;
    m_scroll = qBound(0, m_scroll - delta, maximum);
    syncResultScrollBar();
    update();
    e->accept();
}
bool SearchPanel::eventFilter(QObject *object, QEvent *event) {
    const auto *key = object == m_search && event->type() == QEvent::KeyPress
        ? static_cast<QKeyEvent *>(event)
        : nullptr;
    if (key && key->key() == Qt::Key_Escape) {
        if (scoped() && key->modifiers() == Qt::NoModifier)
            selectCategory({});
        else
            dismiss();
        return true;
    }
    if (m_invoking && !m_dismissing && (event->type() == QEvent::KeyPress ||
                       event->type() == QEvent::InputMethod ||
                       event->type() == QEvent::MouseButtonPress ||
                       event->type() == QEvent::Wheel ||
                       event->type() == QEvent::ContextMenu)) {
        const auto *widget = qobject_cast<const QWidget *>(object);
        if (widget && widget->window() == this)
            cancelTransition();
    }
    if (key) {
        const int browse = key->key() - Qt::Key_1;
        if (key->modifiers() == Qt::ControlModifier && browse >= 0 && browse < browseScopes().size()) {
            selectCategory(browseScopes().at(browse));
            return true;
        }
        if (hasInlineAnswer()) {
            if (!m_search->hasSelectedText() && key->matches(QKeySequence::Copy)) {
                QGuiApplication::clipboard()->setText(m_results.constFirst().name);
                return true;
            }
            return ShellSurface::eventFilter(object, event);
        }
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && key->modifiers().testFlag(Qt::ControlModifier) && !compact()) {
            const auto result = m_results.value(m_selected);
            if (!result.id.isEmpty() && (result.kind == 0 || result.kind == 1)) {
                dismiss();
                revealResult(result);
                return true;
            }
        }
        int step = 0;
        const int keyCode = key->key();
        if ((keyCode == Qt::Key_Down || keyCode == Qt::Key_Up) && !m_results.isEmpty()) {
            if (m_selectionVisible) {
                const int direction = keyCode == Qt::Key_Down ? 1 : -1;
                const int currentRow = resultRow(m_selected);
                const qreal preferredCenter = resultCell(m_selected).center().x();
                int closestRow = std::numeric_limits<int>::max();
                qreal closestColumn = std::numeric_limits<qreal>::max();
                for (int i = 0; i < m_results.size(); ++i) {
                    const int rowDistance = (resultRow(i) - currentRow) * direction;
                    if (!m_results[i].available || rowDistance <= 0 || rowDistance > closestRow)
                        continue;
                    const qreal columnDistance = qAbs(resultCell(i).center().x() - preferredCenter);
                    if (rowDistance < closestRow || columnDistance < closestColumn) {
                        closestRow = rowDistance;
                        closestColumn = columnDistance;
                        m_selected = i;
                    }
                }
            }
            m_selectionVisible = true;
            m_selectionExplicit = true;
            m_revealSelection = true;
            ensureSelectedVisible();
            return true;
        }
        switch (keyCode) {
        case Qt::Key_Right:
            if (m_search->cursorPosition() == m_search->text().size())
                step = 1;
            break;
        case Qt::Key_Left:
            if (m_search->cursorPosition() == 0)
                step = -1;
            break;
        default:
            break;
        }
        if (step && !m_results.isEmpty() && columnsFor(m_selected) > 1) {
            m_selected = qBound(0, m_selected + step, int(m_results.size()) - 1);
            m_selectionVisible = true;
            m_selectionExplicit = true;
            m_revealSelection = true;
            ensureSelectedVisible();
            return true;
        }
    }
    return ShellSurface::eventFilter(object, event);
}
void SearchPanel::mousePressEvent(QMouseEvent *e) {
    m_press = e->position().toPoint();
    m_resultPressActive = false;
    m_pressedResult = {};
    const int hit = hitAt(e->position());
    if (e->button() == Qt::LeftButton) {
        m_windowDrag = windowDragAt(e->position());
        if (m_windowDrag != WindowDrag::None) {
            cancelPressedHit();
            m_windowDragStart = e->globalPosition().toPoint();
            m_windowDragAnchor = QPoint(x() + width() / 2, y());
            m_windowDragHeight = height();
            m_windowPlacementChanged = false;
            m_resultResize.stop();
            m_resultFade.stop();
            m_resultOpacity = 1;
            setSpotlightShapeSmoothness(0.f);
            e->accept();
            return;
        }
    }
    if (e->button() == Qt::LeftButton && hit >= 0 && m_hits[hit].id.startsWith("result:")) {
        const int index = m_hits[hit].id.mid(7).toInt();
        if (index < m_results.size()) {
            m_resultPressActive = true;
            m_pressedResult = m_results.at(index);
            m_selected = index;
            m_selectionVisible = true;
            m_selectionExplicit = true;
            update();
            e->accept();
            return;
        }
    }
    ShellSurface::mousePressEvent(e);
}
void SearchPanel::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && m_windowDrag != WindowDrag::None) {
        finishWindowDrag();
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton || !m_resultPressActive) {
        ShellSurface::mouseReleaseEvent(e);
        return;
    }
    m_resultPressActive = false;
    const Result pressed = std::exchange(m_pressedResult, {});
    const int hit = hitAt(e->position());
    if (!pressed.id.isEmpty() && hit >= 0 && m_hits[hit].id.startsWith("result:")) {
        const auto result = m_results.value(m_hits[hit].id.mid(7).toInt());
        if (result.id == pressed.id && result.kind == pressed.kind && result.suggested == pressed.suggested)
            activateResult(pressed);
    }
    e->accept();
}
void SearchPanel::mouseMoveEvent(QMouseEvent *e) {
    if (m_windowDrag != WindowDrag::None) {
        const QPoint position = e->globalPosition().toPoint();
        const QPoint delta = position - m_windowDragStart;
        if (!e->buttons().testFlag(Qt::LeftButton)) {
            finishWindowDrag();
        } else if (m_layoutDisplay && (!delta.isNull() || m_windowPlacementChanged)) {
            QScreen *display = m_layoutDisplay;
            if (m_windowDrag == WindowDrag::Move) {
                if (auto *screen = QGuiApplication::screenAt(position))
                    display = screen;
                m_panelAnchor = m_windowDragAnchor + delta;
            } else {
                const int maximum = qMax(1, m_searchWorkArea.bottom() - m_windowDragAnchor.y() + 1);
                m_manualResultHeight = qBound(qMin(preferredResultWindowHeight(), maximum),
                                              m_windowDragHeight + delta.y(), maximum);
                m_panelAnchor = m_windowDragAnchor;
            }
            m_windowPlacementChanged = true;
            updateWindowGeometries(display);
            updatePresentation();
        }
        e->accept();
        return;
    }
    if (!m_resultPressActive && windowDragAt(e->position()) == WindowDrag::ResizeResults) {
        setHoveredHit(-1);
        setCursor(Qt::SizeVerCursor);
        e->accept();
        return;
    }
    if (m_resultPressActive && !m_pressedResult.id.isEmpty() && (e->buttons() & Qt::LeftButton) &&
        (e->position().toPoint() - m_press).manhattanLength() > QApplication::startDragDistance()) {
        const Result result = std::exchange(m_pressedResult, {});
        if (result.kind == 0 || result.kind == 1) {
            auto *drag = new QDrag(this);
            auto *data = new QMimeData;
            if (result.kind == 0)
                data->setData("application/x-macdows-dock", result.id.toUtf8());
            if (!result.id.startsWith(QStringLiteral("shell:")) && !result.id.startsWith(QStringLiteral("::{")))
                data->setUrls({QUrl::fromLocalFile(result.id)});
            drag->setMimeData(data);
            if (!result.icon.isNull())
                drag->setPixmap(QPixmap::fromImage(m_launchpad ? ShellIcons::styled(result.icon, result.folder) : result.icon)
                                    .scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            drag->exec(Qt::CopyAction);
            drag->deleteLater();
        }
    }
    ShellSurface::mouseMoveEvent(e);
}
void SearchPanel::contextMenuEvent(QContextMenuEvent *e) {
    const int hit = hitAt(e->pos());
    if (hit < 0 || !m_hits[hit].id.startsWith("result:"))
        return;
    const int index = m_hits[hit].id.mid(7).toInt();
    auto item = m_results.value(index);
    if (item.kind == clipboardConsentKind || item.kind == clipboardClearKind)
        return;
    if (item.kind == clipboardResultKind) {
        item.name.clear();
        item.icon = {};
    }
    auto *menu = LiquidGlassMenu::reusable(this, QStringLiteral("context"));
    if (!menu)
        return;
    if (item.kind == inlineAnswerKind) {
        connect(menu->addAction(QStringLiteral("拷贝结果")), &QAction::triggered, menu,
                [answer = item.name] { QGuiApplication::clipboard()->setText(answer); });
    }
    const QString command = item.kind == clipboardResultKind ? QStringLiteral("拷贝")
        : item.kind == inlineAnswerKind ? QStringLiteral("在计算器中打开") : QStringLiteral("打开");
    connect(menu->addAction(command), &QAction::triggered, menu,
            [this, item] { activateResult(item); });
    if (item.kind == 0 || item.kind == 1) {
        connect(menu->addAction(QStringLiteral("在访达中显示")), &QAction::triggered, menu,
                [this, item] { revealResult(item); });
    }
    if (item.kind == 0) {
        connect(menu->addAction(QStringLiteral("在程序坞中保留")), &QAction::triggered, menu,
                [this, item] { m_action("pin:" + item.id); });
        auto *categories = new LiquidGlassMenu(font(), menu);
        categories->setTitle(QStringLiteral("分类"));
        menu->addMenu(categories);
        const auto custom = ShellPreferences::instance()->value("shell/search/categories").toMap();
        const QString current =
            custom.value(item.id, m_apps->application(item.id).category).toString();
        for (const auto &category : appBrowseFilters()) {
            auto *action = categories->addAction(category);
            action->setCheckable(true);
            action->setChecked(category == current);
            connect(action, &QAction::triggered, categories, [id = item.id, category] {
                auto *prefs = ShellPreferences::instance();
                auto overrides = prefs->value("shell/search/categories").toMap();
                overrides.insert(id, category);
                prefs->setValue("shell/search/categories", overrides);
            });
        }
    }
    menu->popupContext(e);
}
