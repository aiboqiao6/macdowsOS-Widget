#include "dockwindow.h"
#include "rendering/text/textpaintdevice.h"
#include "shell/desktop/desktopinput.h"
#include "dockfolderstack.h"
#include "shell/shellappearance.h"
#include "shell/shellmotion.h"
#include "shell/desktop/shellfileoperations.h"
#include <QToolTip>
#include "shell/shellicons.h"
#include "shell/settings/shellpreferences.h"
#include "ui/menus/liquidglassmenu.h"
#include "ui/dialogs/windowtransitions.h"
#include "shell/windows/windowmodel.h"
#include "shell/windows/windowmotion.h"
#include "rendering/nativewindows.h"
#include <QApplication>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QDir>
#include <QPointer>
#include <QDrag>
#include <QHideEvent>
#include <QShowEvent>
#include <QDragEnterEvent>
#include <QFileInfo>
#include "ui/dialogs/macdialog.h"
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QTextLayout>
#include <QPainterPath>
#include <QPointingDevice>
#include <QScreen>
#include <QStandardPaths>
#include <QTransform>
#include <QUrl>
#include <QVariantAnimation>
#include <QtMath>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <windowsx.h>
#endif

namespace {
constexpr qreal kDockPreviewCanvas = 128.;
constexpr qreal kDockPreviewExtent = 120.;
constexpr qreal kDockPreviewBadgeOrigin = 78.;
constexpr qreal kDockPreviewBadgeSide = 48.;

QRectF minimizedWindowContentRect(const QRectF &tile, const QSize &sourceSize) {
    if (sourceSize.isEmpty() || tile.isEmpty())
        return {};
    const qreal scale = qMin(tile.width() / sourceSize.width(), tile.height() / sourceSize.height())
        * kDockPreviewExtent / kDockPreviewCanvas;
    const QSizeF size = QSizeF(sourceSize) * scale;
    return QRectF(tile.center() - QPointF(size.width() / 2, size.height() / 2), size);
}
}

#ifdef Q_OS_WIN
// DWM supplies the retained surface. The owned window puts the application icon
// above that surface and stays outside the Dock's native input path.
class DockWindowPreviews final : public QWidget {
public:
    explicit DockWindowPreviews(QWidget *dock)
        : QWidget(dock, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                        Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput |
                        Qt::WindowDoesNotAcceptFocus), m_dock(dock) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setObjectName(QStringLiteral("desktopDockWindowBadges"));
        setProperty("windowTransitionsExcluded", true);
    }

    ~DockWindowPreviews() override {
        reset();
        NativeWindows::unregisterGlassWindow(m_badgeWindow);
    }

    void beginFrame(WId destination) {
        if (m_destination != destination) {
            reset();
            m_destination = destination;
        }
        m_frameOrder.clear();
        for (auto &preview : m_previews)
            preview.inFrame = false;
        m_handoff = false;
    }

    QSize sourceSize(WId window, quint32 process) const {
        const auto preview = m_previews.constFind(window);
        return preview != m_previews.cend() && preview->process == process
            && preview->handle ? preview->source : QSize{};
    }

    bool stage(WId window, quint32 process, QSize knownSize, const QRectF &tile,
               qreal opacity, const QImage &icon) {
        if (!m_destination || tile.isEmpty() || opacity <= 0.)
            return false;
        auto &preview = m_previews[window];
        if (preview.process != process || preview.knownSize != knownSize) {
            release(preview);
            preview = {};
            preview.process = process;
            preview.knownSize = knownSize;
        }
        const bool covered = DesktopWindowMotion::dockTransitionVisible(window);
        m_handoff |= covered;
        if (covered || preview.failed || (!preview.handle && !registerSource(window, preview)))
            return false;

        const QRectF bounds = minimizedWindowContentRect(tile, preview.source);
        const qreal scale = m_dock->devicePixelRatioF();
        const int x = qRound(bounds.left() * scale), y = qRound(bounds.top() * scale);
        const QRect mapped(x, y, qRound(bounds.right() * scale) - x, qRound(bounds.bottom() * scale) - y);
        const QRect viewport(0, 0, qRound(m_dock->width() * scale), qRound(m_dock->height() * scale));
        preview.pendingDestination = mapped.intersected(viewport);
        const QRect sourceBounds(QPoint(), preview.source);
        preview.pendingSource = sourceBounds;
        if (!preview.pendingDestination.isEmpty() && preview.pendingDestination != mapped) {
            const auto toSource = QTransform::fromScale(qreal(preview.source.width()) / mapped.width(),
                                                        qreal(preview.source.height()) / mapped.height());
            const QRect crop = preview.pendingDestination.translated(-mapped.topLeft());
            preview.pendingSource = toSource.mapRect(crop).intersected(sourceBounds);
        }
        preview.pendingOpacity = qBound(0, qRound(opacity * 255.), 255);
        if (preview.pendingDestination.isEmpty() || preview.pendingSource.isEmpty() || !preview.pendingOpacity)
            return false;
        preview.inFrame = true;
        const qreal badgeSide = tile.width() * kDockPreviewBadgeSide / kDockPreviewCanvas;
        preview.badge = {QRectF(tile.x() + tile.width() * kDockPreviewBadgeOrigin / kDockPreviewCanvas,
                               tile.y() + tile.height() * kDockPreviewBadgeOrigin / kDockPreviewCanvas,
                               badgeSide, badgeSide),
                         icon, preview.pendingOpacity / 255.};
        m_frameOrder.append(window);
        // The raster icon backs the tile until the compositor accepts its thumbnail.
        return preview.opacity > 0;
    }

    bool awaitingHandoff() const { return m_handoff; }

    bool presents(WId window) const {
        const auto preview = m_previews.constFind(window);
        return preview != m_previews.cend() && preview->handle && preview->opacity > 0;
    }

    void presentFrame() {
        for (auto preview = m_previews.begin(); preview != m_previews.end();) {
            if (preview->inFrame) {
                ++preview;
                continue;
            }
            release(*preview);
            preview = m_previews.erase(preview);
        }

        QVector<Badge> badges;
        for (const WId window : std::as_const(m_frameOrder)) {
            auto preview = m_previews.find(window);
            if (preview == m_previews.end() || !preview->handle)
                continue;
            const bool hadThumbnail = preview->opacity > 0;
            if (!commit(*preview)) {
                release(*preview);
                preview->failed = true;
                m_dock->update();
                continue;
            }
            if (!hadThumbnail && preview->opacity > 0)
                m_dock->update();
            const Badge &badge = preview->badge;
            if (!badge.icon.isNull() && badge.opacity > 0 && badge.rect.intersects(m_dock->rect())) {
                badges.append(badge);
            }
        }

        if (badges.isEmpty()) {
            m_badges.clear();
            hide();
            return;
        }
        const QRect globalBounds(m_dock->mapToGlobal(QPoint()), m_dock->size());
        const bool changed = geometry() != globalBounds || m_badges != badges;
        if (geometry() != globalBounds)
            setGeometry(globalBounds);
        m_badges = std::move(badges);
        const WId badgeWindow = winId();
        if (m_badgeWindow != badgeWindow) {
            NativeWindows::unregisterGlassWindow(m_badgeWindow);
            m_badgeWindow = badgeWindow;
            NativeWindows::registerGlassWindow(m_badgeWindow);
        }
        if (!isVisible())
            show();
        if (changed)
            update();
    }

    void reset() {
        for (auto &preview : m_previews)
            release(preview);
        m_previews.clear();
        m_frameOrder.clear();
        m_badges.clear();
        m_handoff = false;
        m_destination = 0;
        hide();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        for (const auto &badge : std::as_const(m_badges)) {
            painter.setOpacity(badge.opacity);
            painter.drawImage(badge.rect, badge.icon);
        }
    }

private:
    struct Badge {
        QRectF rect;
        QImage icon;
        qreal opacity = 0.;
        bool operator==(const Badge &other) const {
            return rect == other.rect && icon.cacheKey() == other.icon.cacheKey() && opacity == other.opacity;
        }
    };
    struct Preview {
        HTHUMBNAIL handle = nullptr;
        QSize source, knownSize;
        QRect destination, pendingDestination, sourceRect, pendingSource;
        int opacity = -1, pendingOpacity = 0;
        quint32 process = 0;
        Badge badge;
        bool inFrame = false, failed = false;
    };

    static void release(Preview &preview) {
        if (preview.handle)
            DwmUnregisterThumbnail(std::exchange(preview.handle, nullptr));
    }
    bool registerSource(WId window, Preview &preview) const {
        const auto source = reinterpret_cast<HWND>(window);
        DWORD process = 0;
        if (!GetWindowThreadProcessId(source, &process) || process != preview.process
            || FAILED(DwmRegisterThumbnail(reinterpret_cast<HWND>(m_destination), source, &preview.handle))) {
            preview.failed = true;
            return false;
        }
        SIZE native{};
        if (FAILED(DwmQueryThumbnailSourceSize(preview.handle, &native)) || native.cx <= 0 || native.cy <= 0) {
            release(preview);
            preview.failed = true;
            return false;
        }
        preview.source = QSize(native.cx, native.cy);
        return true;
    }
    static bool commit(Preview &preview) {
        const QRect &bounds = preview.pendingDestination;
        const QRect &source = preview.pendingSource;
        if (bounds == preview.destination && source == preview.sourceRect
            && preview.pendingOpacity == preview.opacity)
            return true;
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_VISIBLE;
        properties.fVisible = !bounds.isEmpty() && !source.isEmpty() && preview.pendingOpacity > 0;
        if (properties.fVisible) {
            properties.dwFlags |= DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE |
                                  DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
            properties.rcDestination = {bounds.x(), bounds.y(),
                                        bounds.x() + bounds.width(), bounds.y() + bounds.height()};
            properties.rcSource = {source.x(), source.y(),
                                   source.x() + source.width(), source.y() + source.height()};
            properties.opacity = BYTE(preview.pendingOpacity);
        }
        if (FAILED(DwmUpdateThumbnailProperties(preview.handle, &properties)))
            return false;
        preview.destination = bounds;
        preview.sourceRect = source;
        preview.opacity = preview.pendingOpacity;
        return true;
    }

    QWidget *m_dock;
    QHash<WId, Preview> m_previews;
    QVector<WId> m_frameOrder;
    QVector<Badge> m_badges;
    WId m_destination = 0, m_badgeWindow = 0;
    bool m_handoff = false;
};

// The departing Dock moves its shelf and icons over the old display's live glass.
class DockDisplayCopy final : public QtGlassFlowScene {
public:
    struct WindowTile {
        WId window;
        quint32 process;
        QSize sourceSize;
        QRectF rect;
        qreal opacity;
        QImage icon;
        bool showsBadge;
    };

    DockDisplayCopy(DockWindow& dock, QScreen *output, QVector<WindowTile> windows,
                    QPoint direction, qreal travel)
        : m_source(output), m_layout(dock.glassLayout()), m_ink(dock.transitionInk()),
          m_windows(std::move(windows)), m_direction(direction), m_travel(travel) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                      | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput
                      | Qt::WindowDoesNotAcceptFocus);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        copyTransitionMaterial(dock);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setProperty("windowTransitionsExcluded", true);
        setScreen(output);
        setGeometry(dock.geometry());
        setTransitionLayout(m_layout, QTransform());
        seedTransitionBackdrop(dock);
        if (!m_windows.isEmpty())
            m_previews = std::make_unique<DockWindowPreviews>(this);
        m_window = winId();
        NativeWindows::registerGlassWindow(m_window);
        connect(this, &QtGlassFlowScene::frameComposing, this, [this] {
            if (m_previews)
                m_previews->presentFrame();
        });
        show();
        const QPoint origin = mapToGlobal(QPoint());
        const int margin = backdropSamplingMargin();
        const QRect area = QRect(origin, size()).adjusted(-margin, -margin, margin, margin)
            .intersected(output->geometry());
        WindowTransitions::sampleBackdrop(this, area, devicePixelRatioF() * backdropRenderScale(),
            [this, bounds = area.translated(-origin)](const QImage& image) {
                setBackgroundImage(image, bounds);
            }, true);
    }

    ~DockDisplayCopy() override {
        NativeWindows::unregisterGlassWindow(m_window);
    }

    QScreen *sourceScreen() const { return m_source; }

    void setProgress(qreal progress) {
        const QPoint offset = m_direction * qRound(m_travel * progress);
        if (m_offset != offset) {
            m_offset = offset;
            setTransitionLayout(m_layout, QTransform::fromTranslate(offset.x(), offset.y()));
        }
    }

protected:
    void paintOverlay(QPainter &painter) override {
        painter.save();
        painter.drawImage(m_offset, m_ink);
        if (m_previews) {
            m_previews->beginFrame(m_window);
            for (const auto &tile : std::as_const(m_windows)) {
                const QRectF bounds = tile.rect.translated(m_offset);
                if (m_previews->stage(tile.window, tile.process, tile.sourceSize, bounds, tile.opacity,
                                      tile.showsBadge ? tile.icon : QImage{}))
                    continue;
                painter.setOpacity(tile.opacity);
                painter.drawImage(bounds, tile.icon);
            }
        }
        painter.restore();
    }

private:
    QPointer<QScreen> m_source;
    const GlassLayout m_layout;
    QImage m_ink;
    QVector<WindowTile> m_windows;
    std::unique_ptr<DockWindowPreviews> m_previews;
    QPoint m_direction, m_offset;
    qreal m_travel;
    WId m_window = 0;
};
#endif

// Dock labels use the side pill or the bottom cartouche in the same glass renderer.
class DockTooltip final : public ShellSurface {
public:
    DockTooltip() : ShellSurface("desktopDockTooltip") {
        m_textLayout.setCacheEnabled(true);
        m_fade.setEndValue(0.0);
        connect(&m_fade, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &alpha) { setWindowOpacity(alpha.toReal()); });
        connect(&m_fade, &QVariantAnimation::finished, this, [this] {
            if (m_fade.endValue().toReal() == 0.)
                hide();
        });
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setWindowFlag(Qt::WindowTransparentForInput);
        setAnimationEnabled(false);
    }
    QSize labelSize(const QString& text, int availableWidth, bool cartouche) {
        QFont textFont = font();
        textFont.setPixelSize(qRound(ShellAppearance::number("dock.tooltipFont")));
        textFont.setWeight(QFont::Normal);
        if (m_text == text && m_textLayout.font() == textFont
            && m_availableWidth == availableWidth && m_measuredCartouche == cartouche)
            return m_labelSize;
        m_text = text;
        m_availableWidth = availableWidth;
        m_measuredCartouche = cartouche;
        QString singleLine = text;
        for (qsizetype i = 0; i < singleLine.size(); ++i)
            if (singleLine.at(i).isSpace())
                singleLine[i] = QLatin1Char(' ');
        const QFontMetricsF metrics(textFont);
        const int padding = qRound(ShellAppearance::number("dock.tooltipTextPadding"));
        const int minimumWidth = cartouche ? qCeil(2 * cartoucheShoulder()) : 1;
        const int width = qMin(qMax(1, availableWidth), qMax(minimumWidth,
            qCeil(metrics.horizontalAdvance(singleLine)) + padding));
        m_lineWidth = qMax(1, width - padding);
        m_textLayout.setFont(textFont);
        m_textLayout.setText(metrics.elidedText(singleLine, Qt::ElideRight, m_lineWidth));
        QTextOption option(Qt::AlignHCenter);
        option.setWrapMode(QTextOption::NoWrap);
        m_textLayout.setTextOption(option);
        m_textLayout.beginLayout();
        auto line = m_textLayout.createLine();
        if (line.isValid())
            line.setLineWidth(m_lineWidth);
        m_textLayout.endLayout();
        m_textHeight = line.isValid() ? line.height() : metrics.height();
        const int height = qMax(qRound(ShellAppearance::number("dock.tooltipHeight")),
                                qCeil(m_textHeight) + 8);
        m_labelSize = {width, height + (cartouche ? LiquidGlassStyle::kDockLabelCartoucheReserve : 0)};
        return m_labelSize;
    }
    static constexpr qreal cartoucheShoulder() {
        return LiquidGlassStyle::kDockLabelRadius + LiquidGlassStyle::kDockLabelCartoucheWidth / 2.;
    }
    void display(const QString& text, const QRect& bounds, bool cartouche, float anchorOffset) {
        if (m_fade.state() == QAbstractAnimation::Running && m_fade.endValue().toReal() == 0.) {
            const int remaining = qRound(m_fade.duration() * (1. - windowOpacity()));
            m_fade.begin(this, 1., remaining, ShellMotion::curve("out"));
        }
        const bool changed = accessibleName() != text;
        if (changed)
            setAccessibleName(text);
        m_cartouche = cartouche;
        setDockLabelGlass(cartouche, anchorOffset);
        const int margin = shadowMargin();
        const QRect window = bounds.adjusted(-margin, -margin, margin, margin);
        if (!isVisible()) {
            setWindowOpacity(1.);
            present(window, false);
        }
        else if (geometry() != window) {
            setFixedSize(window.size());
            move(window.topLeft());
        }
        layoutLabel();
        if (changed) update();
    }
    void fadeAway(int duration) {
        if (!isVisible())
            return;
        if (duration <= 0) {
            hide();
            return;
        }
        if (m_fade.state() == QAbstractAnimation::Running && m_fade.endValue().toReal() == 0.)
            return;
        m_fade.begin(this, 0., qRound(duration * windowOpacity()), ShellMotion::curve("out"));
    }
protected:
    void hideEvent(QHideEvent *event) override {
        m_fade.stop();
        ShellSurface::hideEvent(event);
    }
    void paintOverlay(QPainter& painter) override {
        painter.setPen(ink());
        AppText::PaintDevice device(painter, ClearTypeText::FontSelection::Painter);
        QPainter textPainter(&device);
        textPainter.setPen(painter.pen());
        m_textLayout.draw(&textPainter, m_surfaceRect.center() - QPointF(m_lineWidth / 2., m_textHeight / 2.));
    }
    void resizeEvent(QResizeEvent* event) override {
        ShellSurface::resizeEvent(event);
        layoutLabel();
    }
private:
    int shadowMargin() const {
        return materialStyle() == LiquidGlassStyle::Style::LiquidGlass
            ? LiquidGlassStyle::kDockLabelShadowMargin : 0;
    }
    void layoutLabel() {
        const bool nativeGlass = materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
        const int reserve = m_cartouche ? LiquidGlassStyle::kDockLabelCartoucheReserve : 0;
        const qreal radius = nativeGlass ? LiquidGlassStyle::kDockLabelRadius
            : ShellAppearance::number("dock.tooltipRadius");
        const int margin = shadowMargin();
        setSurfaceRect(QRectF(margin, margin, qMax(1, width() - 2 * margin),
                              qMax(1, height() - 2 * margin - reserve)), radius);
    }

    QString m_text;
    QSize m_labelSize;
    int m_availableWidth = 0;
    bool m_measuredCartouche = false;
    QTextLayout m_textLayout;
    int m_lineWidth = 0;
    qreal m_textHeight = 0;
    bool m_cartouche = false;
    WindowTransitions::OpacityFade m_fade;
};

namespace {
#ifdef Q_OS_WIN
// OLE pumps the source thread's messages while QDrag::exec() is active.
// The returned action alone cannot distinguish Escape from an ignored drop.
class DockDragRelease {
public:
    DockDragRelease() : previous(s_active) {
        s_active = this;
        hook = SetWindowsHookExW(WH_GETMESSAGE, observe, nullptr, GetCurrentThreadId());
    }
    ~DockDragRelease() {
        if (hook)
            UnhookWindowsHookEx(hook);
        s_active = previous;
    }
    DockDragRelease(const DockDragRelease &) = delete;
    DockDragRelease &operator=(const DockDragRelease &) = delete;

    std::optional<POINT> releasedAt() const {
        return canceled ? std::nullopt : release;
    }

private:
    static LRESULT CALLBACK observe(int code, WPARAM removed, LPARAM data) {
        if (code == HC_ACTION && s_active) {
            const auto &message = *reinterpret_cast<const MSG *>(data);
            if ((message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN)
                && message.wParam == VK_ESCAPE)
                s_active->canceled = true;
            else if (removed == PM_REMOVE && (message.message == WM_LBUTTONUP || message.message == WM_NCLBUTTONUP))
                s_active->release = message.pt;
        }
        return CallNextHookEx(nullptr, code, removed, data);
    }

    static inline thread_local DockDragRelease *s_active = nullptr;
    DockDragRelease *previous;
    HHOOK hook = nullptr;
    bool canceled = false;
    std::optional<POINT> release;
};
#endif

bool sameExe(const QString &a, const QString &b) {
    const QString left = a == "builtin:settings" ? QCoreApplication::applicationFilePath() : a;
    const QString right = b == "builtin:settings" ? QCoreApplication::applicationFilePath() : b;
    return !left.isEmpty() && QDir::fromNativeSeparators(left).compare(
                                 QDir::fromNativeSeparators(right), Qt::CaseInsensitive) == 0;
}
bool sameUserModelId(const QString &a, const QString &b) {
    return !a.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
}

bool matchesDockApp(const DesktopApplication &app, const DesktopWindow &window) {
    if (!app.userModelId.isEmpty() && !window.userModelId.isEmpty())
        return sameUserModelId(app.userModelId, window.userModelId);
    return sameExe(app.target, window.executable);
}

QRectF interpolateRect(const QRectF &from, const QRectF &to, qreal progress) {
    return QRectF(from.topLeft() + (to.topLeft() - from.topLeft()) * progress,
                  from.size() + (to.size() - from.size()) * progress);
}
// DockBar fSize, fishSpeed and moveSpeed in the 26B131 Dock.
constexpr qreal kFishRadiusInTiles = 3.;
constexpr qreal kFishSpeedMs = 42.;
constexpr qreal kFishDragDurationMs = 270.;
const qreal kFishPeakWidth = 2 * qSin(M_PI / (4 * kFishRadiusInTiles));

qreal dockMetric(qreal tileSize, const char *key) {
    return ShellAppearance::number(key) * tileSize / ShellAppearance::number("dock.referenceIcon");
}

struct DockSize {
    qreal tile, maximumMagnification;
};

DockSize dockSizeFor(qreal extent, int count, int sectionBreaks) {
    const qreal available = qMax(1., extent - ShellAppearance::number("dock.screenInset"));
    count = qMax(1, count);
    const qreal spacing = (count - 1) * ShellAppearance::number("dock.itemGap")
        + sectionBreaks * ShellAppearance::number("dock.separatorGap") + 2 * ShellAppearance::number("dock.contentInset")
        + ShellAppearance::number("dock.extentPadding");
    const qreal restIcons = count + spacing / ShellAppearance::number("dock.referenceIcon");
    const auto *prefs = ShellPreferences::instance();
    const qreal tile = qMin<qreal>(prefs->value("shell/dock/size").toInt(), available / restIcons);
    const qreal zoomSpace = qMax(0., available - tile * restIcons);
    const qreal requestedMagnification = prefs->value("shell/dock/magnification").toInt() / 100.;
    return {tile, qMin(requestedMagnification, 1 + zoomSpace * kFishPeakWidth / (2 * tile))};
}

struct DockAxisLayout {
    DockAxisLayout(qreal extent, DockSize size, int count, int breaks, qreal zoom, qreal pointer)
        : gap(dockMetric(size.tile, "dock.itemGap")), inset(dockMetric(size.tile, "dock.contentInset")),
          separatorGap(dockMetric(size.tile, "dock.separatorGap")),
          restLength(count * (size.tile + gap) + breaks * separatorGap + 2 * inset - gap),
          restStart((extent - restLength) / 2 + inset),
          amplitude(zoom * size.tile * (size.maximumMagnification - 1) / kFishPeakWidth),
          radius(kFishRadiusInTiles * size.tile),
          center(qBound(restStart - inset, pointer, restStart + restLength - inset)) {
        const qreal start = displacement(restStart);
        const qreal length = restLength + displacement(restStart + restLength - 2 * inset) - start;
        const qreal expandedStart = restStart - inset + start;
        shelfStart = qBound(0., expandedStart, qMax(0., extent - length));
        shelfLength = qMin(extent, length);
        offset = shelfStart - expandedStart;
    }

    qreal displacement(qreal edge) const {
        const qreal unit = qBound(-1., (edge - center) / radius, 1.);
        return amplitude * qSin(unit * M_PI / 2);
    }

    qreal gap, inset, separatorGap, restLength, restStart;
    qreal amplitude, radius, center;
    qreal shelfStart, shelfLength, offset;
};

constexpr int kHoldMenuDelayMs = 500;
#ifdef Q_OS_WIN
constexpr UINT kDockAppBarMessage = WM_APP + 322;
#endif
// DockBarMouseEventHandler's digduration defaults.
constexpr int kDisplayEdgeHoldMs = 250;
constexpr int kDisplayEdgeMaxGapMs = 100;
constexpr qreal kDisplayEdgeAngle = 25.;

qreal dockDistanceAboveAndBelowTile(qreal tileSize) {
    // DockBar computes distanceTop + distanceBottom from the tile size.
    if (tileSize > 47.)
        return 16.;
    if (tileSize > 31.)
        return 12.;
    return tileSize > 23. ? 9. : 8.;
}

qreal displayEdgeAngle(QPointF movement) {
    // The native gesture uses the accumulated tangent-to-normal ratio in degrees.
    return movement.y() == 0 ? 0. : qAbs(qRadiansToDegrees(movement.x() / movement.y()));
}
constexpr int kTouchPressScaleDurationMs = 250;
constexpr qreal kTouchedTileScale = 1.2;

constexpr int kLabelFadeMs = 300;
constexpr qint64 kLaunchBouncePeriodMs = 700;
constexpr qint64 kLaunchBounceTimeoutMs = 120000;

qint64 nextLaunchLanding(qreal elapsed) {
    return qint64(std::ceil(elapsed / kLaunchBouncePeriodMs)) * kLaunchBouncePeriodMs;
}
// DockGlobals defaults and the attention branch of Tile.updateBouncing.
constexpr qint64 kAttentionInitialMs = 60000;
constexpr qint64 kAttentionIntervalMs = 60000;
constexpr qint64 kAttentionRepeatMs = 3000;
constexpr qint64 kAttentionCycleMs = 4000;

qint64 attentionPhase(qint64 elapsed) {
    if (elapsed < kAttentionInitialMs)
        return elapsed;
    const qint64 repeatsAfter = kAttentionInitialMs + kAttentionIntervalMs;
    if (elapsed < repeatsAfter)
        return -1;
    const qint64 phase = (elapsed - repeatsAfter) % kAttentionIntervalMs;
    return phase < kAttentionRepeatMs ? phase : -1;
}

qint64 nextAttentionIn(qint64 elapsed) {
    const qint64 repeatsAfter = kAttentionInitialMs + kAttentionIntervalMs;
    if (elapsed < repeatsAfter)
        return repeatsAfter - elapsed;
    return kAttentionIntervalMs - (elapsed - repeatsAfter) % kAttentionIntervalMs;
}

QRectF collapsedTile(const QRectF &bounds, int position, bool folder) {
    if (folder) {
        // Dock stacks open a slot along the shelf while keeping their full height.
        return position == 0
            ? QRectF(bounds.center().x(), bounds.top(), 0, bounds.height())
            : QRectF(bounds.left(), bounds.center().y(), bounds.width(), 0);
    }
    const QPointF pivot = position == 0 ? QPointF(bounds.center().x(), bounds.bottom())
        : QPointF(position == 1 ? bounds.left() : bounds.right(), bounds.center().y());
    return QRectF(pivot, QSizeF(0, 0));
}
Qt::DropAction dockDropAction(const QDropEvent *event,const QString& folder = {}) {
    if (!folder.isEmpty()) {
        const auto transfer = DockFolderStack::folderDropAction(event, folder);
        if (transfer != Qt::IgnoreAction || !event->mimeData()->hasFormat(DockFolderStack::dockIconMimeType))
            return transfer;
    }
    const auto actions = event->possibleActions();
    if (event->mimeData()->hasFormat(DockFolderStack::dockIconMimeType) &&
        actions.testFlag(Qt::MoveAction))
        return Qt::MoveAction;
    // Pinning and opening never transfer ownership of external files. Returning
    // MoveAction would allow a source to remove its originals after the drop.
    if (actions.testFlag(Qt::CopyAction))
        return Qt::CopyAction;
    if (actions.testFlag(Qt::LinkAction))
        return Qt::LinkAction;
    return Qt::IgnoreAction;
}
} // namespace
DockWindow::DockWindow(ApplicationCatalog *apps, WindowModel *windows,
                       std::function<void(const QString &)> action)
    : ShellSurface("desktopDock"), m_apps(apps), m_windows(windows), m_action(std::move(action)) {
    m_base = ShellAppearance::number("dock.defaultIcon");
    m_tooltip = new DockTooltip;
    m_touchPressAnimation.setDuration(kTouchPressScaleDurationMs);
    m_touchPressAnimation.setEasingCurve(QEasingCurve::InOutSine);
    connect(&m_touchPressAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_touchPressScale = value.toReal();
        updateWindowMask();
        update();
    });
    connect(&m_touchPressAnimation, &QVariantAnimation::finished, this, [this] {
        if (m_touchPressScale == 1.)
            m_touchPressedItem.clear();
    });
    m_holdMenu.setSingleShot(true);
    m_holdMenu.setTimerType(Qt::PreciseTimer);
    m_holdMenu.setInterval(kHoldMenuDelayMs);
    connect(&m_holdMenu, &QTimer::timeout, this, [this] {
        if (!isVisible() || m_dragging || m_resizeInitialSize || m_pressed < 0
            || m_pressed >= m_items.size() || !QApplication::mouseButtons().testFlag(Qt::LeftButton))
            return;
        const QPoint local = m_touchInteraction ? m_pointer.toPoint() : mapFromGlobal(QCursor::pos());
        // Fisheye collapse can relocate the touched tile while the finger is still.
        if (m_touchInteraction ? (local - m_press).manhattanLength() > QApplication::startDragDistance()
                               : indexAt(local) != m_pressed)
            return;
        const int index = std::exchange(m_pressed, -1);
        menu(index, mapToGlobal(local));
    });
    m_stack = new DockFolderStack(apps, this);
    m_stack->visualChanged = [this] { update(); };
    setAccessibleName(QStringLiteral("程序坞"));
    setProperty("windowTransitionsExcluded", true);
    setLiquidGlassSurface(LiquidGlassStyle::Surface::Dock);
    setAcceptDrops(true);
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QChronoTimer::timeout, this, &DockWindow::tick);
    connect(this, &QtGlassFlowScene::displayCadenceChanged, this, [this] {
        if (m_tick.isActive()) m_tick.setInterval(displayFrameInterval(screen()));
    });
    m_attentionWake.setSingleShot(true);
    m_attentionWake.setTimerType(Qt::PreciseTimer);
    connect(&m_attentionWake, &QTimer::timeout, this, &DockWindow::tick);
    connect(windows, &WindowModel::activeChanged, this, &DockWindow::acknowledgeAttention);
#ifdef Q_OS_WIN
    m_windowPreviews = std::make_unique<DockWindowPreviews>(this);
    m_taskbarPoll.setInterval(400);
    connect(&m_taskbarPoll, &QTimer::timeout, this, &DockWindow::hideTaskbar);
    m_inputRegionSettle.setSingleShot(true);
    m_inputRegionSettle.setInterval(120);
    connect(this, &QtGlassFlowScene::frameRendered, this, [this] {
        m_renderedInputRegion = m_inputRegion;
    });
    connect(this, &QtGlassFlowScene::frameComposing, this, &DockWindow::coverComposedFrame);
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (!m_inputRegionSettle.isActive() && m_inputRegionWindow == internalWinId()
            && m_nativeInputRegion != m_composedInputRegion
            && m_composedInputRegion.subtracted(m_nativeInputRegion).isEmpty()) {
            m_inputRegionSettle.start();
        }
    });
    connect(&m_inputRegionSettle, &QTimer::timeout, this, [this] {
        commitInputRegion(m_composedInputRegion);
    });
#endif
    m_edgePoll.setInterval(qRound(ShellAppearance::number("dock.edgePollMs")));
    m_edgePoll.setTimerType(Qt::CoarseTimer);
    m_folderSpring.setSingleShot(true);
    m_folderSpring.setInterval(qRound(ShellAppearance::number("dock.stack.springOpenMs")));
    connect(&m_folderSpring,&QTimer::timeout,this,[this] {
        if (!m_dropActive || m_dropFolder.isEmpty()) return;
        for (const auto& item:m_items) if (item.app.target==m_dropFolder) {
            m_stack->openFolder(m_dropFolder,folderStackAnchor(int(&item-m_items.constData())),m_position,true);
            break;
        }
    });
    connect(&m_edgePoll, &QTimer::timeout, this, &DockWindow::updateAutoHide);
    m_displayEdgeHold.setSingleShot(true);
    m_displayEdgeHold.setTimerType(Qt::PreciseTimer);
    m_displayEdgeHold.setInterval(kDisplayEdgeHoldMs);
    connect(&m_displayEdgeHold, &QTimer::timeout, this, &DockWindow::completeDisplayEdgeMotion);
    m_trashPoll.setInterval(1000);
    connect(&m_trashPoll, &QTimer::timeout, this, &DockWindow::refreshTrashState);
    connect(&m_trashQuery, &QFutureWatcherBase::finished, this, [this] {
        if (const auto count = m_trashQuery.result())
            setTrashFull(*count > 0);
    });
    connect(apps, &ApplicationCatalog::changed, this, &DockWindow::refreshItems);
    connect(apps, &ApplicationCatalog::launchStarted, this, [this](const QString &id) {
        startLaunchBounce(id, !id.startsWith("builtin:"));
    });
    connect(apps, &ApplicationCatalog::launchFailed, this, &DockWindow::cancelLaunchBounce);
    connect(apps, &ApplicationCatalog::launched, this, [this](const QString &id) {
        // The recent list can add a tile synchronously before launched is emitted.
        m_launchWithoutTile.remove(id);
    });
    connect(windows, &WindowModel::changed, this, &DockWindow::refreshItems);
    connect(windows, &WindowModel::dockMinimizeStarted, this, &DockWindow::refreshItems, Qt::QueuedConnection);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("shell/dock/") || key == "shell/display" ||
                    key == "shell/recent" || key == "shell/iconStyle" || key == "shell/folderColor" ||
                    key == "shell/accent")
                    applyPreferences();
            });
    applyPreferences();
}
DockWindow::~DockWindow() {
#ifdef Q_OS_WIN
    releaseWorkArea();
    restoreTaskbar();
    if (m_shellHookWindow)
        DeregisterShellHookWindow(reinterpret_cast<HWND>(m_shellHookWindow));
#endif
    delete m_stack;
    delete m_tooltip;
}

QStringList DockWindow::pinned() const {
    auto value = ShellPreferences::instance()->value("shell/dock/pins");
    return value.isValid() && !value.isNull()
               ? value.toStringList()
               : QStringList{"builtin:finder", "builtin:launchpad", "builtin:settings"};
}
void DockWindow::pin(const QString &id, int before) {
    if (m_apps->application(id).id.isEmpty())
        return;
    auto list = pinned();
    list.removeAll(id);
    list.insert(before < 0 ? list.size() : qBound(0, before, int(list.size())), id);
    ShellPreferences::instance()->setValue("shell/dock/pins", list);
}
void DockWindow::unpin(const QString &id) {
    auto list = pinned();
    list.removeAll(id);
    ShellPreferences::instance()->setValue("shell/dock/pins", list);
}
void DockWindow::setDesktopIntegrationEnabled(bool enabled) {
#ifdef Q_OS_WIN
    if (m_desktopIntegration == enabled)
        return;
    m_desktopIntegration = enabled;
    applyPreferences();
#else
    Q_UNUSED(enabled);
#endif
}

void DockWindow::applyPreferences() {
    auto *p = ShellPreferences::instance();
    const bool enabled = p->value("shell/dock/enabled", true).toBool();
#ifdef Q_OS_WIN
    if (!m_desktopIntegration || !enabled) {
        releaseWorkArea();
        restoreTaskbar();
    } else if (!m_taskbarPoll.isActive()) {
        hideTaskbar();
        m_taskbarPoll.start();
    }
#endif
    const int position = p->value("shell/dock/position").toInt();
    if (m_position != position) {
        m_itemTransition.invalidate();
        m_itemProgress = 1;
        m_retiringItems.clear();
        m_hoverInputValid = false;
        m_layoutAnchorValid = false;
        resetMagnification();
        m_pointer = QPointF(-1000, -1000);
    }
    const QString preferredDisplay = p->value("shell/display").toString();
    if (position != m_position || preferredDisplay != m_preferredDisplay) {
        resetDisplayEdgeMotion();
        clearDisplaySwitch();
        m_displayEdgeReveal = false;
    }
    m_position = position;
    m_preferredDisplay = preferredDisplay;
    const auto outputs = QGuiApplication::screens();
#ifdef Q_OS_WIN
    if (m_displayCopy && !outputs.contains(m_displayCopy->sourceScreen()))
        m_displayCopy.reset();
#endif
    QScreen *output = QGuiApplication::primaryScreen();
    if (preferredDisplay.isEmpty()) {
        if (outputs.contains(m_screen.data()))
            output = m_screen;
    } else {
        for (auto *screen : outputs) {
            if (screen->name() == preferredDisplay) {
                output = screen;
                break;
            }
        }
    }
    moveDockToScreen(output);
    refreshItems();
    if (enabled) {
        if (!isVisible()) {
            setDesktopCaptureEnabled(true);
            captureOpeningBackdrop();
            show();
#ifdef Q_OS_WIN
            if (m_desktopIntegration)
                positionOnDisplay();
#endif
        }
        raise();
        m_edgePoll.start();
        if (!m_trashPoll.isActive()) {
            refreshTrashState();
            m_trashPoll.start();
        }
        updateAutoHide();
    } else {
        finishDrag();
        m_tick.stop();
        m_edgePoll.stop();
        hide();
    }
}
void DockWindow::refreshTrashState() {
    if (!m_trashQuery.isRunning())
        m_trashQuery.setFuture(QtConcurrent::run(ShellFileOperations::recycleBinCount));
}

void DockWindow::setTrashFull(bool full) {
    if (m_trashFull == full)
        return;
    m_trashFull = full;
    for (auto &item : m_items)
        if (item.app.id == QStringLiteral("builtin:trash"))
            item.dockIcon = ShellIcons::dockTrashIcon(full);
    update();
}

QVector<DesktopWindow> DockWindow::windowsForApp(const DesktopApplication &app) const {
    QVector<DesktopWindow> matches;
    for (const auto &window : m_windows->windows()) {
        if (matchesDockApp(app, window))
            matches.append(window);
    }
    return matches;
}

void DockWindow::refreshItems() {
    QHash<QString, int> oldOrder;
    for (int i = 0; i < m_items.size(); ++i)
        oldOrder.insert(m_items[i].app.id, i);
    QVector<Item> next;
    const QStringList pins = pinned();
    auto append = [&](DesktopApplication app, bool pinned, bool special = false, int group = 0) {
        if (app.id.isEmpty())
            return;
        for (const auto &i : next)
            if (i.app.id == app.id ||
                sameUserModelId(i.app.userModelId, app.userModelId) || sameExe(i.app.target, app.target))
                return;
        Item item;
        item.dockIcon = app.id == QStringLiteral("builtin:trash")
            ? ShellIcons::dockTrashIcon(m_trashFull) : ShellIcons::dockIcon(app);
        item.app = std::move(app);
        item.pinned = pinned;
        item.special = special;
        item.group = group;
        item.running = !windowsForApp(item.app).isEmpty();
        if (auto pending = m_launchWithoutTile.find(item.app.id); pending != m_launchWithoutTile.end()) {
            const qint64 elapsed = pending->elapsed();
            if (elapsed < kLaunchBounceTimeoutMs && (!item.running || elapsed < kLaunchBouncePeriodMs))
                item.launchBounce = *pending;
            m_launchWithoutTile.erase(pending);
        }
        const int previous = oldOrder.value(item.app.id, -1);
        if (previous >= 0) {
            const auto &oldItem = m_items[previous];
            item.launchBounce = oldItem.launchBounce;
            item.stopLaunchAt = oldItem.stopLaunchAt;
            if (item.running) {
                item.attentionBounce = m_items[previous].attentionBounce;
                item.stopAttentionAt = m_items[previous].stopAttentionAt;
            }
        }
        if (item.running && item.launchBounce.isValid() && item.stopLaunchAt < 0)
            item.stopLaunchAt = nextLaunchLanding(item.launchBounce.nsecsElapsed() / 1.e6);
        next.append(std::move(item));
    };
    QStringList folderPins;
    for (const QString &id : pins) {
        const auto app = m_apps->application(id);
        if (app.folder) folderPins.append(id);
        else append(app, true);
    }
    const int firstRunning = next.size();
    for (const auto &w : m_windows->windows()) {
        bool represented = false;
        for (const auto &i : next)
            if (matchesDockApp(i.app, w))
                represented = true;
        if (!represented && !w.executable.isEmpty()) {
            DesktopApplication app;
            if (w.process == QCoreApplication::applicationPid())
                app = m_apps->application("builtin:settings");
            else if (const auto &catalog = m_apps->applications(); !w.userModelId.isEmpty()) {
                const auto match = std::find_if(catalog.cbegin(), catalog.cend(), [&w](const DesktopApplication &entry) {
                    return sameUserModelId(entry.userModelId, w.userModelId);
                });
                if (match != catalog.cend())
                    app = *match;
            }
            if (app.id.isEmpty()) {
                app.id = w.executable;
                app.target = w.executable;
                app.userModelId = w.userModelId;
                app.name = QFileInfo(w.executable).completeBaseName();
                app.icon = w.icon.isNull() ? QImage(":/desktop/application.png") : w.icon;
            }
            append(app, false, false, 1);
        }
    }
    if (ShellPreferences::instance()->value("shell/dock/recents", true).toBool()) {
        int count = 0;
        for (const QString &id :
             ShellPreferences::instance()->value("shell/recent").toStringList()) {
            if (count >= qRound(ShellAppearance::number("dock.recentLimit"))) break;
            const int previousCount = next.size();
            append(m_apps->application(id), false, false, 1);
            if (next.size() != previousCount) ++count;
        }
    }
    for (const auto& id : folderPins) append(m_apps->application(id), true, false, 2);
    auto folder =
        m_apps->application(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    folder.name = QStringLiteral("下载");
    folder.icon = QImage(":/desktop/downloads.png");
    append(folder, true, true, 2);
    const int firstMinimized = int(next.size());
    if (!ShellPreferences::instance()->value("shell/dock/minimizeIntoApp", true).toBool()) {
        for (const auto &window : m_windows->windows()) {
            const bool minimized = m_windows->stageEnabled()
                ? m_windows->stageWindowMinimized(window) : window.minimized;
            if (minimized || DesktopWindowMotion::dockTransitionVisible(window.id, true)) {
                Item item;
                item.app = m_apps->application(window.executable);
                if (item.app.icon.isNull() && item.app.nativeIcon.isNull())
                    item.app.icon = window.icon.isNull() ? QImage(":/desktop/application.png") : window.icon;
                item.dockIcon = ShellIcons::dockIcon(item.app);
                item.app.id = "window:" + QString::number(window.id);
                item.app.name = window.title;
                item.window = window.id;
                item.windowProcess = window.process;
                item.windowSize = window.visibleFrame.isEmpty() ? window.lastVisibleBounds.size()
                                                                : window.visibleFrame.size();
                item.special = true;
                item.group = 2;
                next.append(std::move(item));
            }
        }
        // Dock appends each new window tile directly before Trash.
        std::stable_sort(next.begin() + firstMinimized, next.end(), [&](const Item &left, const Item &right) {
            return oldOrder.value(left.app.id, int(m_items.size())) < oldOrder.value(right.app.id, int(m_items.size()));
        });
    }
    // Z-order and running/recent status should not change an existing app's slot.
    const auto runningEnd = std::find_if(next.begin() + firstRunning, next.end(),
                                        [](const Item &item) { return item.group != 1; });
    std::stable_sort(next.begin() + firstRunning, runningEnd, [&](const Item &left, const Item &right) {
        return oldOrder.value(left.app.id, int(m_items.size())) < oldOrder.value(right.app.id, int(m_items.size()));
    });
    append(m_apps->application("builtin:trash"), true, true, 2);
    const bool orderChanged = !std::equal(m_items.cbegin(), m_items.cend(), next.cbegin(), next.cend(),
        [](const Item &left, const Item &right) { return left.app.id == right.app.id && left.group == right.group; });
    const bool animateItems = orderChanged && isVisible() && !m_shelf.isEmpty();
    if (!orderChanged && m_itemTransition.isValid()) {
        for (int i = 0; i < next.size(); ++i) {
            next[i].transitionOrigin = m_items[i].transitionOrigin;
            next[i].transitionOpacity = m_items[i].transitionOpacity;
        }
    }
    if (animateItems) {
        QSet<QString> incoming;
        for (auto &item : next) {
            incoming.insert(item.app.id);
            const int oldIndex = oldOrder.value(item.app.id, -1);
            if (oldIndex >= 0) {
                item.transitionOrigin = m_items[oldIndex].rect;
                item.transitionOpacity = m_items[oldIndex].opacity;
            } else {
                const auto retiring = std::find_if(m_retiringItems.cbegin(), m_retiringItems.cend(),
                    [&](const Item &old) { return old.app.id == item.app.id; });
                if (retiring != m_retiringItems.cend()) {
                    item.transitionOrigin = interpolateRect(retiring->rect, collapsedTile(retiring->rect, m_position, retiring->app.folder), m_itemProgress);
                    item.transitionOpacity = retiring->opacity * (1 - m_itemProgress);
                } else {
                    item.transitionOrigin = {};
                    item.transitionOpacity = 0;
                }
            }
        }
        for (auto &item : m_retiringItems) {
            if (incoming.contains(item.app.id)) {
                item.opacity = 0;
                continue;
            }
            item.rect = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
            item.opacity *= 1 - m_itemProgress;
        }
        m_retiringItems.removeIf([](const Item &item) { return item.opacity <= 0; });
        for (const auto &item : std::as_const(m_items))
            if (!incoming.contains(item.app.id) && item.opacity > 0 && item.app.id != m_draggedId)
                m_retiringItems.append(item);
        m_shelfOrigin = m_shelf;
        m_separatorOrigins = m_separators;
        m_itemProgress = 0;
        m_itemTransition.start();
    } else if (orderChanged) {
        m_itemTransition.invalidate();
        m_itemProgress = 1;
        m_retiringItems.clear();
    }
    if (orderChanged) {
        const auto matchIndex = [&](int index) {
            if (index < 0 || index >= m_items.size())
                return -1;
            const QString &id = m_items[index].app.id;
            const auto match = std::find_if(next.cbegin(), next.cend(), [&](const Item &item) { return item.app.id == id; });
            return match == next.cend() ? -1 : int(match - next.cbegin());
        };
        m_pressed = matchIndex(m_pressed);
    }
    m_items = std::move(next);
    QVector<QPair<QString,QImage>> folders;
    for (const auto& item:m_items) if (item.app.folder && !item.app.id.startsWith("builtin:")) folders.append({item.app.target,item.dockIcon});
    m_stack->updateFolderPreviews(folders);
    setProperty("dockItemCount", m_items.size());
    positionOnDisplay();
    m_hovered = indexAt(m_pointer);
    updateTooltip();
    animate();
    update();
}

QRect DockWindow::dockWorkArea() const {
    if (!m_screen)
        return {};
    auto area = m_screen->availableGeometry();
#ifdef Q_OS_WIN
    // Draw against the outer edge of our own reservation, which Windows excludes from rcWork.
    if (m_reservedScreen == m_screen && m_reservedPosition == m_position && !m_reservedWorkArea.isEmpty()) {
        if (m_position == 0)
            area.setBottom(m_reservedWorkArea.bottom());
        else if (m_position == 1)
            area.setLeft(m_reservedWorkArea.left());
        else
            area.setRight(m_reservedWorkArea.right());
    }
#endif
    return area;
}

void DockWindow::positionOnDisplay() {
    if (!m_screen)
        return;
    const auto *preferences = ShellPreferences::instance();
#ifdef Q_OS_WIN
    const bool reserve = m_desktopIntegration && isVisible()
        && preferences->value("shell/dock/enabled", true).toBool()
        && preferences->value("shell/dock/reserve", true).toBool()
        && !preferences->value("shell/dock/autoHide").toBool();
    if (!reserve || m_reservedScreen != m_screen || m_reservedPosition != m_position)
        releaseWorkArea();
#endif
    QRect area = dockWorkArea();
    const int count = int(m_items.size());
    const DockSize fitted = dockSizeFor(m_position == 0 ? area.width() : area.height(),
                                        count, sectionBreaks(count));
    m_base = fitted.tile;
#ifdef Q_OS_WIN
    if (reserve) {
        const qreal shelf = scaledMetric("dock.shelfDepth") + scaledMetric("dock.shelfEdgeInset");
        const qreal icons = scaledMetric("dock.baselineInset");
        reserveWorkArea(qCeil(m_base + qMax(shelf, icons)));
        area = dockWorkArea();
    }
#endif
    m_maxMagnification = fitted.maximumMagnification;
    m_magnification = preferences->value("shell/dock/magnificationEnabled").toBool()
        ? m_maxMagnification : 1.;
    // Reserve the display's long axis once. Tile changes and magnification
    // only move the rendered shelf inside this transparent hit-tested band.
    const int extent = m_position == 0 ? area.width() : area.height();
    const qreal tileDepth = m_base * m_maxMagnification * 2.;
    const int depth = qMin(m_position == 0 ? area.height() : area.width(),
                           qCeil(qMax(tileDepth, m_base * ShellAppearance::number("dock.depthRatio"))
                                 + scaledMetric("dock.depthPadding")));
    QRect window;
    if (m_position == 0)
        window = QRect(area.left() + (area.width() - extent) / 2, area.bottom() - depth + 1, extent, depth);
    else
        window = QRect(m_position == 1 ? area.left() : area.right() - depth + 1,
                       area.top() + (area.height() - extent) / 2, depth, extent);
    if (window != geometry()) {
        const QPoint offset = geometry().topLeft() - window.topLeft();
        if (rect().contains(m_pointer.toPoint()))
            m_pointer += offset;
        m_layoutPointer += m_position == 0 ? offset.x() : offset.y();
        if (m_itemTransition.isValid()) {
            m_shelfOrigin.translate(offset);
            for (auto &separator : m_separatorOrigins)
                separator.translate(offset);
            for (auto &item : m_items)
                if (!item.transitionOrigin.isNull())
                    item.transitionOrigin.translate(offset);
            for (auto &item : m_retiringItems)
                item.rect.translate(offset);
        }
        setFixedSize(window.size());
        move(window.topLeft());
    }
    layoutItems();
}

void DockWindow::moveDockToScreen(QScreen *output, bool fromEdge) {
    if (!output || m_screen == output)
        return;
    clearDisplaySwitch();
    const bool animateSwitch = fromEdge && isVisible();
#ifdef Q_OS_WIN
    std::unique_ptr<DockDisplayCopy> copy;
    if (animateSwitch && m_visible > 0. && m_screen) {
        QVector<DockDisplayCopy::WindowTile> windows;
        const int iconStyle = ShellPreferences::instance()->value("shell/iconStyle").toInt();
        for (const auto &item : std::as_const(m_items)) {
            if (item.window && m_windowPreviews->presents(item.window)) {
                windows.append({item.window, item.windowProcess, item.windowSize, paintedTileRect(item),
                                item.opacity * m_visible, ShellIcons::styled(item.dockIcon, false),
                                iconStyle != 2});
            }
        }
        const QPoint outward = m_position == 0 ? QPoint(0, 1) : QPoint(m_position == 1 ? -1 : 1, 0);
        const qreal travel = m_base + dockDistanceAboveAndBelowTile(m_base) + 10.;
        copy = std::make_unique<DockDisplayCopy>(*this, m_screen, std::move(windows), outward, travel);
    }
#endif
    m_screen = output;
    m_displayEdgeReveal = false;
    resetDisplayEdgeMotion();
    m_tick.stop();
    m_hoverInputValid = false;
    m_layoutAnchorValid = false;
    m_layoutPointer = 0;
    m_hovered = -1;
    m_pressed = -1;
    m_holdMenu.stop();
    m_pointer = QPointF(-1000, -1000);
    m_left.invalidate();
    resetMagnification();
    m_itemTransition.invalidate();
    m_itemProgress = 1;
    m_retiringItems.clear();
    m_tooltip->hide();
    if (m_menu && m_menu->isVisible())
        m_menu->close();
    if (m_stack->isOpen())
        m_stack->dismiss();
#ifdef Q_OS_WIN
    m_windowPreviews->reset();
    m_inputRegionSettle.stop();
    m_inputRegion = m_renderedInputRegion = QRegion(-1, -1, 1, 1);
    m_composedInputRegion = {};
    commitInputRegion(m_inputRegion);
#endif
    setScreen(output);
    if (fromEdge) {
        m_visibilityClock.invalidate();
        m_visibilityTarget = 1.;
        m_visible = animateSwitch ? 0. : 1.;
        m_switchingDisplay = animateSwitch;
        m_displayEdgeReveal = true;
    }
    if (!m_items.isEmpty())
        positionOnDisplay();
#ifdef Q_OS_WIN
    if (isVisible())
        bindShellHook();
    m_displayCopy = std::move(copy);
#endif
    if (isVisible()) {
        refreshDisplayBackdrop(fromEdge);
        if (animateSwitch) {
            const qreal travel = dockDistanceAboveAndBelowTile(m_base);
            m_visibilityDurationMs = std::floor(1. + std::log1p(travel * .5))
                * ShellAppearance::number("dock.autoHideSpeedMs");
            m_visibilityStart = 0.;
            m_visibilityClock.start();
        }
        animate();
        update();
    }
}

void DockWindow::clearDisplaySwitch() {
#ifdef Q_OS_WIN
    m_displayCopy.reset();
#endif
    if (std::exchange(m_switchingDisplay, false)) {
        m_visibilityClock.invalidate();
        m_visible = m_visibilityTarget;
    }
}

QRectF DockWindow::itemRect(int i) const {
    return i >= 0 && i < m_items.size() ? m_items[i].rect : QRectF{};
}
qreal DockWindow::scaledMetric(const char *key) const {
    return dockMetric(m_base, key);
}
int DockWindow::indexAt(QPointF point) const {
    const qreal hitX = scaledMetric("dock.hitX");
    const qreal hitY = scaledMetric("dock.hitY");
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].opacity > 0 && !m_items[i].rect.isEmpty()
            && m_items[i].rect.adjusted(-hitX, -hitY, hitX, hitY).contains(point))
            return i;
    return -1;
}
qreal DockWindow::launchBounceFraction(qreal elapsedMs) {
    constexpr qreal mainHopMs = 550.;
    constexpr qreal reboundMs = 130.;
    constexpr qreal reboundHeight = .12;
    const qreal phase = std::fmod(qMax(0., elapsedMs), kLaunchBouncePeriodMs);
    const auto arc = [](qreal progress) { return 4. * progress * (1. - progress); };
    if (phase < mainHopMs)
        return arc(phase / mainHopMs);
    if (phase < mainHopMs + reboundMs)
        return reboundHeight * arc((phase - mainHopMs) / reboundMs);
    return 0.;
}

qreal DockWindow::launchBounceHeight(qreal tileSize) {
    return 6. + .2 * (tileSize - 8.);
}

qreal DockWindow::attentionBounceFraction(qreal elapsedMs) {
    const qint64 wholeMs = qint64(elapsedMs);
    const qint64 phase = attentionPhase(wholeMs);
    if (phase < 0)
        return 0.;
    const qreal progress = (phase % kAttentionCycleMs + (elapsedMs - wholeMs)) / kAttentionCycleMs;
    const qreal distanceFromPeak = 2. * progress - 1.;
    return 1. - distanceFromPeak * distanceFromPeak;
}

void DockWindow::startLaunchBounce(const QString &appId, bool deferUntilTile) {
    if (!isVisible() || !ShellPreferences::instance()->value("shell/dock/bounce", true).toBool())
        return;
    const auto item = std::find_if(m_items.begin(), m_items.end(), [&appId](const Item &candidate) {
        return !candidate.window && !candidate.app.folder &&
            (candidate.app.id == appId || sameExe(candidate.app.target, appId));
    });
    if (item == m_items.end()) {
        if (deferUntilTile && !m_launchWithoutTile.contains(appId)
            && windowsForApp(m_apps->application(appId)).isEmpty())
            m_launchWithoutTile[appId].start();
        return;
    }
    if (item->running || item->launchBounce.isValid())
        return;
    item->launchBounce.start();
    item->stopLaunchAt = -1;
    animate();
}

void DockWindow::cancelLaunchBounce(const QString &appId) {
    m_launchWithoutTile.remove(appId);
    for (auto& item : m_items) {
        if (item.launchBounce.isValid() && (item.app.id == appId || sameExe(item.app.target, appId))) {
            const qreal elapsed = item.launchBounce.nsecsElapsed() / 1.e6;
            const auto landing = nextLaunchLanding(elapsed);
            if (item.stopLaunchAt < 0 || landing < item.stopLaunchAt)
                item.stopLaunchAt = landing;
        }
    }
    animate();
}

void DockWindow::beginAttention(quintptr id) {
    if (!isVisible())
        return;
    const auto &windows = m_windows->windows();
    const auto request = std::find_if(windows.cbegin(), windows.cend(),
        [id](const DesktopWindow &window) { return window.id == id; });
    if (request == windows.cend() || request->active)
        return;
    const auto existing = m_windows->forApplication(request->executable);
    if (std::any_of(existing.cbegin(), existing.cend(), [](const auto &window) { return window.active; }))
        return;
    for (auto &item : m_items) {
        if (!item.running || item.window || !matchesDockApp(item.app, *request))
            continue;
        if (!item.attentionBounce.isValid() || item.stopAttentionAt >= 0) {
            item.stopAttentionAt = -1;
            item.attentionBounce.start();
            m_attentionVisible = true;
            updateAutoHide();
            animate();
        }
        return;
    }
}

void DockWindow::acknowledgeAttention(quintptr id) {
    const auto active = m_windows->activeWindow();
    if (!id || active.id != id)
        return;
    for (auto &item : m_items) {
        if (!item.attentionBounce.isValid() || !matchesDockApp(item.app, active))
            continue;
        const qint64 elapsed = item.attentionBounce.elapsed();
        const qint64 phase = attentionPhase(elapsed);
        if (phase < 0 || phase == 0) {
            item.attentionBounce.invalidate();
        } else if (item.stopAttentionAt < 0) {
            item.stopAttentionAt = elapsed + kAttentionCycleMs - phase % kAttentionCycleMs;
        }
    }
    animate();
}

bool DockWindow::updateAttention() {
    constexpr qint64 noWake = std::numeric_limits<qint64>::max();
    qint64 wakeIn = noWake;
    bool active = false;
    for (auto &item : m_items) {
        if (!item.attentionBounce.isValid())
            continue;
        const qint64 elapsed = item.attentionBounce.elapsed();
        if (item.stopAttentionAt >= 0 && elapsed >= item.stopAttentionAt) {
            item.attentionBounce.invalidate();
            continue;
        }
        if (attentionPhase(elapsed) >= 0) {
            active = true;
        } else if (item.stopAttentionAt < 0) {
            wakeIn = qMin(wakeIn, nextAttentionIn(elapsed));
        } else {
            item.attentionBounce.invalidate();
        }
    }
    if (wakeIn == noWake) {
        m_attentionWake.stop();
    } else if (!m_attentionWake.isActive() || qAbs(m_attentionWake.remainingTime() - wakeIn) > 2) {
        m_attentionWake.start(int(wakeIn));
    }
    if (m_attentionVisible != active) {
        m_attentionVisible = active;
        updateAutoHide();
    }
    return active;
}

int DockWindow::sectionBreaks(int end) const {
    int breaks = 0;
    for (int i = 1; i < end; ++i)
        if (m_items[i].group != m_items[i - 1].group)
            ++breaks;
    return breaks;
}

void DockWindow::layoutItems() {
    const bool horizontal = m_position == 0;
    const qreal hidden = (1 - m_visible) * autoHideTravel();
    const qreal axisExtent = horizontal ? width() : height();
    const int count = int(m_items.size());
    const DockAxisLayout axis(axisExtent, {m_base, m_maxMagnification}, count, sectionBreaks(count),
                              m_zoomLevel, m_layoutPointer);
    const qreal itemGap = axis.gap;
    const qreal separatorGap = axis.separatorGap;
    m_separators.clear();
    qreal slot = axis.restStart;
    // Drag insertion continues to use the untransformed slot positions.
    for (int i = 0; i < m_items.size(); ++i) {
        if (i > 0 && m_items[i].group != m_items[i - 1].group)
            slot += separatorGap;
        m_items[i].restCenter = slot + m_base / 2;
        slot += m_base + itemGap;
    }
    QList<int> visualOrder;
    if (!m_reorderId.isEmpty()) {
        const auto from = std::find_if(m_items.cbegin(), m_items.cend(),
            [this](const Item &item) { return item.app.id == m_reorderId; });
        if (from != m_items.cend()) {
            const auto before = std::find_if(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
                return item.group > from->group || (item.group == from->group && (item.special || item.app.id == m_reorderBefore));
            });
            const int fromIndex = int(from - m_items.cbegin());
            int beforeIndex = int(before - m_items.cbegin());
            visualOrder.reserve(m_items.size());
            for (int i = 0; i < m_items.size(); ++i)
                if (i != fromIndex)
                    visualOrder.append(i);
            if (beforeIndex > fromIndex)
                --beforeIndex;
            visualOrder.insert(beforeIndex, fromIndex);
        }
    }
    const auto visualIndex = [&](int i) { return visualOrder.isEmpty() ? i : visualOrder[i]; };
    slot = axis.restStart;
    const bool leftEdge = m_position == 1;
    const qreal crossExtent = horizontal ? height() : width();
    const qreal baselineInset = scaledMetric("dock.baselineInset") - hidden;
    const qreal baseline = leftEdge ? baselineInset : crossExtent - baselineInset;
    const qreal thickness = qMax(1. / devicePixelRatioF(), scaledMetric("dock.separatorWidth"));
    const qreal separatorHeight = m_base * ShellAppearance::number("dock.separatorHeightRatio");
    for (int i = 0; i < m_items.size(); ++i) {
        const int index = visualIndex(i);
        auto &item = m_items[index];
        if (i > 0 && item.group != m_items[visualIndex(i - 1)].group) {
            const qreal restSeparator = slot + (separatorGap - itemGap) / 2;
            const qreal separatorCenter = restSeparator + axis.displacement(restSeparator) + axis.offset;
            const qreal crossStart = leftEdge ? baseline + (m_base - separatorHeight) / 2
                                              : baseline - (m_base + separatorHeight) / 2;
            m_separators.append(horizontal
                ? QRectF(separatorCenter - thickness / 2, crossStart, thickness, separatorHeight)
                : QRectF(crossStart, separatorCenter - thickness / 2, separatorHeight, thickness));
            slot += separatorGap;
        }
        const qreal offset = axis.displacement(slot);
        item.size = m_base + axis.displacement(slot + m_base) - offset;
        const qreal cursor = slot + offset + axis.offset;
        const qreal bounce = item.attentionBounce.isValid()
            ? item.size * attentionBounceFraction(item.attentionBounce.nsecsElapsed() / 1.e6)
            : item.launchBounce.isValid()
                ? launchBounceHeight(item.size) * m_visible * launchBounceFraction(item.launchBounce.nsecsElapsed() / 1.e6) : 0.;
        const QRectF target = horizontal
            ? QRectF(cursor, baseline - item.size - bounce, item.size, item.size)
            : QRectF(m_position == 1 ? baseline + bounce : baseline - item.size - bounce,
                     cursor, item.size, item.size);
        const QRectF origin = item.transitionOrigin.isNull() ? collapsedTile(target, m_position, item.app.folder) : item.transitionOrigin;
        item.rect = m_itemProgress < 1 ? interpolateRect(origin, target, m_itemProgress) : target;
        item.opacity = item.transitionOpacity + (1 - item.transitionOpacity) * m_itemProgress;
        slot += m_base + itemGap;
    }
    const qreal depth = m_base + scaledMetric("dock.shelfDepth");
    const qreal edgeInset = scaledMetric("dock.shelfEdgeInset") - hidden;
    const qreal crossStart = leftEdge ? edgeInset : crossExtent - edgeInset - depth;
    const auto shelfRect = [=](qreal start, qreal extent) {
        return horizontal ? QRectF(start, crossStart, extent, depth)
                          : QRectF(crossStart, start, depth, extent);
    };
    m_restShelf = shelfRect((axisExtent - axis.restLength) / 2, axis.restLength);
    QRectF shelf = shelfRect(axis.shelfStart, axis.shelfLength);
    if (m_itemProgress < 1) {
        shelf = interpolateRect(m_shelfOrigin, shelf, m_itemProgress);
        for (int i = 0; i < qMin(m_separatorOrigins.size(), m_separators.size()); ++i)
            m_separators[i] = interpolateRect(m_separatorOrigins[i], m_separators[i], m_itemProgress);
    }
    // ModernFloorLayer chooses its SDF corner radius from the base tile size.
    qreal radius = 12;
    if (m_base > 127)
        radius = 48;
    else if (m_base > 63)
        radius = 28;
    else if (m_base > 47)
        radius = 22;
    else if (m_base > 31)
        radius = 15;
    m_shelf = shelf;
    static const qreal radiusScale = ShellAppearance::number("dock.radius") / 15;
    m_shelfRadius = radius * radiusScale;
    setSurfaceRect(m_shelf, m_shelfRadius);
    updateWindowMask();
}

QRect DockWindow::backdropContentRect() const {
    const QRect shelf = m_shelf.united(m_restShelf).toAlignedRect().intersected(rect());
    return shelf.isEmpty() ? rect() : shelf;
}

void DockWindow::updateWindowMask() {
    const auto trash = std::find_if(m_items.cbegin(), m_items.cend(), [this](const Item& item) {
        return item.app.id == QStringLiteral("builtin:trash")
            && item.app.id != m_reorderId && item.app.id != m_draggedId;
    });
    if (trash == m_items.cend())
        setDockTrashGlass({}, 0.f);
    else
        setDockTrashGlass(paintedTileRect(*trash), float(m_visible * trash->opacity));
#ifdef Q_OS_WIN
    // The HWND spans the display for animation. Clip its native input region
    // to the current layout so uncovered pixels reach windows in other threads.
    QRegion footprint;
    if (m_visible > 0 && !m_shelf.isEmpty()) {
        QPainterPath shelf;
        // Allow for shader edge coverage and fractional display scaling.
        shelf.addRoundedRect(m_shelf.adjusted(-1, -1, 1, 1), m_shelfRadius, m_shelfRadius);
        footprint = QRegion(shelf.toFillPolygon().toPolygon());
        const qreal hitX = scaledMetric("dock.hitX");
        const qreal hitY = scaledMetric("dock.hitY");
        for (const auto &item : m_items) {
            if (item.opacity > 0 && !item.rect.isEmpty()) {
                footprint += item.rect.adjusted(-hitX, -hitY, hitX, hitY).toAlignedRect();
                if (item.app.id == m_touchPressedItem)
                    footprint += paintedTileRect(item).toAlignedRect();
            }
        }
        for (const auto &item : m_retiringItems) {
            if (item.opacity > 0 && !item.rect.isEmpty()) {
                footprint += interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder),
                                             m_itemProgress).toAlignedRect();
            }
        }
        footprint &= rect();
    }
    // Keep a fully hidden Dock outside the native input region.
    if (footprint.isEmpty())
        footprint = QRegion(-1, -1, 1, 1);
    m_inputRegion = footprint;
#else
    ShellSurface::updateWindowMask();
#endif
}

void DockWindow::coverComposedFrame() {
#ifdef Q_OS_WIN
    const WId window = internalWinId();
    if (!window)
        return;
    const QRegion next = QTransform::fromScale(devicePixelRatioF(), devicePixelRatioF())
        .map(m_renderedInputRegion);
    if (m_inputRegionWindow != window) {
        m_composedInputRegion = next;
        commitInputRegion(next);
    } else if (next != m_composedInputRegion) {
        m_composedInputRegion = next;
        // DWM can still be showing the previous frame. Keep its pixels inside
        // the HWND region while allowing the upcoming frame to extend it.
        m_inputRegionSettle.stop();
        commitInputRegion(m_nativeInputRegion | next);
    }
    m_windowPreviews->presentFrame();
#endif
}

void DockWindow::commitInputRegion(const QRegion &nativeRegion) {
#ifdef Q_OS_WIN
    const WId window = internalWinId();
    if (!window || nativeRegion.isEmpty() ||
        (m_inputRegionWindow == window && m_nativeInputRegion == nativeRegion))
        return;
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region)
        return;
    for (const QRect &rect : nativeRegion) {
        HRGN part = CreateRectRgn(rect.left(), rect.top(), rect.x() + rect.width(), rect.y() + rect.height());
        if (!part || CombineRgn(region, region, part, RGN_OR) == ERROR) {
            if (part) DeleteObject(part);
            DeleteObject(region);
            return;
        }
        DeleteObject(part);
    }
    // Keep the Qt backing store unrestricted. The HWND region determines
    // cross-process hit testing once the composed layout settles.
    if (!SetWindowRgn(reinterpret_cast<HWND>(window), region, FALSE)) {
        DeleteObject(region);
        return;
    }
    m_nativeInputRegion = nativeRegion;
    m_inputRegionWindow = window;
#endif
}

void DockWindow::animate() {
    if (!isVisible())
        return;
    if (!m_tick.isActive()) {
        m_tick.setInterval(displayFrameInterval(screen()));
        m_tick.start();
    }
}
bool DockWindow::wantsMagnification(Qt::KeyboardModifiers modifiers) const {
    // The native pointer handler reverses the magnification preference for Control+Shift.
    const bool override = modifiers == (Qt::ControlModifier | Qt::ShiftModifier);
    return !m_touchInteraction && m_maxMagnification > 1 && ((m_magnification > 1) != override);
}

bool DockWindow::updateMagnification(bool inside) {
    if (inside) {
        m_layoutPointer = m_position == 0 ? m_pointer.x() : m_pointer.y();
        m_layoutAnchorValid = true;
    }
    const qreal target = inside && wantsMagnification(QGuiApplication::queryKeyboardModifiers()) ? 1. : 0.;
    if (target != m_zoomTarget) {
        m_zoomStart = m_zoomLevel;
        m_zoomTarget = target;
        const qreal travel = qAbs(target - m_zoomStart) * m_base * (m_maxMagnification - 1);
        m_zoomDurationMs = m_dragging ? kFishDragDurationMs
            : std::floor(1. + kFishSpeedMs * std::log1p(travel * .5));
        m_zoomClock.start();
    }
    if (!m_zoomClock.isValid())
        return false;
    const qreal progress = m_zoomClock.elapsed() / m_zoomDurationMs;
    if (progress >= 1.) {
        m_zoomLevel = m_zoomTarget;
        m_zoomClock.invalidate();
        return false;
    }
    const qreal eased = .5 - .5 * qCos(M_PI * progress);
    m_zoomLevel = m_zoomStart + (m_zoomTarget - m_zoomStart) * eased;
    return true;
}

void DockWindow::resetMagnification() {
    m_zoomLevel = 0;
    m_zoomTarget = 0;
    m_zoomClock.invalidate();
}

void DockWindow::setTouchPressedItem(const QString &id) {
    if (id.isEmpty() && m_touchPressedItem.isEmpty())
        return;
    const qreal target = id.isEmpty() ? 1. : kTouchedTileScale;
    if (m_touchPressAnimation.state() == QAbstractAnimation::Running
        && m_touchPressAnimation.endValue().toReal() == target
        && (id.isEmpty() || id == m_touchPressedItem))
        return;

    m_touchPressAnimation.stop();
    if (!id.isEmpty() && id != m_touchPressedItem) {
        m_touchPressedItem = id;
        m_touchPressScale = 1.;
    }
    if (m_touchPressScale != target) {
        m_touchPressAnimation.setStartValue(m_touchPressScale);
        m_touchPressAnimation.setEndValue(target);
        m_touchPressAnimation.start();
    } else {
        m_touchPressScale = target;
        if (target == 1.)
            m_touchPressedItem.clear();
        updateWindowMask();
        update();
    }
}

void DockWindow::endTouchInteraction() {
    if (!std::exchange(m_touchInteraction, false))
        return;
    setTouchPressedItem({});
    m_hoverInputValid = false;
    m_pointer = QPointF(-1000, -1000);
    m_hovered = -1;
    animate();
}

QRectF DockWindow::paintedTileRect(const Item &item) const {
    if (m_touchPressedItem.isEmpty() || item.app.id != m_touchPressedItem)
        return item.rect;
    const QSizeF size = item.rect.size() * m_touchPressScale;
    return QRectF(item.rect.center() - QPointF(size.width() / 2., size.height() / 2.), size);
}

QRectF DockWindow::windowPreviewRect(const Item &item, const QRectF &tile) const {
    QSize source = item.windowSize;
#ifdef Q_OS_WIN
    const QSize retained = m_windowPreviews->sourceSize(item.window, item.windowProcess);
    if (!retained.isEmpty())
        source = retained;
#endif
    const QRectF bounds = minimizedWindowContentRect(tile, source);
    return bounds.isEmpty() ? tile : bounds;
}

bool DockWindow::event(QEvent *e) {
    if (e->type() == QEvent::TouchCancel && m_touchInteraction) {
        m_pressed = -1;
        m_resizeInitialSize = 0;
        m_holdMenu.stop();
        endTouchInteraction();
    }
    return ShellSurface::event(e);
}

void DockWindow::tick() {
    const bool held = popupHoldsMagnification();
    const bool inside = QRectF(rect()).contains(m_pointer);
    bool unsettled = !held && updateMagnification(inside);
    if (m_itemTransition.isValid()) {
        const qreal progress = qMin(1., m_itemTransition.elapsed() / ShellAppearance::number("dock.itemTransitionMs"));
        // The reference Dock moves neighboring tiles at a nearly constant speed.
        m_itemProgress = progress;
        if (progress < 1) {
            unsettled = true;
        } else {
            m_itemTransition.invalidate();
            m_retiringItems.clear();
        }
    }
    if (m_visibilityClock.isValid()) {
        const qreal progress = m_visibilityDurationMs > 0
            ? m_visibilityClock.elapsed() / m_visibilityDurationMs : 1.;
        if (progress < 1.) {
            const qreal eased = .5 - .5 * qCos(M_PI * progress);
            m_visible = m_visibilityStart + (m_visibilityTarget - m_visibilityStart) * eased;
#ifdef Q_OS_WIN
            if (m_displayCopy)
                m_displayCopy->setProgress(eased);
#endif
            unsettled = true;
        } else {
            clearDisplaySwitch();
            m_visibilityClock.invalidate();
            m_visible = m_visibilityTarget;
        }
    }
    const bool bounceEnabled = ShellPreferences::instance()->value("shell/dock/bounce", true).toBool();
    for (auto &item : m_items) {
        if (!item.launchBounce.isValid())
            continue;
        const qint64 elapsed = item.launchBounce.elapsed();
        if (item.stopLaunchAt < 0 && elapsed >= kLaunchBounceTimeoutMs)
            item.stopLaunchAt = nextLaunchLanding(kLaunchBounceTimeoutMs);
        if (!bounceEnabled || (item.stopLaunchAt >= 0 && elapsed >= item.stopLaunchAt))
            item.launchBounce.invalidate();
        else
            unsettled = true;
    }
    unsettled |= updateAttention();
#ifdef Q_OS_WIN
    unsettled |= m_windowPreviews->awaitingHandoff();
#endif
    layoutItems();
    m_hovered = inside ? indexAt(m_pointer) : -1;
    updateTooltip();
    update();
    setProperty("dockAnimationTicks", property("dockAnimationTicks").toULongLong() + 1);
    setDesktopCaptureEnabled(m_switchingDisplay || m_visibilityTarget > 0 || m_visible > 0);
    if (!unsettled) {
        if (!inside && !held)
            m_layoutAnchorValid = false;
        m_tick.stop();
    }
}
void DockWindow::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const qreal fade = m_switchingDisplay ? 1. : m_visible;
    const int iconStyle = ShellPreferences::instance()->value("shell/iconStyle").toInt();
    const bool tintEmptyTrash = !m_trashFull && iconStyle == 3;
#ifdef Q_OS_WIN
    m_windowPreviews->beginFrame(internalWinId());
#endif
    const auto paintTile = [&](const Item &item, const QRectF &tile) {
        if (item.app.folder && m_stack->showsExpandedTile(item.app.target)) {
            static const QImage arrows[][2] = {
                {QImage(":/dock/stack-open-bottom-light.png"), QImage(":/dock/stack-open-bottom-dark.png")},
                {QImage(":/dock/stack-open-left-light.png"), QImage(":/dock/stack-open-left-dark.png")},
                {QImage(":/dock/stack-open-right-light.png"), QImage(":/dock/stack-open-right-dark.png")},
            };
            p.drawImage(tile, arrows[m_position][darkModeEnabled()]);
            return;
        }
        const QImage source = item.app.folder
            ? m_stack->previewIcon(item.app.target, item.dockIcon) : item.dockIcon;
        const QImage icon = !tintEmptyTrash && item.app.id == QStringLiteral("builtin:trash")
            ? source : ShellIcons::styled(source, item.app.folder && source.cacheKey() == item.dockIcon.cacheKey());
#ifdef Q_OS_WIN
        if (item.window && m_windowPreviews->stage(item.window, item.windowProcess, item.windowSize,
                                                  tile, p.opacity(), iconStyle == 2 ? QImage{} : icon))
            return;
#endif
        p.drawImage(tile, icon);
    };
    p.save();
    p.setOpacity(fade);
    p.setPen(Qt::NoPen);
    p.setBrush(ShellAppearance::color("dock.separator", darkModeEnabled()));
    for (const auto& separator : m_separators) p.drawRect(separator);
    p.restore();
    for (const auto &item : std::as_const(m_retiringItems)) {
        const QRectF retiring = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
        p.setOpacity(fade * item.opacity * (1 - m_itemProgress));
        paintTile(item, retiring);
    }
    p.setOpacity(1);
    for (int i = 0; i < m_items.size(); ++i) {
        const auto &item = m_items[i];
        if (item.app.id == m_reorderId || item.app.id == m_draggedId)
            continue;
        p.save();
        p.setOpacity(fade * item.opacity);
        const QRectF tile = paintedTileRect(item);
        paintTile(item, tile);
        if (item.running && !item.window &&
            ShellPreferences::instance()->value("shell/dock/indicators", true).toBool()) {
            p.setPen(Qt::NoPen);
            p.setBrush(ShellAppearance::color("dock.indicator", darkModeEnabled()));
            const qreal indicatorInset = scaledMetric("dock.indicatorInset");
            const QPointF dot = m_position == 0
                ? QPointF(item.rect.center().x(), m_shelf.bottom() - indicatorInset)
                : QPointF(m_position == 1 ? m_shelf.left() + indicatorInset
                                          : m_shelf.right() - indicatorInset, item.rect.center().y());
            const qreal radius = qMax(.5 / devicePixelRatioF(), scaledMetric("dock.indicatorRadius"));
            p.drawEllipse(dot, radius, radius);
        }
        p.restore();
    }
#ifdef Q_OS_WIN
    if (m_windowPreviews->awaitingHandoff())
        animate();
#endif
}
QRect DockWindow::minimizeTarget(const DesktopWindow &window) const {
    if (!isVisible() || !m_screen || m_visible < ShellAppearance::number("dock.minimizeVisibleThreshold"))
        return {};
    const QPoint origin = mapToGlobal(QPoint());
    if (ShellPreferences::instance()->value("shell/dock/minimizeIntoApp", true).toBool()) {
        for (const auto &item : m_items)
            if (!item.window && matchesDockApp(item.app, window))
                return paintedTileRect(item).translated(origin).toAlignedRect();
        return {};
    }

    for (const auto &item : m_items)
        if (item.window && item.window == window.id && item.windowProcess == window.process)
            return windowPreviewRect(item, paintedTileRect(item)).translated(origin).toAlignedRect();

    // Fit the entire shelf with the new slot before Trash.
    const auto trash = std::find_if(m_items.cbegin(), m_items.cend(), [](const Item &item) {
        return item.app.id == QStringLiteral("builtin:trash");
    });
    const int index = int(trash - m_items.cbegin());
    const int count = int(m_items.size());
    const bool startsSection = index > 0 && m_items[index - 1].group != 2;
    const int precedingBreaks = sectionBreaks(index) + int(startsSection);
    const int breaks = sectionBreaks(count) + int(index == count && startsSection);
    const QRect area = dockWorkArea();
    const bool horizontal = m_position == 0;
    const qreal extent = horizontal ? area.width() : area.height();
    const DockSize fitted = dockSizeFor(extent, count + 1, breaks);
    const DockAxisLayout axis(extent, fitted, count + 1, breaks, m_zoomLevel, m_layoutPointer);
    const qreal slot = axis.restStart + index * (fitted.tile + axis.gap) + precedingBreaks * axis.separatorGap;
    const qreal offset = axis.displacement(slot);
    const qreal leading = slot + offset + axis.offset;
    const qreal size = fitted.tile + axis.displacement(slot + fitted.tile) - offset;
    const qreal hidden = (1 - m_visible) * (fitted.tile + dockMetric(fitted.tile, "dock.hideTravel"));
    const qreal baselineInset = dockMetric(fitted.tile, "dock.baselineInset") - hidden;
    const QRectF globalTile = horizontal
        ? QRectF(area.x() + leading, area.y() + area.height() - baselineInset - size, size, size)
        : QRectF(m_position == 1 ? area.x() + baselineInset : area.x() + area.width() - baselineInset - size,
                 area.y() + leading, size, size);
    const QSize source = window.visibleFrame.isEmpty() ? window.bounds.size() : window.visibleFrame.size();
    const QRectF preview = minimizedWindowContentRect(globalTile, source);
    return (preview.isEmpty() ? globalTile : preview).toAlignedRect();
}
void DockWindow::activateWindow(quintptr id, const QString &dockItemId) {
    const auto item = std::find_if(m_items.cbegin(), m_items.cend(),
                                   [&](const Item &candidate) { return candidate.app.id == dockItemId; });
    QRect anchor;
    const bool windowTile = item != m_items.cend() && item->window;
    if (isVisible() && item != m_items.cend()) {
        QRectF tile = paintedTileRect(*item);
        if (windowTile)
            tile = windowPreviewRect(*item, tile);
        anchor = tile.translated(mapToGlobal(QPoint())).toAlignedRect();
    }
    m_windows->activateFromDock(id, anchor, m_position);
    if (windowTile)
        update();
}

void DockWindow::open(int index, bool fresh) {
    if (index < 0 || index >= m_items.size())
        return;
    const auto item = m_items[index];
    if (item.app.folder && !item.app.id.startsWith("builtin:")) {
        const bool anchorDismissed = m_stack->consumeAnchorDismissal();
        const bool sameFolder = m_stack->rootPath() == item.app.target;
        if (fresh) {
            m_stack->dismiss();
            m_apps->launch("builtin:finder", {item.app.target});
        } else if (anchorDismissed && sameFolder) {
            return;
        } else if (m_stack->isOpen() && sameFolder) {
            m_stack->dismiss();
        } else {
            m_stack->openFolder(item.app.target, folderStackAnchor(index), m_position);
        }
        updateTooltip();
        updateAutoHide();
        update();
        return;
    }
    if (item.window) {
        activateWindow(item.window, item.app.id);
        return;
    }
    if (item.app.id == "builtin:finder" && fresh) {
        startLaunchBounce(item.app.id);
        m_action("finder:new");
        return;
    }
    if (item.app.id == "builtin:launchpad") {
        m_action(item.app.id.mid(8));
        return;
    }
    const auto windows = windowsForApp(item.app);
    if (!fresh && !windows.isEmpty()) {
        const auto active = std::find_if(windows.cbegin(), windows.cend(), [](const auto &window) {
            return window.active;
        });
        const auto &current = active == windows.cend() ? windows.first() : *active;
        const bool canMinimize = current.active && (!m_windows->stageEnabled()
            || m_windows->stageDropCandidate(current.id, current.display));
        if (canMinimize && ShellPreferences::instance()->value("shell/dock/click").toInt() == 1)
            m_windows->minimize(current.id);
        else
            activateWindow(current.id, item.app.id);
    } else if (item.app.id == "builtin:settings") {
        startLaunchBounce(item.app.id);
        m_action("settings");
    } else {
        m_apps->launch(item.app.id);
    }
}
void DockWindow::trackHover(QPointF local, QPointF global) {
    const QPointF movement = global - m_leavePoint;
    if (!m_hoverInputValid && m_layoutAnchorValid
        && qMax(qAbs(movement.x()), qAbs(movement.y())) <= 1 / devicePixelRatioF())
        return;
    m_pointer = local;
    m_hoverInputValid = true;
    m_hovered = indexAt(m_pointer);
    m_left.invalidate();
    animate();
    updateTooltip();
}
bool DockWindow::isSizeHandle(QPointF point) const {
    return m_shelf.contains(point) && std::any_of(m_separators.cbegin(), m_separators.cend(),
        [point](const QRectF &separator) { return separator.adjusted(-5, -5, 5, 5).contains(point); });
}

void DockWindow::mouseMoveEvent(QMouseEvent *event) {
    if (m_resizeInitialSize && !event->buttons().testFlag(Qt::LeftButton))
        m_resizeInitialSize = 0;
    if (m_resizeInitialSize) {
        const QPoint delta = event->globalPosition().toPoint() - m_resizePress;
        const int change = m_position == 0 ? -delta.y() : m_position == 1 ? delta.x() : -delta.x();
        const int minimum = qRound(ShellAppearance::number("dock.minimumUserIcon"));
        const int maximum = qRound(ShellAppearance::number("dock.maximumUserIcon"));
        int size = qBound(minimum, m_resizeInitialSize + change, maximum);
        if (event->modifiers().testFlag(Qt::AltModifier))
            size = qBound(minimum, size / 16 * 16, maximum);
        auto *settings = ShellPreferences::instance();
        if (size != settings->value("shell/dock/size").toInt())
            settings->setValue("shell/dock/size", size);
        event->accept();
        return;
    }
    if (isSizeHandle(event->position()))
        setCursor(m_position == 0 ? Qt::SizeVerCursor : Qt::SizeHorCursor);
    else
        unsetCursor();
    if (popupHoldsMagnification()) { event->accept(); return; }
    if (m_touchInteraction)
        m_pointer = event->position();
    else if (!DesktopInput::isDirectTouch(event))
        trackHover(event->position(), event->globalPosition());
    if (m_pressed >= 0 && (event->buttons() & Qt::LeftButton) && !m_dragging &&
        (event->position().toPoint() - m_press).manhattanLength() >
            QApplication::startDragDistance()) {
        m_holdMenu.stop();
        setTouchPressedItem({});
        if (m_pressed < m_items.size() && !m_items[m_pressed].special) {
            const auto &item = m_items[m_pressed];
            const QString draggedId = item.app.id;
            const bool systemIcon = draggedId.startsWith("builtin:");
            const bool canRemove = item.pinned && !systemIcon;
            const qreal dpr = devicePixelRatioF();
            const int pixels = qMax(1, qRound(item.rect.width() * dpr));
            const auto icon = item.app.folder
                ? m_stack->previewIcon(item.app.target, item.dockIcon) : item.dockIcon;
            const bool useFolderTint = item.app.folder && icon.cacheKey() == item.dockIcon.cacheKey();
            auto pixmap = QPixmap::fromImage(ShellIcons::styled(icon, useFolderTint)).scaled(
                pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            pixmap.setDevicePixelRatio(dpr);
            m_dragging = true;
            m_draggedId = draggedId;
            update();
            auto *drag = new QDrag(this);
            auto *mime = new QMimeData;
            mime->setData(DockFolderStack::dockIconMimeType, draggedId.toUtf8());
            if (!item.pinned && !systemIcon)
                mime->setUrls({QUrl::fromLocalFile(draggedId)});
            drag->setMimeData(mime);
            drag->setPixmap(pixmap);
            const QPoint offset = (QPointF(m_press) - item.rect.topLeft()).toPoint();
            drag->setHotSpot(QPoint(qBound(0, offset.x(), qRound(pixmap.deviceIndependentSize().width())),
                                    qBound(0, offset.y(), qRound(pixmap.deviceIndependentSize().height()))));
            const QPointer<DockWindow> alive(this);
#ifdef Q_OS_WIN
            DockDragRelease release;
#endif
            const auto actions = systemIcon ? Qt::DropActions(Qt::MoveAction)
                                            : Qt::DropActions(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction);
            const auto action = drag->exec(actions, Qt::MoveAction);
            if (!alive)
                return;
            drag->deleteLater();
            bool remove = canRemove && action == Qt::LinkAction;
#ifdef Q_OS_WIN
            if (canRemove && action == Qt::IgnoreAction) {
                if (auto pixel = release.releasedAt();
                    pixel && ScreenToClient(reinterpret_cast<HWND>(winId()), &*pixel)) {
                    const qreal ratio = devicePixelRatioF();
                    remove = isDragRemovalPoint(QPointF(pixel->x / ratio, pixel->y / ratio));
                }
            }
#endif
            m_dragging = false;
            m_pressed = -1;
            m_draggedId.clear();
            endTouchInteraction();
            finishDrag();
            if (remove)
                unpin(draggedId);
        }
    }
    event->accept();
}
void DockWindow::mousePressEvent(QMouseEvent *e) {
    m_holdMenu.stop();
    if (e->button() == Qt::LeftButton && DesktopInput::isDirectTouch(e)) {
        m_touchInteraction = true;
        m_hoverInputValid = false;
        m_pointer = e->position();
        animate();
    }
    if (e->button() == Qt::LeftButton && isSizeHandle(e->position())) {
        m_resizePress = e->globalPosition().toPoint();
        m_resizeInitialSize = ShellPreferences::instance()->value("shell/dock/size").toInt();
        m_pressed = -1;
        if (m_tooltip)
            m_tooltip->hide();
        e->accept();
        return;
    }
    m_pressed = indexAt(e->position());
    if (m_touchInteraction && m_pressed >= 0)
        setTouchPressedItem(m_items[m_pressed].app.id);
    m_press = e->position().toPoint();
    if (m_pressed >= 0 && e->button() == Qt::LeftButton && e->modifiers() == Qt::NoModifier)
        m_holdMenu.start();
    if (m_tooltip) m_tooltip->hide();
    e->accept();
}
void DockWindow::mouseReleaseEvent(QMouseEvent *e) {
    m_holdMenu.stop();
    const bool touchRelease = m_touchInteraction && e->button() == Qt::LeftButton;
    if (touchRelease)
        endTouchInteraction();
    if (m_resizeInitialSize && e->button() == Qt::LeftButton) {
        m_resizeInitialSize = 0;
        if (!isSizeHandle(e->position()))
            unsetCursor();
        updateAutoHide();
        e->accept();
        return;
    }
    if (m_dragging) {
        e->accept();
        return;
    }
    const bool matchesPress = touchRelease
        ? (e->position().toPoint() - m_press).manhattanLength() <= QApplication::startDragDistance()
        : m_pressed == indexAt(e->position());
    if (m_pressed >= 0 && (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) && matchesPress)
        open(m_pressed,
             e->button() == Qt::MiddleButton || e->modifiers().testFlag(Qt::ControlModifier));
    m_pressed = -1;
    e->accept();
}
void DockWindow::leaveEvent(QEvent *) {
    if (m_touchInteraction)
        return;
    m_holdMenu.stop();
    if (m_resizeInitialSize)
        return;
    unsetCursor();
    // Windows can issue a leave when an animated tile moves out from under
    // an unmoved pointer. Wait for physical movement before releasing hover.
    const QPointF cursor = QCursor::pos();
    if (popupHoldsMagnification() || retainsHoverAt(mapFromGlobal(cursor)))
        return;
    m_leavePoint = cursor;
    m_hoverInputValid = false;
    m_pointer = QPointF(-1000, -1000);
    m_hovered = -1;
    m_left.restart();
    updateTooltip();
    animate();
}
void DockWindow::contextMenuEvent(QContextMenuEvent *event) {
    menu(indexAt(event->pos()), event->globalPos());
    event->accept();
}
void DockWindow::menu(int index, const QPoint &position) {
    m_holdMenu.stop();
    if (m_menu && m_menu->isVisible())
        return;
    if (m_touchInteraction) {
        m_pressed = -1;
        endTouchInteraction();
    }
    if (m_tooltip) m_tooltip->hide();
    if (m_stack) m_stack->dismiss();
    if (!m_menu) {
        m_menu = new LiquidGlassMenu(font(), this, LiquidGlassMenu::Presentation::Dock);
        connect(m_menu, &QMenu::aboutToHide, this, [this] { QTimer::singleShot(0, this, &DockWindow::updateAutoHide); });
    }
    m_menu->clear();
    auto action = [&](const QString &title, std::function<void()> call) {
        auto *a = m_menu->addAction(title);
        connect(a, &QAction::triggered, m_menu, std::move(call));
        return a;
    };
    if (index < 0 || index >= m_items.size()) {
        auto *prefs = ShellPreferences::instance();
        const bool hidden = prefs->value("shell/dock/autoHide").toBool();
        const bool zoom = prefs->value("shell/dock/magnificationEnabled").toBool()
            && prefs->value("shell/dock/magnification").toInt() > 100;
        action(hidden ? QStringLiteral("关闭隐藏") : QStringLiteral("启用隐藏"),
               [prefs, hidden] { prefs->setValue("shell/dock/autoHide", !hidden); });
        action(zoom ? QStringLiteral("关闭放大") : QStringLiteral("启用放大"), [prefs, zoom] {
            if (!zoom && prefs->value("shell/dock/magnification").toInt() <= 100)
                prefs->setValue("shell/dock/magnification", qRound(ShellAppearance::number("dock.defaultMagnificationPercent")));
            prefs->setValue("shell/dock/magnificationEnabled", !zoom);
        });
        auto addChoices = [this, prefs](const QString &title, const QString &key,
                                        const QStringList &labels, const QList<int> &values) {
            auto *submenu = new LiquidGlassMenu(font(), m_menu);
            submenu->setTitle(title);
            m_menu->addMenu(submenu);
            auto *group = new QActionGroup(submenu);
            const int selected = prefs->value(key).toInt();
            for (int i = 0; i < labels.size(); ++i) {
                auto *choice = submenu->addAction(labels[i]);
                group->addAction(choice);
                choice->setCheckable(true);
                const int value = values[i];
                choice->setChecked(value == selected);
                connect(choice, &QAction::triggered, submenu, [prefs, key, value] { prefs->setValue(key, value); });
            }
        };
        addChoices(QStringLiteral("置于屏幕上的位置"), "shell/dock/position",
                   {QStringLiteral("左侧"), QStringLiteral("底部"), QStringLiteral("右侧")}, {1, 0, 2});
        addChoices(QStringLiteral("最小化时使用"), "shell/dock/minimizeAnimation",
                   {QStringLiteral("神奇效果"), QStringLiteral("缩放效果")}, {DesktopWindowMotion::Genie, 0});
        m_menu->addSeparator();
        action(QStringLiteral("程序坞设置…"), [this] { m_action("settings:Desktop"); });
        const QPoint point = mapFromGlobal(position);
        const QPointF edge = m_position == 0 ? QPointF(point.x(), m_shelf.top())
            : QPointF(m_position == 1 ? m_shelf.right() : m_shelf.left(), point.y());
        popupMenu(QRect(mapToGlobal(edge.toPoint()), QSize(1, 1)),
                  QRect(position - QPoint(4, 4), QSize(9, 9)));
        return;
    }
    const auto item = m_items[index];
    const QRect anchor(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize());
    const qreal hitX = scaledMetric("dock.hitX"), hitY = scaledMetric("dock.hitY");
    const QRect hit = item.rect.adjusted(-hitX, -hitY, hitX, hitY).toAlignedRect();
    const QRect contextAnchor(mapToGlobal(hit.topLeft()), hit.size());
    if (item.app.folder && !item.app.id.startsWith("builtin:")) {
        DockFolderStack::populatePreferences(m_menu, item.app.target, [this] { update(); });
        m_menu->addSeparator();
        auto* options = new LiquidGlassMenu(font(), m_menu);
        options->setTitle(QStringLiteral("选项")); m_menu->addMenu(options);
        auto* remove = options->addAction(QStringLiteral("从程序坞中移除"));
        remove->setEnabled(item.pinned);
        connect(remove, &QAction::triggered, options, [this, id = item.app.id] { unpin(id); });
        connect(options->addAction(QStringLiteral("在文件资源管理器中定位")), &QAction::triggered,
                options, [this, path = item.app.target] { m_action(QStringLiteral("finder:reveal:") + path); });
        m_menu->addSeparator();
        action(QStringLiteral("打开“%1”").arg(item.app.name), [this, path=item.app.target] { m_apps->launch("builtin:finder", {path}); });
        popupMenu(anchor, contextAnchor);
        return;
    }
    if (item.app.id == "builtin:finder") {
        action(QStringLiteral("新建资源管理器窗口"), [this] {
            startLaunchBounce(QStringLiteral("builtin:finder"));
            m_action("finder:new");
        });
        action(QStringLiteral("查找…"), [this] { m_action("search"); });
        m_menu->addSeparator();
        action(QStringLiteral("文稿"), [this] { m_action("location:documents"); });
        action(QStringLiteral("应用程序"), [this] { m_action("location:applications"); });
        action(QStringLiteral("个人"), [this] { m_action("location:home"); });
        m_menu->addSeparator();
        action(QStringLiteral("显示所有窗口"), [this, target = item.app.target] { m_action("overview:" + target); });
        popupMenu(anchor, contextAnchor);
        return;
    }
    if (item.app.id == "builtin:trash") {
        action(QStringLiteral("打开"), [this] { m_apps->launch("builtin:trash"); });
        m_menu->addSeparator();
        action(QStringLiteral("清倒废纸篓"), [this] { m_action("emptyTrash"); });
        popupMenu(anchor, contextAnchor);
        return;
    }
    if (item.window) {
        action(QStringLiteral("显示窗口"),
               [this, id = item.window, itemId = item.app.id] { activateWindow(id, itemId); });
        action(QStringLiteral("关闭窗口"),
               [this, id = item.window] { m_windows->closeWindow(id); });
        popupMenu(anchor, contextAnchor);
        return;
    }
    action(QStringLiteral("打开"), [this, id = item.app.id] {
        for (int i = 0; i < m_items.size(); ++i)
            if (m_items[i].app.id == id) {
                open(i);
                break;
            }
    });
    if (!item.app.id.startsWith("builtin:")) {
        action(QStringLiteral("打开新窗口"), [this, id = item.app.id] {
            for (int i = 0; i < m_items.size(); ++i)
                if (m_items[i].app.id == id) {
                    open(i, true);
                    break;
                }
        });
        auto *options = new LiquidGlassMenu(font(), m_menu);
        options->setTitle(QStringLiteral("选项"));
        m_menu->addMenu(options);
        auto *keep = options->addAction(QStringLiteral("在程序坞中保留"));
        keep->setCheckable(true);
        keep->setChecked(item.pinned);
        connect(keep, &QAction::triggered, options,
                [this, id = item.app.id](bool enabled) { enabled ? pin(id) : unpin(id); });
        auto *startup = options->addAction(QStringLiteral("登录时打开"));
        startup->setCheckable(true);
        startup->setChecked(m_apps->loginStartup(item.app.id));
        startup->setEnabled(!item.app.folder);
        connect(startup, &QAction::triggered, options,
                [this, id = item.app.id](bool enabled) { m_apps->setLoginStartup(id, enabled); });
        connect(options->addAction(QStringLiteral("在资源管理器中显示")), &QAction::triggered,
                options, [this, id = item.app.id] { m_apps->reveal(id); });
    }
    const auto windows = windowsForApp(item.app);
    if (!windows.isEmpty()) {
        m_menu->addSeparator();
        for (const auto &w : windows)
            action(w.title, [this, id = w.id, itemId = item.app.id] { activateWindow(id, itemId); });
        m_menu->addSeparator();
        action(QStringLiteral("显示所有窗口"),
               [this, target = item.app.target] { m_action("overview:" + target); });
        action(QStringLiteral("隐藏"),
               [this, target = item.app.target] { m_windows->hideApplication(target); });
        action(QStringLiteral("隐藏其他"),
               [this, target = item.app.target] { m_windows->hideApplication(target, true); });
        action(QStringLiteral("显示全部"), [this] { m_windows->restoreHidden(); });
        const bool ownApplication = std::any_of(windows.cbegin(), windows.cend(), [](const auto &window) {
            return window.process == QCoreApplication::applicationPid();
        });
        action(ownApplication ? QStringLiteral("关闭应用窗口") : QStringLiteral("退出"), [this, windows] {
            for (const auto &w : windows)
                m_windows->closeWindow(w.id);
        });
        if (!ownApplication) {
            action(QStringLiteral("强制退出…"), [this, windows, name = item.app.name] {
                if (MacMessageDialog::confirm(
                        this, QStringLiteral("强制退出"),
                        QStringLiteral("强制退出 %1？未保存的更改可能丢失。").arg(name),
                        QStringLiteral("强制退出"), true))
                    m_windows->forceQuit(windows.first().id);
            });
        }
    }
    popupMenu(anchor, contextAnchor);
}
void DockWindow::popupMenu(const QRect &anchor, const QRect &contextAnchor) {
    const int gap = qRound(ShellAppearance::number("dock.menuAnchorGap"));
    const auto facingEdge = m_position == 0 ? Qt::BottomEdge : m_position == 1 ? Qt::LeftEdge : Qt::RightEdge;
    m_menu->popupAdjacent(anchor, facingEdge, gap, LiquidGlassMenu::AnchorAlignment::Leading, contextAnchor);
}
QString DockWindow::reorderBefore(QPointF position, const QString &draggedId) const {
    const auto from = std::find_if(m_items.cbegin(), m_items.cend(),
        [&](const Item &item) { return item.app.id == draggedId; });
    if (from == m_items.cend())
        return {};
    const qreal axis = m_position == 0 ? position.x() : position.y();
    for (const auto &item : m_items)
        if (item.group == from->group && item.pinned && !item.special
            && item.app.id != draggedId && axis < item.restCenter)
            return item.app.id;
    return {};
}
void DockWindow::updateReorderPreview(const QString &draggedId, const QString &beforeId) {
    if (m_reorderId == draggedId && m_reorderBefore == beforeId)
        return;
    m_reorderId = draggedId;
    m_reorderBefore = beforeId;
    if (!isVisible())
        return;
    for (auto &item : m_items) {
        item.transitionOrigin = item.rect;
        item.transitionOpacity = item.opacity;
    }
    for (auto &item : m_retiringItems) {
        item.rect = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
        item.opacity *= 1 - m_itemProgress;
    }
    m_shelfOrigin = m_shelf;
    m_separatorOrigins = m_separators;
    m_itemProgress = 0;
    m_itemTransition.start();
}
void DockWindow::trackDrag(QPointF position, const QString &draggedId) {
    const auto moving = std::find_if(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
        return item.app.id == draggedId && item.pinned && !item.special;
    });
    if (moving != m_items.cend())
        updateReorderPreview(draggedId, reorderBefore(position, draggedId));
    else if (!m_reorderId.isEmpty())
        updateReorderPreview({}, {});
    m_dropActive = true;
    m_pointer = position;
    m_hovered = indexAt(position);
    m_left.invalidate();
    setVisibilityTarget(1);
    animate();
}
void DockWindow::finishDrag() {
    updateReorderPreview({}, {});
    m_folderSpring.stop(); m_dropFolder.clear();
    m_dropActive = false;
    m_hoverInputValid = false;
    m_pointer = QPointF(-1000, -1000);
    m_hovered = -1;
    m_left.restart();
    animate();
}
QString DockWindow::documentTargetAt(QPointF position) const {
    const int index = indexAt(position);
    if (index < 0)
        return {};
    const auto &item = m_items[index];
    if (item.window || item.app.folder ||
        (item.app.id.startsWith("builtin:") && item.app.id != "builtin:finder"))
        return {};
    return item.app.id;
}
int DockWindow::pinInsertionIndex(QPointF position, const QStringList &excluded) const {
    auto order = pinned();
    order.removeIf([&](const QString &id) {
        return std::any_of(excluded.begin(), excluded.end(),
                           [&](const QString &other) { return sameExe(id, other); });
    });
    const qreal axis = m_position == 0 ? position.x() : position.y();
    for (const auto &item : m_items) {
        if (!item.pinned || item.special)
            continue;
        const auto found = std::find_if(order.begin(), order.end(), [&](const QString &id) {
            return sameExe(id, item.app.id);
        });
        const qreal center = m_position == 0 ? item.rect.center().x() : item.rect.center().y();
        if (found != order.end() && axis < center)
            return int(std::distance(order.begin(), found));
    }
    return order.size();
}
QString DockWindow::folderTargetAt(QPointF position) const {
    const int index=indexAt(position);
    return index>=0&&m_items[index].app.folder&&!m_items[index].app.id.startsWith("builtin:")
        ?m_items[index].app.target:QString{};
}
bool DockWindow::isDockDragOutside(const QDropEvent *event) const {
    return m_dragging && event->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)
        && isDragRemovalPoint(event->position());
}
void DockWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (isDockDragOutside(e)) {
        e->ignore();
        return;
    }
    const auto urls = e->mimeData()->urls();
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action != Qt::IgnoreAction && (e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType) ||
                                       std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) {
                                           return url.isLocalFile();
                                       }))) {
        trackDrag(e->position(), action == Qt::LinkAction ? QString{}
            : QString::fromUtf8(e->mimeData()->data(DockFolderStack::dockIconMimeType)));
        scheduleFolderSpring(e->position(), !e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)
                             || action == Qt::LinkAction);
        e->setDropAction(action);
        e->accept();
    } else {
        e->ignore();
    }
}
void DockWindow::dragMoveEvent(QDragMoveEvent *e) {
    if (isDockDragOutside(e)) {
        finishDrag();
        e->ignore();
        return;
    }
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action == Qt::IgnoreAction) {
        finishDrag();
        e->ignore();
        return;
    }
    trackDrag(e->position(), action == Qt::LinkAction ? QString{}
        : QString::fromUtf8(e->mimeData()->data(DockFolderStack::dockIconMimeType)));
    scheduleFolderSpring(e->position(), !e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)
                         || action == Qt::LinkAction);
    e->setDropAction(action);
    e->accept();
}
void DockWindow::dragLeaveEvent(QDragLeaveEvent *e) {
    finishDrag();
    e->accept();
}
void DockWindow::dropEvent(QDropEvent *e) {
    if (m_dropOperationPending || isDockDragOutside(e)) { e->ignore(); return; }
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action == Qt::IgnoreAction) {
        finishDrag();
        e->ignore();
        return;
    }
    const QString folder=folderTargetAt(e->position());
    if (action == Qt::LinkAction && e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)) {
        const auto source = QString::fromUtf8(e->mimeData()->data(DockFolderStack::dockIconMimeType));
        if (!folder.isEmpty() && ApplicationCatalog::createDockShortcut(source, folder)) {
            e->setDropAction(action);
            e->accept();
        } else {
            e->ignore();
            QToolTip::showText(QCursor::pos(), QStringLiteral("无法创建快捷方式"), this);
        }
        finishDrag();
        return;
    }
    if (!folder.isEmpty() && !e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)) {
        QStringList paths; for (const auto& url:e->mimeData()->urls()) paths.append(url.toLocalFile());
        const QPointer<DockWindow> guard(this); m_dropOperationPending=true; m_dropActive=true;
        const auto result=ShellFileOperations::transfer(paths,folder,action,winId());
        if (result.completed && (action != Qt::MoveAction || !result.skipped)) {
            e->setDropAction(action);
            e->accept();
        } else {
            e->ignore();
        }
        if (!guard) return;
        m_dropOperationPending=false; finishDrag();
        if (!result.error.isEmpty()) QToolTip::showText(QCursor::pos(),result.error,this);
        return;
    }
    // Freeze the actual drop target before a pin or launch changes the catalog,
    // recent list or Dock geometry. Drag-and-drop does not send mouse moves.
    const QString target = documentTargetAt(e->position());
    QStringList incoming, documents;
    if (e->mimeData()->hasFormat(DockFolderStack::dockIconMimeType)) {
        incoming.append(QString::fromUtf8(e->mimeData()->data(DockFolderStack::dockIconMimeType)));
    } else {
        for (const auto &url : e->mimeData()->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString source = QDir::cleanPath(url.toLocalFile());
            const QFileInfo file(source);
            if (!file.exists())
                continue;
            const bool fromStack = QString::fromUtf8(e->mimeData()->data(DockFolderStack::entryMimeType)) == source;
            if (fromStack || file.isDir() || QStringList{"exe", "lnk", "url", "appref-ms"}.contains(
                                    file.suffix(), Qt::CaseInsensitive))
                incoming.append(source);
            else if (!target.isEmpty())
                documents.append(source);
        }
    }
    QStringList pins;
    for (const auto &id : incoming) {
        const auto app = m_apps->application(id);
        if (!app.id.isEmpty() && std::none_of(pins.begin(), pins.end(), [&](const QString &other) {
                return sameExe(other, app.id);
            }))
            pins.append(app.id);
    }
    auto order = pinned();
    order.removeIf([&](const QString &id) {
        return std::any_of(pins.begin(), pins.end(),
                           [&](const QString &other) { return sameExe(id, other); });
    });
    int before = pinInsertionIndex(e->position(), pins);
    if (!m_reorderId.isEmpty() && pins.contains(m_reorderId)) {
        const QString beforeId = reorderBefore(e->position(), m_reorderId);
        const int index = order.indexOf(beforeId);
        before = index < 0 ? order.size() : index;
    }
    for (const auto &id : pins)
        order.insert(before++, id);
    finishDrag();
    if (!pins.isEmpty())
        ShellPreferences::instance()->setValue("shell/dock/pins", order);
    const bool launched = !documents.isEmpty() && m_apps->launch(target, documents);
    if (!pins.isEmpty() || launched) {
        e->setDropAction(action);
        e->accept();
    } else {
        e->ignore();
    }
}
void DockWindow::resizeEvent(QResizeEvent *e) {
    m_inputRegionSettle.stop();
    m_inputRegionWindow = 0;
    ShellSurface::resizeEvent(e);
    layoutItems();
}
bool DockWindow::dockContains(QPointF point, qreal slop) const {
    // Keep the resting strip interactive while the animated shelf moves at the edges.
    // Otherwise the window under a stationary pointer can alternate every few frames.
    return m_shelf.adjusted(-slop, -slop, slop, slop).contains(point)
        || m_restShelf.adjusted(-slop, -slop, slop, slop).contains(point)
        || indexAt(point) >= 0;
}
bool DockWindow::retainsHoverAt(QPointF point) const {
    const qreal nativePixel = 1 / devicePixelRatioF();
    return m_hoverInputValid && QRectF(rect()).contains(point)
        && qAbs(point.x() - m_pointer.x()) <= nativePixel
        && qAbs(point.y() - m_pointer.y()) <= nativePixel;
}
bool DockWindow::isDragRemovalPoint(QPointF point) const {
    const qreal distance = scaledMetric("dock.dragRemovalDistance");
    if (m_position == 1)
        return point.x() >= m_restShelf.right() + distance;
    if (m_position == 2)
        return point.x() <= m_restShelf.left() - distance;
    return point.y() <= m_restShelf.top() - distance;
}
bool DockWindow::edgeAt(QPointF point) const {
    if (!QRectF(rect()).contains(point))
        return false;
    const qreal depth = ShellAppearance::number("dock.edgeHitWidth");
    if (m_position == 0)
        return point.y() >= height() - depth && point.x() >= m_restShelf.left() && point.x() <= m_restShelf.right();
    return point.y() >= m_restShelf.top() && point.y() <= m_restShelf.bottom()
        && (m_position == 1 ? point.x() <= depth : point.x() >= width() - depth);
}
qreal DockWindow::autoHideTravel() const {
    return m_base + (m_switchingDisplay ? dockDistanceAboveAndBelowTile(m_base) + 10.
                                        : scaledMetric("dock.hideTravel"));
}

void DockWindow::setVisibilityTarget(qreal target) {
    if (m_visibilityTarget == target)
        return;
    m_visibilityTarget = target;
    if (target > 0)
        setDesktopCaptureEnabled(true);
    m_visibilityStart = m_visible;
    const qreal distance = qAbs(target - m_visibilityStart) * autoHideTravel();
    // The native Dock uses 60 ms per step of the logarithmic travel curve.
    m_visibilityDurationMs = std::floor(1. + std::log1p(distance * .5))
        * ShellAppearance::number("dock.autoHideSpeedMs");
    m_visibilityClock.restart();
}

QScreen *DockWindow::displayAtExposedEdge() const {
#ifdef Q_OS_WIN
    POINT pointer{};
    if (!GetPhysicalCursorPos(&pointer))
        return nullptr;
    const HMONITOR monitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTONULL);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO *>(&info)))
        return nullptr;
    const RECT &bounds = info.rcMonitor;
    POINT outside = pointer;
    if (m_position == 0 && pointer.y == bounds.bottom - 1)
        ++outside.y;
    else if (m_position == 1 && pointer.x == bounds.left)
        --outside.x;
    else if (m_position == 2 && pointer.x == bounds.right - 1)
        ++outside.x;
    else
        return nullptr;
    if (MonitorFromPoint(outside, MONITOR_DEFAULTTONULL))
        return nullptr;
    const QString device = QString::fromWCharArray(info.szDevice);
    for (auto *output : QGuiApplication::screens())
        if (output->name().compare(device, Qt::CaseInsensitive) == 0)
            return output;
#endif
    return nullptr;
}

bool DockWindow::canFollowDisplayEdge() const {
    if (!isVisible() || !m_screen || !m_preferredDisplay.isEmpty()
        || m_pressed >= 0 || m_resizeInitialSize || m_touchInteraction || m_dragging
        || m_dropActive || m_dropOperationPending || popupHoldsMagnification())
        return false;
#ifdef Q_OS_WIN
    for (const int button : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2})
        if (GetAsyncKeyState(button) & 0x8000)
            return false;
#endif
    return true;
}

void DockWindow::resetDisplayEdgeMotion() {
    m_displayEdgeHold.stop();
    m_displayEdgeCandidate.clear();
    m_lastDisplayEdgeMotion.invalidate();
    m_displayEdgeMotion = {};
}

void DockWindow::observeDisplayEdgeMotion(QPoint delta) {
    QScreen *output = displayAtExposedEdge();
    if (!output || output == m_screen || !canFollowDisplayEdge()) {
        if (m_displayEdgeHold.isActive())
            resetDisplayEdgeMotion();
        return;
    }
    const QPointF motion = m_position == 0 ? QPointF(delta)
        : QPointF(delta.y(), m_position == 1 ? -qreal(delta.x()) : qreal(delta.x()));
    const bool restart = m_displayEdgeCandidate != output || !m_lastDisplayEdgeMotion.isValid()
        || m_lastDisplayEdgeMotion.elapsed() > kDisplayEdgeMaxGapMs
        || displayEdgeAngle(m_displayEdgeMotion) > kDisplayEdgeAngle;
    if (restart) {
        resetDisplayEdgeMotion();
        if (motion.y() <= 0 || displayEdgeAngle(motion) > kDisplayEdgeAngle)
            return;
        m_displayEdgeCandidate = output;
        m_displayEdgeHold.start();
    }
    m_displayEdgeMotion += motion;
    m_lastDisplayEdgeMotion.restart();
}

void DockWindow::completeDisplayEdgeMotion() {
    QScreen *output = m_displayEdgeCandidate;
    const bool pushContinues = m_lastDisplayEdgeMotion.isValid()
        && m_lastDisplayEdgeMotion.elapsed() <= kDisplayEdgeMaxGapMs
        && m_displayEdgeMotion.y() > 0
        && displayEdgeAngle(m_displayEdgeMotion) <= kDisplayEdgeAngle;
    resetDisplayEdgeMotion();
    if (!pushContinues || !output || output != displayAtExposedEdge() || !canFollowDisplayEdge())
        return;
    moveDockToScreen(output, true);
    updateAutoHide();
}

void DockWindow::updateAutoHide() {
    const QPoint pos = mapFromGlobal(QCursor::pos());
    if (!popupHoldsMagnification() && m_layoutAnchorValid && !m_tick.isActive()
        && !m_dragging && !m_dropActive && !dockContains(pos) && QRectF(rect()).contains(m_pointer))
        leaveEvent(nullptr);
#ifdef Q_OS_WIN
    // A stationary pointer can outlive a tile passing beneath it. Clear hover
    // when it moves off the native region, where we no longer get mouse events.
    if (m_hoverInputValid && !m_dragging && !m_dropActive && !m_inputRegion.contains(pos)
        && !retainsHoverAt(pos))
        leaveEvent(nullptr);
#endif
    if (m_displayEdgeReveal && displayAtExposedEdge() != m_screen)
        m_displayEdgeReveal = false;
    const bool holdOpen = m_switchingDisplay || m_displayEdgeReveal
        || !ShellPreferences::instance()->value("shell/dock/autoHide").toBool()
        || m_dropOperationPending || m_dragging || m_dropActive || m_resizeInitialSize || m_touchInteraction
        || m_attentionVisible || popupHoldsMagnification();
    if (holdOpen) {
        setVisibilityTarget(1);
        m_left.invalidate();
    } else {
        const qreal slop = ShellAppearance::number("dock.autoHideHitSlop");
        if (edgeAt(pos) || dockContains(pos, slop)) {
            setVisibilityTarget(1);
            m_left.invalidate();
        } else {
            if (!m_left.isValid())
                m_left.start();
            if (m_left.elapsed() > ShellAppearance::number("dock.autoHideDelayMs"))
                setVisibilityTarget(0);
        }
    }
    if (m_visibilityClock.isValid())
        animate();
}
bool DockWindow::nativeEvent(const QByteArray &kind, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    auto *msg = static_cast<MSG *>(message);
    if (msg->message == kDockAppBarMessage && msg->wParam == ABN_POSCHANGED && m_appBarWindow) {
        m_workAreaDirty = true;
        QTimer::singleShot(0, this, &DockWindow::positionOnDisplay);
    }
    if (m_appBarWindow == reinterpret_cast<WId>(msg->hwnd)
        && (msg->message == WM_WINDOWPOSCHANGED || msg->message == WM_ACTIVATE)) {
        APPBARDATA data{sizeof(data)};
        data.hWnd = msg->hwnd;
        SHAppBarMessage(msg->message == WM_ACTIVATE ? ABM_ACTIVATE : ABM_WINDOWPOSCHANGED, &data);
    }
    if (m_shellHookMessage && msg->message == m_shellHookMessage && msg->wParam == HSHELL_FLASH)
        beginAttention(quintptr(msg->lParam));
    if (msg->message == WM_CANCELMODE && m_touchInteraction) {
        m_pressed = -1;
        m_resizeInitialSize = 0;
        m_holdMenu.stop();
        endTouchInteraction();
    }
    if (msg->message == WM_MOUSEMOVE && !m_dragging && !m_dropActive && !m_touchInteraction
        && !popupHoldsMagnification() && !DesktopInput::isPromotedTouch()) {
        const qreal ratio = devicePixelRatioF();
        const QPointF local(GET_X_LPARAM(msg->lParam) / ratio, GET_Y_LPARAM(msg->lParam) / ratio);
        if (!m_hoverInputValid && dockContains(local))
            trackHover(local, mapToGlobal(local));
    }
    if (msg->message == WM_NCHITTEST) {
        POINT pixel{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &pixel);
        const qreal dpr = devicePixelRatioF();
        const bool hit = m_inputRegion.contains(QPoint(qFloor(pixel.x / dpr), qFloor(pixel.y / dpr)));
        *result = hit ? HTCLIENT : HTTRANSPARENT;
        return true;
    }
#endif
    return ShellSurface::nativeEvent(kind, message, result);
}




void DockWindow::showEvent(QShowEvent *event) {
    ShellSurface::showEvent(event);
#ifdef Q_OS_WIN
    bindShellHook();
#endif
}

#ifdef Q_OS_WIN
void DockWindow::reserveWorkArea(int logicalDepth) {
    const auto *native = m_screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFO monitor{sizeof(monitor)};
    if (!native || !GetMonitorInfoW(native->handle(), &monitor))
        return;
    const WId window = winId();
    if (m_appBarWindow && m_appBarWindow != window)
        releaseWorkArea();
    const qreal dpr = m_screen->devicePixelRatio();
    const int depth = qMax(1, qRound(logicalDepth * dpr));
    if (m_appBarWindow && !m_workAreaDirty && m_reservedDepth == depth)
        return;
    APPBARDATA data{sizeof(data)};
    data.hWnd = reinterpret_cast<HWND>(window);
    if (!m_appBarWindow) {
        data.uCallbackMessage = kDockAppBarMessage;
        if (!SHAppBarMessage(ABM_NEW, &data))
            return;
        m_appBarWindow = window;
    }
    data.uEdge = m_position == 0 ? ABE_BOTTOM : m_position == 1 ? ABE_LEFT : ABE_RIGHT;
    data.rc = monitor.rcMonitor;
    SHAppBarMessage(ABM_QUERYPOS, &data);
    if (m_position == 0)
        data.rc.top = data.rc.bottom - depth;
    else if (m_position == 1)
        data.rc.right = data.rc.left + depth;
    else
        data.rc.left = data.rc.right - depth;
    const QRect request(data.rc.left, data.rc.top, data.rc.right - data.rc.left, data.rc.bottom - data.rc.top);
    if (m_requestedWorkArea != request) {
        SHAppBarMessage(ABM_SETPOS, &data);
        m_requestedWorkArea = request;
        const auto origin = m_screen->geometry().topLeft();
        m_reservedWorkArea = QRect(origin + QPoint(qRound((data.rc.left - monitor.rcMonitor.left) / dpr),
                                                    qRound((data.rc.top - monitor.rcMonitor.top) / dpr)),
                                  QSize(qRound((data.rc.right - data.rc.left) / dpr),
                                        qRound((data.rc.bottom - data.rc.top) / dpr)));
    }
    m_reservedDepth = depth;
    m_reservedScreen = m_screen;
    m_reservedPosition = m_position;
    m_workAreaDirty = false;
}

void DockWindow::releaseWorkArea() {
    if (!m_appBarWindow)
        return;
    APPBARDATA data{sizeof(data)};
    data.hWnd = reinterpret_cast<HWND>(std::exchange(m_appBarWindow, 0));
    SHAppBarMessage(ABM_REMOVE, &data);
    m_reservedScreen.clear();
    m_requestedWorkArea = {};
    m_reservedWorkArea = {};
    m_reservedPosition = -1;
    m_workAreaDirty = true;
}

void DockWindow::hideTaskbar() {
    const HWND main = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!main)
        return;
    const auto id = reinterpret_cast<WId>(main);
    APPBARDATA data{sizeof(data)};
    data.hWnd = main;
    const auto state = SHAppBarMessage(ABM_GETSTATE, &data);
    if (!m_originalTaskbarState)
        m_originalTaskbarState = state;
    QList<HWND> taskbars{main};
    for (HWND secondary = nullptr; (secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr));)
        taskbars.append(secondary);
    for (const auto window : taskbars)
        if (IsWindowVisible(window))
            m_hiddenTaskbars.insert(reinterpret_cast<WId>(window));
    if (!(state & ABS_AUTOHIDE)) {
        // Hiding the HWND alone leaves Explorer's strip reserved in the Windows work area.
        data.lParam = state | ABS_AUTOHIDE;
        SHAppBarMessage(ABM_SETSTATE, &data);
    }
    for (const auto window : taskbars)
        if (IsWindowVisible(window))
            ShowWindowAsync(window, SW_HIDE);
    if (std::exchange(m_taskbarWindow, id) != id) {
        releaseWorkArea();
        QTimer::singleShot(0, this, &DockWindow::positionOnDisplay);
    }
}

void DockWindow::restoreTaskbar() {
    m_taskbarPoll.stop();
    if (!m_originalTaskbarState)
        return;
    const HWND main = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (main) {
        APPBARDATA data{sizeof(data)};
        data.hWnd = main;
        if (SHAppBarMessage(ABM_GETSTATE, &data) != *m_originalTaskbarState) {
            data.lParam = *m_originalTaskbarState;
            SHAppBarMessage(ABM_SETSTATE, &data);
        }
        if (m_hiddenTaskbars.contains(reinterpret_cast<WId>(main)))
            ShowWindowAsync(main, SW_SHOWNOACTIVATE);
    }
    for (HWND secondary = nullptr; (secondary = FindWindowExW(nullptr, secondary, L"Shell_SecondaryTrayWnd", nullptr));)
        if (m_hiddenTaskbars.contains(reinterpret_cast<WId>(secondary)))
            ShowWindowAsync(secondary, SW_SHOWNOACTIVATE);
    m_hiddenTaskbars.clear();
    m_originalTaskbarState.reset();
    m_taskbarWindow = 0;
}

void DockWindow::bindShellHook() {
    if (!m_shellHookMessage)
        m_shellHookMessage = RegisterWindowMessageW(L"SHELLHOOK");
    const WId window = internalWinId();
    if (m_shellHookWindow && m_shellHookWindow != window)
        DeregisterShellHookWindow(reinterpret_cast<HWND>(std::exchange(m_shellHookWindow, 0)));
    if (m_shellHookMessage && window && !m_shellHookWindow
        && RegisterShellHookWindow(reinterpret_cast<HWND>(window)))
        m_shellHookWindow = window;
}
#endif

void DockWindow::hideEvent(QHideEvent* event) {
    clearDisplaySwitch();
    resetDisplayEdgeMotion();
    m_displayEdgeReveal = false;
#ifdef Q_OS_WIN
    releaseWorkArea();
    if (m_windowPreviews)
        m_windowPreviews->reset();
    if (m_shellHookWindow)
        DeregisterShellHookWindow(reinterpret_cast<HWND>(std::exchange(m_shellHookWindow, 0)));
#endif
    m_attentionWake.stop();
    m_attentionVisible = false;
    m_touchPressAnimation.stop();
    m_touchInteraction = false;
    m_touchPressedItem.clear();
    m_touchPressScale = 1.;
    m_holdMenu.stop();
    m_pressed = -1;
    m_trashPoll.stop();
    m_resizeInitialSize = 0;
    unsetCursor();
    m_inputRegionSettle.stop();
    m_inputRegionWindow = 0;
    m_hoverInputValid = false;
    m_layoutAnchorValid = false;
    resetMagnification();
    m_itemTransition.invalidate();
    m_itemProgress = 1;
    m_retiringItems.clear();
    if (m_tooltip) m_tooltip->hide();
    if (m_stack) m_stack->dismiss();
    m_tick.stop();
    m_visibilityClock.invalidate();
    m_visible = m_visibilityTarget;
    m_left.invalidate();
    m_launchWithoutTile.clear();
    for (auto &item : m_items) {
        item.launchBounce.invalidate();
        item.attentionBounce.invalidate();
    }
    ShellSurface::hideEvent(event);
}

void DockWindow::updateTooltip() {
    if (!m_tooltip) return;
    if (!isVisible() || m_pressed >= 0 || m_resizeInitialSize || m_dragging || m_dropActive || m_touchInteraction
        || (QApplication::mouseButtons() & Qt::LeftButton)
        || (m_menu && m_menu->isVisible()) || (m_stack && m_stack->isOpen())) {
        m_tooltip->hide();
        return;
    }
    if (m_hovered < 0 || m_hovered >= m_items.size()
        || m_visible < ShellAppearance::number("dock.tooltipVisibleThreshold")) {
        const int fade = m_visibilityTarget == 0 && m_visibilityClock.isValid()
            ? qMax(0, qCeil(m_visibilityDurationMs - m_visibilityClock.elapsed())) : kLabelFadeMs;
        m_tooltip->fadeAway(fade);
        return;
    }
    const auto& item = m_items[m_hovered];
    const int inset = qRound(ShellAppearance::number("dock.tooltipScreenInset"));
    const QRect workArea = m_screen ? m_screen->availableGeometry() : screen()->availableGeometry();
    const QRect area = workArea.adjusted(inset, inset, -inset, -inset);
    const bool cartouche = m_position == 0 && materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
    const int gap = qRound(ShellAppearance::number("dock.tooltipGap"));
    const QRect icon(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize());
    const int availableWidth = m_position == 0 ? area.width()
        : m_position == 1 ? area.right() - icon.right() - gap + 1 : icon.left() - gap - area.left();
    const QSize size = m_tooltip->labelSize(item.app.name, availableWidth, cartouche);
    QPoint position = m_position == 0
        ? QPoint(icon.center().x() - size.width() / 2, icon.top() - size.height() - gap)
        : QPoint(m_position == 1 ? icon.right() + gap : icon.left() - size.width() - gap,
                 icon.center().y() - size.height() / 2);
    position.setX(qBound(area.left(), position.x(), qMax(area.left(), area.right() - size.width() + 1)));
    position.setY(qBound(area.top(), position.y(), qMax(area.top(), area.bottom() - size.height() + 1)));
    const qreal maximumOffset = qMax(0., size.width() / 2. - DockTooltip::cartoucheShoulder());
    const qreal anchorOffset = icon.center().x() - (position.x() + size.width() / 2.);
    m_tooltip->display(item.app.name, QRect(position, size), cartouche,
                       float(cartouche ? qBound(-maximumOffset, anchorOffset, maximumOffset) : 0.));
}

void DockWindow::scheduleFolderSpring(QPointF position,bool canBrowse) {
    const auto path=canBrowse?folderTargetAt(position):QString{};
    if (path==m_dropFolder) return;
    m_dropFolder=path; m_folderSpring.stop();
    if (!path.isEmpty() && !(m_stack->isOpen()&&m_stack->rootPath()==path)) m_folderSpring.start();
}

bool DockWindow::popupHoldsMagnification() const {
    return (m_menu && m_menu->isVisible()) || (m_stack && m_stack->isOpen());
}

QRect DockWindow::folderStackAnchor(int index) {
    if (index < 0 || index >= m_items.size()) return {};
    if (dockContains(m_pointer) && wantsMagnification(QGuiApplication::queryKeyboardModifiers())) {
        m_layoutPointer = m_items[index].restCenter;
        m_layoutAnchorValid = true;
        m_zoomLevel = m_zoomTarget = 1;
        m_zoomClock.invalidate();
        layoutItems();
        update();
    }
    const auto bounds = m_items[index].rect;
    return QRect(mapToGlobal(bounds.topLeft().toPoint()), bounds.size().toSize());
}
