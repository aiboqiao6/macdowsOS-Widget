#include "searchpanel.h"
#include "menubarwindow.h"
#include "shellmotion.h"
#include "shellicons.h"
#include "shellpreferences.h"
#include "rendering/nativewindows.h"
#include "ui/liquidglassmenu.h"
#include "ui/macdialog.h"
#include "ui/textcontrols.h"
#include <QApplication>
#include <QBuffer>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDirIterator>
#include <QDrag>
#include <QFileInfo>
#include <QGraphicsBlurEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImageReader>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScopeGuard>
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
#include <limits>
#include <optional>
#include <utility>
#ifdef Q_OS_WIN
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#endif

namespace {
constexpr int clipboardResultKind = 3;
constexpr int clipboardConsentKind = 4;
constexpr int clipboardClearKind = 5;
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
constexpr int spotlightSearchInset = 62;
constexpr int spotlightSearchMinimum = 90;
constexpr int spotlightResultHeight = 410;
constexpr int resultSideMargin = 20;
constexpr int resultTop = 126;
constexpr int resultBottomMargin = 35;
constexpr int resultRowHeight = 120;
constexpr int resultRowStride = 126;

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

class SpotlightTransition final : public QWidget {
public:
    SpotlightTransition(QImage frame, const QRect &source, QScreen *output,
                        bool verticallyCollapsed, SpotlightPhase phase,
                        std::optional<SpotlightLayerState> previous)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                               Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
          m_source(source),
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
        setAttribute(Qt::WA_TranslucentBackground);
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
        m_layer = m_scene.addPixmap(QPixmap::fromImage(std::move(frame)));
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
        connect(&m_animation, &QVariantAnimation::finished, this, &QWidget::close);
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

    void start(std::function<void()> finished = {}) {
        if (finished)
            connect(&m_animation, &QVariantAnimation::finished, this, std::move(finished));
        NativeWindows::registerGlassWindow(winId());
        show();
        NativeWindows::placeDragging(winId());
        m_animation.start();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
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
        if (m_blur)
            m_blur->setBlurRadius(m_state.blur * devicePixelRatioF());
        update();
    }

    static constexpr int blurRadius = 25;
    const QRect m_source;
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
};
}

SearchPanel::SearchPanel(ApplicationCatalog *apps, std::function<void(const QString &)> action,
                         MenuBarWindow *menuBar)
    : ShellSurface("desktopSpotlight", true), m_apps(apps), m_menuBar(menuBar),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("聚焦搜索与启动台"));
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
        applyResultGeometry(QRect(frame[0], frame[1], frame[2], frame[3]));
    });
    connect(&m_resultResize, &QVariantAnimation::finished, this, [this] {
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
    m_search->setObjectName("spotlightSearch");
    m_search->setAccessibleName(QStringLiteral("聚焦搜索"));
    m_search->setPlaceholderText(QStringLiteral("聚焦搜索"));
    m_search->setClearButtonEnabled(true);
    QFont f = font();
    f.setPixelSize(24);
    m_search->setFont(f);
    m_search->setStyleSheet("QLineEdit { "
                            "border:none;background:transparent;color:#e8f5fa;"
                            "padding:0px;selection-background-color:#0a84ff; }");
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        m_scroll = 0;
        m_selected = 0;
        rebuild(false);
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        if (compact()) {
            m_launchpad = true;
            rebuild();
        } else
            activateResult(m_selected);
    });
    connect(apps, &ApplicationCatalog::changed, this, [this] { rebuild(); });
    connect(&m_fileWorker, &QFutureWatcherBase::finished, this, [this] {
        m_fileIndexBusy = false;
        if (!m_fileCancel->load(std::memory_order_relaxed) && !m_fileWorker.isCanceled()) {
            m_files = m_fileWorker.result();
            setProperty("fileIndexCount", m_files.size());
            rebuild();
        }
        if (m_fileIndexRestart && isVisible())
            ensureFileIndex();
    });
    m_clipboardExpiry.setSingleShot(true);
    m_clipboardExpiry.setTimerType(Qt::PreciseTimer);
    connect(&m_clipboardExpiry, &QTimer::timeout, this, [this] { rebuild(); });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == "shell/motion" && !ShellMotion::enabled()) {
                    cancelTransition();
                    updatePresentation();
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
                if (key == "shell/iconStyle" || key == "shell/search/categories"
                    || ((key == clearedClipboardIdsPreference || key == clipboardRetentionPreference)
                        && clipboardMode()))
                    rebuild();
            });
}
SearchPanel::~SearchPanel() {
    clearClipboardHistory();
    delete m_transition.data();
    m_fileCancel->store(true, std::memory_order_relaxed);
    disconnect(&m_fileWorker, nullptr, this, nullptr);
    m_fileWorker.cancel();
}
QVector<SearchPanel::FileEntry> SearchPanel::indexFiles(
    QStringList roots, std::shared_ptr<std::atomic_bool> canceled) {
    QVector<FileEntry> result;
    QSet<QString> seen;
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
        QList<QPair<QString, int>> dirs{{root, 0}};
        while (!stopped() && !dirs.isEmpty() && result.size() < 16000 && clock.elapsed() < 2000) {
            const auto dir = dirs.takeFirst();
            QDirIterator it(dir.first,
                            QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
            while (!stopped() && result.size() < 16000 && clock.elapsed() < 2000 && it.hasNext()) {
                const QString file = it.next();
                const auto info = it.fileInfo();
                if (info.fileName().startsWith('.') || seen.contains(file))
                    continue;
                seen.insert(file);
                result.append({file, info.fileName(), info.isDir()});
                if (info.isDir() && dir.second < 2)
                    dirs.append({file, dir.second + 1});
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
    const bool animate = !isVisible() && !launchpad && ShellMotion::enabled();
    const QRect oldSource(mapToGlobal(QPoint()), size());
    const auto previous = animate && m_transition
        ? static_cast<SpotlightTransition *>(m_transition.data())->stateFor(oldSource)
        : std::nullopt;
    cancelTransition();
    m_resultResize.stop();
    m_resultFade.stop();
    m_resultOpacity = 1;
    m_launchpad = launchpad;
    clearClipboardHistory();
    m_category.clear();
    m_search->setReadOnly(false);
    m_search->setPlaceholderText(QStringLiteral("聚焦搜索"));
    m_revealSelection = false;
    m_scroll = 0;
    m_selected = 0;
    {
        const QSignalBlocker blocker(m_search);
        m_search->clear();
    }
    if (!target)
        target = QGuiApplication::primaryScreen();
    if (!target)
        return;
    const QRect area = target->availableGeometry();
    const auto metric = [](const char *name) { return qRound(ShellAppearance::number(name)); };
    const int margin = qMin(metric("spotlight.margin"), (qMin(area.width(), area.height()) - 1) / 2);
    const QRect viewport = area.adjusted(margin, margin, -margin, -margin);
    const int verticalOffset = metric("spotlight.verticalOffset");
    const auto centeredGeometry = [&](int preferredWidth, int preferredHeight) {
        const int width = qMin(preferredWidth, viewport.width());
        const int height = qMin(preferredHeight, viewport.height());
        const int top = qMax(viewport.top(), area.center().y() - height / 2 - verticalOffset);
        return QRect(area.center().x() - width / 2, top, width, height);
    };
    m_spotlightGeometry = centeredGeometry(metric("spotlight.windowWidth"), resultTop + spotlightResultHeight);
    m_launchpadGeometry = centeredGeometry(metric("spotlight.preferredWidth"),
                                         metric("spotlight.preferredHeight"));
    const int compactHeight = qMin(metric("spotlight.compactHeight"), viewport.height());
    const int compactTop = qMin(m_spotlightGeometry.top() + metric("spotlight.compactOffset"),
                                viewport.bottom() + 1 - compactHeight);
    m_compactGeometry = QRect(m_spotlightGeometry.left(), compactTop,
                              m_spotlightGeometry.width(), compactHeight);
    if (animate) {
        m_invoking = true;
        // Keep the real window hit-testable while the animated surface is visible.
        setWindowOpacity(1. / 255);
    }
    present(compact() ? m_compactGeometry : expandedGeometry());
    layoutSurface();
    m_search->setFocus();
    ensureFileIndex();
    rebuild(false);
    if (!m_invoking)
        return;

    repaint();
    QImage frame = transitionFrame();
    if (frame.isNull()) {
        cancelTransition();
        return;
    }
    const QRect source(mapToGlobal(QPoint()), size());
    auto *animation = new SpotlightTransition(std::move(frame), source, screen(), compact(),
                                               SpotlightPhase::Invoke,
                                               oldSource == source ? previous : std::nullopt);
    m_transition = animation;
    animation->start([this] {
        m_transition.clear();
        m_invoking = false;
        setWindowOpacity(1.);
    });
}
void SearchPanel::cancelTransition() {
    delete m_transition.data();
    if (m_invoking) {
        m_invoking = false;
        setWindowOpacity(1.);
    }
}
QImage SearchPanel::transitionFrame() {
    QImage frame = surfaceSnapshot(true);
    if (frame.isNull())
        return frame;
    frame.setDevicePixelRatio(devicePixelRatioF());
    if (m_search->isVisible()) {
        QPainter painter(&frame);
        m_search->render(&painter, m_search->pos(), QRegion(), QWidget::DrawChildren);
    }
    return frame;
}
void SearchPanel::dismiss() {
    if (!isVisible())
        return;

    m_resultResize.stop();
    m_resultFade.stop();
    SpotlightTransition *animation = nullptr;
    if (!m_launchpad && !clipboardMode() && ShellMotion::enabled()) {
        const QRect source(mapToGlobal(QPoint()), size());
        const auto previous = m_transition
            ? static_cast<SpotlightTransition *>(m_transition.data())->stateFor(source)
            : std::nullopt;
        QImage frame = transitionFrame();
        if (!frame.isNull())
            animation = new SpotlightTransition(std::move(frame), source, screen(), compact(),
                                                SpotlightPhase::Dismiss, previous);
    }
    hide();
    cancelTransition();
    if (animation) {
        m_transition = animation;
        animation->start();
    }
}
void SearchPanel::hideEvent(QHideEvent *event) {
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
    m_category = category;
    if (clipboardMode() && !wasClipboard) {
        m_columns = 1;
        updateClipboardAccess();
    } else if (wasClipboard && !clipboardMode()) {
        clearClipboardHistory();
        m_pressedResult = {};
        m_resultPressActive = false;
        m_search->setReadOnly(false);
        m_search->setPlaceholderText(QStringLiteral("聚焦搜索"));
        const QSignalBlocker blocker(m_search);
        m_search->clear();
    }
    m_scroll = 0;
    m_selected = 0;
    rebuild(false);
    m_search->setFocus();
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

void SearchPanel::ensureFileIndex() {
    if (!isVisible() || m_fileIndexBusy || (!m_files.isEmpty() && !m_fileIndexRestart))
        return;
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
    ensureFileIndex();
    rebuild();
}
void SearchPanel::setQuery(const QString &q) {
    if (m_invoking)
        cancelTransition();
    m_search->setText(q);
}
void SearchPanel::rebuild(bool keepSelection) {
    const Result previous = keepSelection ? m_results.value(m_selected) : Result{};
    m_hits.clear();
    m_results.clear();
    const QString query = m_search->text().trimmed();
    const QStringList words = query.split(' ', Qt::SkipEmptyParts);
    const QStringList appCategories = {"开发者工具", "社交", "效率与财务", "工具",
                                       "娱乐",       "创意", "信息与阅读", "其他"};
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
    if (!clipboardMode() && m_category != "文件" && m_category != "操作") {
        auto list =
            m_apps->search(query, appCategories.contains(m_category) ? m_category : QString{}, 220);
        for (const auto &app : list)
            m_results.append({app.name, app.category, app.id, app.icon, 0, app.folder});
    }
    if ((!query.isEmpty() || m_category == "文件") &&
        (m_category.isEmpty() || m_category == "文件")) {
        int count = 0;
        for (const auto &file : m_files) {
            bool match = true;
            for (const auto &word : words)
                if (!file.name.contains(word, Qt::CaseInsensitive)) {
                    match = false;
                    break;
                }
            if (match) {
                m_results.append(
                    {file.name, QFileInfo(file.path).absolutePath(), file.path,
                     QImage(file.folder ? ":/desktop/folder.png" : ":/desktop/application.png"), 1,
                     file.folder});
                if (++count >= 60)
                    break;
            }
        }
    }
    if (m_category.isEmpty() || m_category == "操作") {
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
    if (!previous.id.isEmpty()) {
        for (qsizetype i = 0; i < m_results.size(); ++i) {
            if (m_results[i].id == previous.id && m_results[i].kind == previous.kind) {
                m_selected = int(i);
                break;
            }
        }
    }
    m_selected = qBound(0, m_selected, qMax(0, int(m_results.size()) - 1));
    setProperty("spotlightResultCount", m_results.size());
    if (!keepSelection || compact() || m_results.isEmpty())
        m_revealSelection = false;
    m_scroll = qMin(m_scroll, maximumResultScroll());
    updatePresentation();
    update();
}
void SearchPanel::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    m_hits.clear();
    const qreal expansion = resultExpansion();
    const qreal compactGlyphTop = (m_compactGeometry.height() - 30) / 2.;
    const qreal glyphTop = qMax(0., compactGlyphTop + (20. - compactGlyphTop) * expansion);
    glyph(p, QRectF(22, glyphTop, 30, 30), m_launchpad ? "overview" : "search", mutedInk());
    if (compact()) {
        const QStringList ids = {"overview", "folder", "control", "copy"};
        const QStringList tips = {"应用程序", "文件", "操作", "剪贴板历史"};
        for (int i = 0; i < 4; ++i) {
            const QRectF r = quickButtonRect(i);
            if (r.isEmpty())
                break;
            const qreal inset = qMin(14., r.width() / 4);
            glyph(p, r.adjusted(inset, inset, -inset, -inset), ids[i], mutedInk());
            addHit(r, "quick:" + ids[i], tips[i], [this, i] {
                m_launchpad = i == 0;
                const QStringList categories = {QString{}, QStringLiteral("文件"),
                    QStringLiteral("操作"), QLatin1String(clipboardCategory)};
                selectCategory(categories.at(i));
            });
        }
        return;
    }
    p.setPen(QColor(220, 245, 255, 38));
    p.drawLine(QPointF(24, 70), QPointF(width() - 24, 70));
    QStringList categories =
        m_launchpad ? QStringList{"全部", "开发者工具", "社交",       "效率与财务", "工具",
                                  "娱乐", "创意",       "信息与阅读", "其他"}
                    : QStringList{"全部", "应用程序", "文件", "操作", "剪贴板"};
    const qreal chipWidth = (width() - 48. - (categories.size() - 1) * 7) / categories.size();
    for (int i = 0; i < categories.size(); ++i) {
        const QString cat = categories[i];
        const QString id = cat == "全部" ? QString{}
            : cat == "剪贴板" ? QLatin1String(clipboardCategory) : cat;
        QRectF r(24 + i * (chipWidth + 7), 82, chipWidth, 27);
        button(p, r, cat, m_category == id);
        addHit(r, "category:" + id, cat, [this, id] { selectCategory(id); });
    }
    const QRectF clip = resultViewport();
    if (clip.isEmpty())
        return;
    p.save();
    p.setClipRect(clip);
    p.setOpacity(m_resultOpacity);
    const qreal cellWidth = clip.width() / m_columns;
    for (int i = 0; i < m_results.size(); ++i) {
        const int row = i / m_columns, col = i % m_columns;
        const QRectF cell(clip.x() + col * cellWidth,
                          clip.y() + row * resultStride() - m_scroll, cellWidth, resultHeight());
        if (!cell.intersects(clip))
            continue;
        const auto &result = m_results[i];
        if (i == m_selected) {
            p.setPen(QColor(225, 245, 255, 30));
            p.setBrush(QColor(205, 235, 250, 25));
            p.drawRoundedRect(cell.adjusted(4, 0, -4, -3), 12, 12);
        }
        if (clipboardMode()) {
            const QRectF icon(cell.left() + 12, cell.center().y() - 18, 36, 36);
            if (result.icon.isNull()) {
                glyph(p, icon.adjusted(6, 6, -6, -6), "copy", mutedInk());
            } else {
                const QSizeF size = QSizeF(result.icon.size()).scaled(icon.size(), Qt::KeepAspectRatio);
                p.drawImage(QRectF(icon.center() - QPointF(size.width(), size.height()) / 2, size),
                            result.icon);
            }
            const QRectF text = cell.adjusted(60, 0, -14, 0);
            QFont textFont = font();
            textFont.setPixelSize(14);
            const QString name = QFontMetrics(textFont).elidedText(
                result.name, Qt::ElideRight, qFloor(text.width()));
            if (result.kind == clipboardConsentKind) {
                label(p, QRectF(text.left(), text.top() + 7, text.width(), 22), name, 14, true);
                label(p, text.adjusted(0, 29, 0, -7), result.detail, 12, false, mutedInk(),
                      Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap);
            } else if (result.detail.isEmpty()) {
                label(p, text, name, 14, false);
            } else {
                label(p, text.adjusted(0, 0, 0, -21), name, 14, false);
                textFont.setPixelSize(11);
                const QString detail = QFontMetrics(textFont).elidedText(
                    result.detail, Qt::ElideRight, qFloor(text.width()));
                label(p, text.adjusted(0, 22, 0, 0), detail, 11, false, mutedInk());
            }
            addHit(cell.intersected(clip), "result:" + QString::number(i), name,
                   [this, i] { activateResult(i); });
            continue;
        }
        const qreal icon = qMin(72., cellWidth - 32);
        QRectF image(cell.center().x() - icon / 2, cell.y() + 10, icon, icon);
        p.drawImage(image, ShellIcons::styled(result.icon, result.folder));
        QFont f = font();
        f.setPixelSize(13);
        const QString name =
            QFontMetrics(f).elidedText(result.name, Qt::ElideRight, qRound(cellWidth - 16));
        label(p, QRectF(cell.x() + 7, cell.y() + icon + 17, cellWidth - 14, 22), name, 13, true, {},
              Qt::AlignCenter);
        addHit(cell.intersected(clip), "result:" + QString::number(i), result.name, [this, i] {
            m_selected = i;
            activateResult(i);
        });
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
    label(p, QRectF(25, height() - 30, width() - 50, 20),
          m_results.isEmpty() && !clipboardMode() ? QStringLiteral("输入应用名称、文件名或系统操作")
                                                 : m_results.value(m_selected).detail,
          11, false, mutedInk());
}
void SearchPanel::activateResult(int index) {
    if (index < 0 || index >= m_results.size())
        return;
    activateResult(m_results[index]);
}
void SearchPanel::activateResult(Result result) {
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
    if (result.kind == 0 || result.kind == 1)
        m_apps->launch(result.id);
    else
        m_action(result.id);
}
bool SearchPanel::compact() const {
    return !m_launchpad && m_category.isEmpty() && m_search && m_search->text().isEmpty();
}
const QRect &SearchPanel::expandedGeometry() const {
    return m_launchpad ? m_launchpadGeometry : m_spotlightGeometry;
}
void SearchPanel::updatePresentation() {
    if (!isVisible() || expandedGeometry().isEmpty())
        return;
    const QRect next = compact() ? m_compactGeometry : expandedGeometry();
    if (!ShellMotion::enabled()) {
        m_resultResize.stop();
        m_resultFade.stop();
        m_resultOpacity = 1;
        applyResultGeometry(next);
        return;
    }
    const bool resizing = m_resultResize.state() == QAbstractAnimation::Running;
    if (resizing && m_resultResizeTarget == next)
        return;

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
    m_resultResize.start();
    m_resultFade.stop();
    m_resultOpacity = 1;
    const int fadeDuration = ShellMotion::duration("motion.searchResultsMs");
    if (!compact() && fadeDuration) {
        m_resultOpacity = 0;
        m_resultFade.setDuration(fadeDuration);
        m_resultFade.start();
    }
    layoutSurface();
}
void SearchPanel::applyResultGeometry(const QRect &area) {
    if (size() != area.size())
        setFixedSize(area.size());
    else
        layoutSurface();
    if (pos() != area.topLeft())
        move(area.topLeft());
    update();
}
int SearchPanel::quickButtonSize() const {
    const int count = int(m_quickObjects.size());
    if (count == 0 || m_compactGeometry.isEmpty())
        return 0;

    const int searchWidth = spotlightSearchInset + spotlightSearchMinimum + 12;
    const int fittingSize = (width() - searchWidth) / count - spotlightQuickButtonSpacing;
    const int collapsedHeight = m_compactGeometry.height();
    const int nativeSize = collapsedHeight >= 56 ? collapsedHeight - 2 : 54;
    return qMax(0, qMin(qMin(nativeSize, fittingSize), height() - 2));
}
QRect SearchPanel::quickButtonRect(int index) const {
    const int button = quickButtonSize();
    if (button == 0)
        return {};

    const int stride = button + spotlightQuickButtonSpacing;
    const int x = width() - 1 - (int(m_quickObjects.size()) - index) * stride
                  + spotlightQuickButtonSpacing;
    return QRect(x, qMax(1, (m_compactGeometry.height() - button) / 2), button, button);
}
qreal SearchPanel::resultExpansion() const {
    const int heightRange = expandedGeometry().height() - m_compactGeometry.height();
    return heightRange > 0
        ? qBound(0., qreal(height() - m_compactGeometry.height()) / heightRange, 1.)
        : (compact() ? 0. : 1.);
}
void SearchPanel::layoutSurface() {
    const bool small = compact();
    const int quickButton = quickButtonSize();
    const int quickStripWidth = quickButton > 0
        ? int(m_quickObjects.size()) * (quickButton + spotlightQuickButtonSpacing) : 0;
    const qreal expansion = resultExpansion();
    if (m_search) {
        constexpr int fieldHeight = 42;
        const qreal compactTop = (m_compactGeometry.height() - fieldHeight) / 2.;
        const int fieldTop = qMax(0, qRound(compactTop + (17. - compactTop) * expansion));
        const int trailing = small ? quickStripWidth + 95 : 95;
        m_search->setGeometry(spotlightSearchInset, fieldTop,
                              qMax(spotlightSearchMinimum, width() - trailing), fieldHeight);
    }
    const int resultWidth = expandedGeometry().isValid() ? expandedGeometry().width() : width();
    m_columns = clipboardMode() ? 1 : qMax(3, (resultWidth - 2 * resultSideMargin) / 130);
    m_scroll = qMin(m_scroll, maximumResultScroll());
    if (m_revealSelection)
        ensureSelectedVisible();
    const qreal compactRadius = qMax(0., (m_compactGeometry.height() - 2) / 2.);
    setSurfaceRect(QRectF(1, 1, qMax(1., width() - 2. - quickStripWidth * (1. - expansion)),
                         qMax(1, height() - 2)),
                   compactRadius + (24. - compactRadius) * expansion);
    for (int i = 0; i < m_quickObjects.size(); ++i) {
        setGlassObjectVisible(m_quickObjects[i], small && quickButton > 0);
        if (small && quickButton > 0) {
            const QRect button = quickButtonRect(i);
            setGlassObjectGeometry(m_quickObjects[i], button.topLeft(), button.size());
            setGlassObjectCornerRadius(m_quickObjects[i], qMin(button.width(), button.height()) / 2.);
        }
    }
}
void SearchPanel::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    layoutSurface();
}
QRect SearchPanel::resultViewport() const {
    return QRect(resultSideMargin, resultTop, qMax(0, width() - 2 * resultSideMargin),
                 qMax(0, height() - resultTop - resultBottomMargin));
}
int SearchPanel::resultHeight() const {
    if (!clipboardMode())
        return resultRowHeight;
    return clipboardSearchEnabled() ? 52 : 84;
}
int SearchPanel::resultStride() const {
    return clipboardMode() ? resultHeight() + 4 : resultRowStride;
}
int SearchPanel::maximumResultScroll() const {
    if (compact() || m_results.isEmpty() || resultViewport().isEmpty())
        return 0;

    const int lastRow = (int(m_results.size()) - 1) / m_columns;
    const int contentHeight = lastRow * resultStride() + resultHeight();
    return qMax(0, contentHeight - resultViewport().height());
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
    const int finalHeight = expandedGeometry().height() - resultTop - resultBottomMargin;
    if (resizing && visible < qMin(resultHeight(), finalHeight))
        return;

    const int rowTop = (m_selected / m_columns) * resultStride();
    const int rowBottom = rowTop + resultHeight();
    if (rowTop < m_scroll || visible < resultHeight())
        m_scroll = rowTop;
    else if (rowBottom > m_scroll + visible)
        m_scroll = rowBottom - visible;
    m_scroll = qMin(m_scroll, maximumResultScroll());
    m_revealSelection = resizing;
    update();
}
void SearchPanel::wheelEvent(QWheelEvent *e) {
    const int maximum = maximumResultScroll();
    const int delta = e->pixelDelta().isNull() ? e->angleDelta().y() / 2 : e->pixelDelta().y();
    if (!maximum || !delta) {
        e->ignore();
        return;
    }
    m_revealSelection = false;
    m_scroll = qBound(0, m_scroll - delta, maximum);
    update();
    e->accept();
}
bool SearchPanel::eventFilter(QObject *object, QEvent *event) {
    const auto *key = object == m_search && event->type() == QEvent::KeyPress
        ? static_cast<QKeyEvent *>(event)
        : nullptr;
    if (key && key->key() == Qt::Key_Escape) {
        dismiss();
        return true;
    }
    if (m_invoking && (event->type() == QEvent::KeyPress ||
                       event->type() == QEvent::InputMethod ||
                       event->type() == QEvent::MouseButtonPress ||
                       event->type() == QEvent::Wheel ||
                       event->type() == QEvent::ContextMenu)) {
        const auto *widget = qobject_cast<const QWidget *>(object);
        if (widget && widget->window() == this)
            cancelTransition();
    }
    if (key) {
        int step = 0;
        switch (key->key()) {
        case Qt::Key_Down:
            step = m_columns;
            break;
        case Qt::Key_Up:
            step = -m_columns;
            break;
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
        if (step) {
            m_selected = qBound(0, m_selected + step, qMax(0, int(m_results.size()) - 1));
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
    if (e->button() == Qt::LeftButton && hit >= 0 && m_hits[hit].id.startsWith("result:")) {
        const int index = m_hits[hit].id.mid(7).toInt();
        if (index < m_results.size()) {
            m_resultPressActive = true;
            m_pressedResult = m_results.at(index);
            m_selected = index;
            update();
            e->accept();
            return;
        }
    }
    ShellSurface::mousePressEvent(e);
}
void SearchPanel::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_resultPressActive) {
        ShellSurface::mouseReleaseEvent(e);
        return;
    }
    m_resultPressActive = false;
    const Result pressed = std::exchange(m_pressedResult, {});
    const int hit = hitAt(e->position());
    if (!pressed.id.isEmpty() && hit >= 0 && m_hits[hit].id.startsWith("result:")) {
        const auto result = m_results.value(m_hits[hit].id.mid(7).toInt());
        if (result.id == pressed.id && result.kind == pressed.kind)
            activateResult(pressed);
    }
    e->accept();
}
void SearchPanel::mouseMoveEvent(QMouseEvent *e) {
    if (m_resultPressActive && !m_pressedResult.id.isEmpty() && (e->buttons() & Qt::LeftButton) &&
        (e->position().toPoint() - m_press).manhattanLength() > QApplication::startDragDistance()) {
        const Result result = std::exchange(m_pressedResult, {});
        if (result.kind == 0) {
            auto *drag = new QDrag(this);
            auto *data = new QMimeData;
            data->setData("application/x-macdows-dock", result.id.toUtf8());
            data->setUrls({QUrl::fromLocalFile(result.id)});
            drag->setMimeData(data);
            drag->setPixmap(QPixmap::fromImage(result.icon)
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
    const QString command = item.kind == clipboardResultKind ? QStringLiteral("拷贝") : QStringLiteral("打开");
    connect(menu->addAction(command), &QAction::triggered, menu,
            [this, item] { activateResult(item); });
    if (item.kind == 0) {
        connect(menu->addAction(QStringLiteral("在程序坞中保留")), &QAction::triggered, menu,
                [this, item] { m_action("pin:" + item.id); });
        connect(menu->addAction(QStringLiteral("在资源管理器中显示")), &QAction::triggered, menu,
                [this, item] { m_apps->reveal(item.id); });
        auto *categories = new LiquidGlassMenu(font(), menu);
        categories->setTitle(QStringLiteral("分类"));
        menu->addMenu(categories);
        const auto custom = ShellPreferences::instance()->value("shell/search/categories").toMap();
        const QString current =
            custom.value(item.id, m_apps->application(item.id).category).toString();
        for (const auto &category : QStringList{"开发者工具", "社交", "效率与财务", "工具", "娱乐",
                                                "创意", "信息与阅读", "其他"}) {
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
    menu->popup(e->globalPos());
}
