#include "rendering/liquidglasswidget.h"
#include "app/appsettings.h"

#include "desktopcapture.h"
#include "nativewindows.h"
#include "renderdiagnostics.h"

#include <QApplication>
#include <QCache>
#include <QMoveEvent>
#include <QGuiApplication>
#include <QEvent>
#include <QElapsedTimer>
#include <QOperatingSystemVersion>
#include <QHideEvent>
#include <QFileInfo>
#include <QList>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QRegion>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QChronoTimer>
#include <QtMath>
#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>

#endif

namespace {
constexpr auto kWallpaperIdleInterval = std::chrono::seconds(10);

// 换壁纸不会产生窗口层级事件，只能用注册表与文件时间构造签名来发现变化。
struct DesktopWallpaper {
    QString path;
    QString style;
    QString background;
    bool tiled = false;
    QString signature;
};

DesktopWallpaper readDesktopWallpaper()
{
    DesktopWallpaper wallpaper;
#ifdef Q_OS_WIN
    QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                      QSettings::NativeFormat);
    wallpaper.path = desktop.value(QStringLiteral("WallPaper")).toString();
    wallpaper.style = desktop.value(QStringLiteral("WallpaperStyle"), QStringLiteral("10")).toString();
    wallpaper.tiled = desktop.value(QStringLiteral("TileWallpaper"), QStringLiteral("0")).toString()
                      == QStringLiteral("1");
    const QSettings colors(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Colors"),
                           QSettings::NativeFormat);
    wallpaper.background = colors.value(QStringLiteral("Background"), QStringLiteral("0 0 0")).toString();
#else
    wallpaper.style = QStringLiteral("10");
    wallpaper.background = QStringLiteral("0 0 0");
#endif
    const QFileInfo image(wallpaper.path);
    wallpaper.signature = wallpaper.path + QChar('|') + wallpaper.style + QChar('|')
        + QString::number(wallpaper.tiled) + QChar('|') + wallpaper.background
        + QChar('|') + QString::number(image.lastModified().toMSecsSinceEpoch())
        + QChar('|') + QString::number(image.size());
    return wallpaper;
}

DesktopWallpaper s_wallpaperSettings;
QElapsedTimer s_wallpaperWatchClock;
quint64 s_wallpaperEpoch = 0;
QCache<QString, QImage> s_wallpaperCanvases(96 * 1024);

const DesktopWallpaper& wallpaperSettings()
{
    if (!s_wallpaperWatchClock.isValid() || s_wallpaperWatchClock.hasExpired(1000)) {
        s_wallpaperWatchClock.restart();
        auto latest = readDesktopWallpaper();
        if (latest.signature != s_wallpaperSettings.signature) {
            if (!s_wallpaperSettings.signature.isEmpty())
                ++s_wallpaperEpoch;
            s_wallpaperCanvases.clear();
            s_wallpaperSettings = std::move(latest);
        }
    }
    return s_wallpaperSettings;
}

quint64 wallpaperEpoch()
{
    wallpaperSettings();
    return s_wallpaperEpoch;
}

QSize wallpaperCanvasSize(QScreen* screen, qreal renderScale)
{
    const qreal dpr = screen->devicePixelRatio();
    const QSize nativeSize(qMax(1, qRound(screen->size().width() * dpr)),
                           qMax(1, qRound(screen->size().height() * dpr)));
    // 超采样画质使用相应分辨率的壁纸源，避免仅放大低分辨率图像。
    const int kBackdropMaxDimension = qRound(2560 * qMax<qreal>(1.0, renderScale));
    const qreal canvasScale = qMin<qreal>(1.0,
        kBackdropMaxDimension / qreal(qMax(nativeSize.width(), nativeSize.height())));
    return QSize(qMax(1, qRound(nativeSize.width() * canvasScale)),
                 qMax(1, qRound(nativeSize.height() * canvasScale)));
}

QImage sharedWallpaperCanvas(QScreen* screen, const DesktopWallpaper& setting, const QSize& pixelSize)
{
    const QString key = QStringLiteral("%1:%2x%3")
        .arg(screen->name()).arg(pixelSize.width()).arg(pixelSize.height());
    if (auto* cached = s_wallpaperCanvases.object(key))
        return *cached;

    const QString& path = setting.path;
    const QString& style = setting.style;
    const QString& background = setting.background;
    const bool tiled = setting.tiled;
    QColor backgroundColor(Qt::black);
    const QStringList components = background.split(QChar(' '), Qt::SkipEmptyParts);
    if (components.size() >= 3)
        backgroundColor = QColor(components[0].toInt(), components[1].toInt(),
                                 components[2].toInt());

    QImage canvas(pixelSize, QImage::Format_RGBA8888);
    canvas.fill(backgroundColor);
    const QImage wallpaper = path.isEmpty() ? QImage() : QImage(path);
    if (!wallpaper.isNull()) {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRectF bounds(QPointF(0, 0), QSizeF(pixelSize));

        if (tiled) {
            painter.drawTiledPixmap(bounds.toRect(), QPixmap::fromImage(wallpaper));
        } else if (style == QStringLiteral("2") || style == QStringLiteral("22")) {
            // 拉伸与跨屏壁纸；单显示器下跨屏等同于拉伸。
            painter.drawImage(bounds, wallpaper);
        } else if (style == QStringLiteral("0")) {
            const QPointF topLeft((pixelSize.width() - wallpaper.width()) * .5,
                                  (pixelSize.height() - wallpaper.height()) * .5);
            painter.drawImage(topLeft, wallpaper);
        } else {
            const bool fill = style == QStringLiteral("10");
            const qreal sx = pixelSize.width() / qreal(wallpaper.width());
            const qreal sy = pixelSize.height() / qreal(wallpaper.height());
            const qreal scale = fill ? qMax(sx, sy) : qMin(sx, sy);
            const QSizeF scaled(wallpaper.width() * scale, wallpaper.height() * scale);
            const QRectF target((pixelSize.width() - scaled.width()) * .5,
                                (pixelSize.height() - scaled.height()) * .5,
                                scaled.width(), scaled.height());
            painter.drawImage(target, wallpaper);
        }
    }

    s_wallpaperCanvases.insert(key, new QImage(canvas), qMax<qsizetype>(1, canvas.sizeInBytes() / 1024));
    return canvas;
}

QImage cropWallpaper(const QRect& area, qreal scale,
                     const std::function<QImage(QScreen*)>& canvasForScreen)
{
    QImage result(QSize(qMax(1, qRound(area.width() * scale)), qMax(1, qRound(area.height() * scale))),
                   QImage::Format_RGB32);
    result.fill(Qt::black);
    QPainter painter(&result);
    // 超采样壁纸使用平滑缩放，避免最近邻放大产生重复像素块。
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (QScreen* screen : QGuiApplication::screens()) {
        const QRect part = area.intersected(screen->geometry());
        if (part.isEmpty())
            continue;
        const QImage canvas = canvasForScreen(screen);
        const qreal sx = canvas.width() / qreal(screen->geometry().width());
        const qreal sy = canvas.height() / qreal(screen->geometry().height());
        painter.drawImage(QRectF((part.x() - area.x()) * scale, (part.y() - area.y()) * scale,
                                 part.width() * scale, part.height() * scale), canvas,
                          QRectF((part.x() - screen->geometry().x()) * sx,
                                 (part.y() - screen->geometry().y()) * sy,
                                 part.width() * sx, part.height() * sy));
    }
    return result;
}

QList<LiquidGlassWidget*> s_liveGlassWidgets;
QPointer<QTimer> s_compositeRefreshTimer;
QPointer<QTimer> s_captureMonitor;
QRegion s_compositeDamage;
bool s_compositeTopologyChanged = false;
quint64 s_surfaceRevision = 0;

}

LiquidGlassWidget::LiquidGlassWidget(QWidget* parent)
    : QtGlassFlowScene(parent)
{
    s_liveGlassWidgets.append(this);
    connect(this, &QtGlassFlowScene::displayCadenceChanged, this, &LiquidGlassWidget::updateRefreshRate);
    connect(this, &QtGlassFlowScene::frameRendered, this, [this] {
        queueCompositeRefresh(frameGeometry());
    });
    setWindowTitle(QStringLiteral("macdowsOS Desktop"));
    // 原生窗口层级由 updateWindowLayer 动态管理；静态置底标志会干扰拖动时临时提升。
    Qt::WindowFlags flags = Qt::Tool | Qt::FramelessWindowHint
                            | Qt::WindowDoesNotAcceptFocus;
#ifndef Q_OS_WIN
    flags |= Qt::WindowStaysOnBottomHint;
#endif
    setWindowFlags(flags);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    connect(this, &QtGlassFlowScene::materialAccessibilityChanged, this, [this] {
        ++m_captureGeneration;
        m_compositeCaptureClock.invalidate();
        updateRefreshRate();
        if (isVisible()) captureDesktopBackdrop();
    });
    setMouseTracking(true);
    setFixedSize(390, 238);

    m_glassObjectIndex = addGlassObject(QPointF(m_glassMarginsX, m_glassMarginsY),
                                        QSizeF(width() - m_glassMarginsX * 2,
                                               height() - m_glassMarginsY * 2),
                                        LiquidGlassStyle::kShapePower);
    setGlassObjectCornerRadius(m_glassObjectIndex, float(m_glassRadius));
    updateWindowMask();

    // 界面定时器只提交数量受限的工作请求并裁剪缓存，背景不变时跳过纹理上传与模糊。
    m_backdropTimer = new QChronoTimer(this);
    m_backdropTimer->setTimerType(Qt::PreciseTimer);
    m_backdropTimer->setInterval(kWallpaperIdleInterval);
    connect(m_backdropTimer, &QChronoTimer::timeout, this, [this] {
        refreshDesktopBackdrop(true);
        updateBackdropPolling();
    });
    NativeWindows::observeTopology(this, [this]() {
        // 外部窗口层级变化时及时重新合成，不等待空闲刷新周期。
        if (isVisible()) {
            updateWindowLayer();
            if (m_desktopCaptureEnabled)
                captureDesktopBackdrop();
        }
    });
}

LiquidGlassWidget::~LiquidGlassWidget()
{
    DesktopCapture::setFrameListener(this, {});
    NativeWindows::unregisterGlassWindow(m_registeredGlassWindow);
    s_liveGlassWidgets.removeAll(this);
    syncCaptureMonitor();
    if (s_liveGlassWidgets.isEmpty())
        DesktopCapture::resetWorkerStreams();
    queueCompositeRefresh();
}

void LiquidGlassWidget::queueCompositeRefresh(const QRect& damage)
{
    ++s_surfaceRevision;
    if (damage.isEmpty())
        s_compositeTopologyChanged = true;
    else
        s_compositeDamage += damage;
    if (!s_compositeRefreshTimer) {
        s_compositeRefreshTimer = new QTimer(qApp);
        s_compositeRefreshTimer->setSingleShot(true);
        QObject::connect(s_compositeRefreshTimer, &QTimer::timeout, qApp, [] {
            const auto damage = std::exchange(s_compositeDamage, QRegion{});
            const bool topology = std::exchange(s_compositeTopologyChanged, false);
            for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
                if (!widget->isVisible() || !widget->m_desktopCaptureEnabled || widget->m_compositeCanvas.isNull())
                    continue;
                if (topology || damage.intersects(widget->backdropCaptureArea()))
                    widget->updateCompositeCrop();
            }
        });
    }
    if (!s_compositeRefreshTimer->isActive())
        s_compositeRefreshTimer->start(0);
}

QImage LiquidGlassWidget::captureDesktopComposite(QScreen* screen, const QRect& area,
                                                  LiquidGlassWidget* excluded, qreal renderScale)
{
    if (!screen || area.isEmpty())
        return {};
    // 内部捕获通过进程内注册表排除玻璃窗口；系统截图仍可正常捕获组件。
    const bool targetVisible = excluded && excluded->isVisible();
    const qreal scale = screen->devicePixelRatio() * renderScale;
    const QRect captureArea = targetVisible
        ? area.adjusted(-48, -48, 48, 48).intersected(screen->geometry()) : area;
    const WId target = excluded && excluded->isVisible() ? excluded->winId() : 0;
    auto frame = DesktopCapture::grab(captureArea, scale, target);
    // 同步捕获期间窗口层级可能变化，失败后重试一次，避免向调用者交付不完整画面。
    if (frame.image.isNull())
        frame = DesktopCapture::grab(captureArea, scale, target);
    DesktopCapture::Cache temporary;
    QImage image = (excluded ? excluded->m_backdropCache : temporary).merge(std::move(frame));
    compositeGlassWindows(image, captureArea, excluded);
    if (!targetVisible || captureArea == area)
        return image;
    const qreal sx = image.width() / qreal(captureArea.width());
    const qreal sy = image.height() / qreal(captureArea.height());
    const QRect crop(qRound((area.left() - captureArea.left()) * sx),
                     qRound((area.top() - captureArea.top()) * sy),
                     qMax(1, qRound(area.width() * sx)),
                     qMax(1, qRound(area.height() * sy)));
    return image.copy(crop.intersected(image.rect()));
}

void LiquidGlassWidget::requestDesktopComposite(const QRect& area,
                                                 std::function<void(QImage)> completed,
                                                 bool targetMayMove)
{
    QScreen* screen = QGuiApplication::screenAt(area.center());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen || !m_captureExcluded || area.isEmpty()) {
        completed({});
        return;
    }
    const qreal scale = screen->devicePixelRatio() * renderScale();
    // Only sample real screen pixels within the requested backdrop canvas.
    const QRect captureArea = area.intersected(screen->geometry());
    DesktopCapture::request(captureArea, scale, winId(), this,
        [this, area, captureArea, scale,
         completed = std::move(completed)](DesktopCapture::Frame frame) {
            QImage image = m_backdropCache.merge(std::move(frame), [this, captureArea, scale] {
                return wallpaperBackdrop(captureArea, scale);
            });
            compositeGlassWindows(image, captureArea, this);
            if (!image.isNull() && captureArea != area) {
                const qreal sx = image.width() / qreal(captureArea.width());
                const qreal sy = image.height() / qreal(captureArea.height());
                const QRect crop(
                    qRound((area.left() - captureArea.left()) * sx),
                    qRound((area.top() - captureArea.top()) * sy),
                    qMax(1, qRound(area.width() * sx)),
                    qMax(1, qRound(area.height() * sy)));
                image = image.copy(crop.intersected(image.rect()));
            }
            completed(std::move(image));
        }, 0, true, targetMayMove);
}

void LiquidGlassWidget::compositeDesktopGlass(QImage& image, const QRect& area, WId target)
{
    compositeGlassWindows(image, area, nullptr, target);
}

QImage LiquidGlassWidget::desktopWallpaper(const QRect& area, qreal scale)
{
    if (area.isEmpty())
        return {};
    const auto& setting = wallpaperSettings();
    return cropWallpaper(area, scale, [&setting, scale](QScreen* screen) {
        return sharedWallpaperCanvas(screen, setting,
                                     wallpaperCanvasSize(screen, scale / screen->devicePixelRatio()));
    });
}

void LiquidGlassWidget::compositeGlassWindows(QImage& image, const QRect& area,
                                              const LiquidGlassWidget* excluded, WId target)
{
#ifdef Q_OS_WIN
    if (image.isNull())
        return;
    QHash<WId, QWidget*> ownedWindows;
    // Registered project dialogs are excluded from WGC just like desktop glass.
    // Reinsert their completed Qt frame here, outside the validated external-pixel cache.
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        const WId id = widget->internalWinId();
        if (widget != excluded && widget->isVisible() && id != target &&
            NativeWindows::isGlassWindow(id) && area.intersects(widget->frameGeometry()))
            ownedWindows.insert(id, widget);
    }
    if (ownedWindows.isEmpty())
        return;
    const auto& stack = NativeWindows::cachedStack();
    if (excluded && excluded->isVisible())
        target = excluded->winId();
    int targetIndex = -1;
    if (target) {
        for (int i = 0; i < stack.size(); ++i)
            if (stack.at(i).id == target) { targetIndex = i; break; }
        // 窗口重建期间层级暂时未知，不能加入未经验证的下层窗口。
        if (targetIndex < 0)
            return;
    }
    QHash<WId, LiquidGlassWidget*> glassWindows;
    for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
        const WId id = widget->internalWinId();
        if (ownedWindows.contains(id))
            glassWindows.insert(id, widget);
    }
    QPainter painter;
    // 按从底到顶的次序合成同一份已完成帧，跳过隐藏窗口和桌面宿主。
    for (int i = stack.size() - 1; i > targetIndex; --i) {
        QWidget* widget = ownedWindows.value(stack.at(i).id);
        LiquidGlassWidget* glass = glassWindows.value(stack.at(i).id);
        if (!widget)
            continue;
        QRegion visible(widget->frameGeometry().intersected(area));
        if (!widget->mask().isEmpty())
            visible &= widget->mask().translated(widget->geometry().topLeft());
        const qreal dpr = widget->devicePixelRatioF();
        const QPoint origin = stack.at(i).bounds.topLeft();
        for (int j = targetIndex + 1; j < i && !visible.isEmpty(); ++j) {
            const NativeWindows::Window& above = stack.at(j);
            if (!above.opaque || ownedWindows.contains(above.id))
                continue;
            visible -= QRect(widget->x() + qRound((above.bounds.x() - origin.x()) / dpr),
                             widget->y() + qRound((above.bounds.y() - origin.y()) / dpr),
                             qRound(above.bounds.width() / dpr), qRound(above.bounds.height() / dpr));
        }
        if (visible.isEmpty())
            continue;
        const QRect sample = glass ? widget->frameGeometry() : visible.boundingRect();
        const QImage snapshot = glass ? glass->surfaceSnapshot()
            : widget->grab(sample.translated(-widget->frameGeometry().topLeft())).toImage();
        if (snapshot.isNull())
            continue;
        if (!painter.isActive()) {
            // Leave implicitly shared capture pixels untouched when no lower
            // glass layer can contribute to this crop.
            if (!painter.begin(&image))
                return;
            painter.scale(image.width() / qreal(area.width()), image.height() / qreal(area.height()));
            painter.translate(-area.topLeft());
        }
        painter.save();
        painter.setClipRegion(visible);
        // 捕获缓存剔除了整个玻璃矩形；先用下层窗口的原始背景补洞，再叠加其透明输出。
        painter.setOpacity(widget->windowOpacity());
        if (!target && glass && !glass->m_lastCompositedBackdrop.isNull())
            painter.drawImage(glass->m_lastBackdropRect.translated(widget->frameGeometry().topLeft()),
                              glass->m_lastCompositedBackdrop);
        painter.drawImage(sample, snapshot);
        painter.restore();
    }
#else
    Q_UNUSED(image);
    Q_UNUSED(area);
    Q_UNUSED(excluded);
    Q_UNUSED(target);
#endif
}

void LiquidGlassWidget::setMouseThroughEnabled(bool enabled)
{
    if (m_mouseThrough == enabled)
        return;
    if (enabled)
        finishWindowDrag();
    m_mouseThrough = enabled;
    {
        AppSettings settings;
        settings.setValue(QStringLiteral("interaction/mouseThrough"), enabled);
        settings.sync();
    }
    setAttribute(Qt::WA_TransparentForMouseEvents, enabled);
    setMouseTracking(!enabled);

    Qt::WindowFlags flags = windowFlags();
    flags.setFlag(Qt::WindowTransparentForInput, enabled);
    const bool wasVisible = isVisible();
    const QRect oldGeometry = geometry();
    setWindowFlags(flags);
    m_windowLayerInitialized = false;
    if (wasVisible) {
        setGeometry(oldGeometry);
        show();
    }
    updateRefreshRate();
}

void LiquidGlassWidget::setLowPowerRefreshEnabled(bool enabled)
{
    m_lowPowerRefresh = enabled;
    {
        AppSettings settings;
        settings.setValue(QStringLiteral("interaction/lowPowerRefresh"), enabled);
        settings.sync();
    }
    updateRefreshRate();
}

void LiquidGlassWidget::setLiveBackdropEnabled(bool enabled, bool persist)
{
    if (m_liveBackdropEnabled == enabled)
        return;
    m_liveBackdropEnabled = enabled;
    if (persist) {
        AppSettings settings;
        settings.setValue(QStringLiteral("appearance/liveBackdrop"), enabled);
    }
    ++m_captureGeneration;
    m_backdropCache.clear();
    m_compositeCanvas = {};
    m_lastCompositedBackdrop = {};
    m_compositeCaptureClock.invalidate();
    updateRefreshRate();
    if (isVisible() && !isMinimized() && m_desktopCaptureEnabled) {
        // 修改定时器间隔不会自动启动，偏好变更时需要显式恢复采样。
        if (m_backdropTimer && !m_systemCaptureActive)
            m_backdropTimer->start();
        captureDesktopBackdrop();
    }
}

void LiquidGlassWidget::setRenderScale(float scale)
{
    const float before = renderScale();
    QtGlassFlowScene::setRenderScale(scale);
    if (qFuzzyCompare(before, renderScale()))
        return;

    ++m_captureGeneration;
    m_backdropCache.clear();
    m_compositeCanvas = {};
    m_lastCompositedBackdrop = {};
    m_compositeCaptureClock.invalidate();
    m_wallpaperCanvas = {};
    m_wallpaperPixelSize = {};
    m_wallpaperRefreshClock.invalidate();
    m_staticBackdropArea = {};
    if (isVisible() && m_desktopCaptureEnabled)
        QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
}

void LiquidGlassWidget::setDesktopCaptureEnabled(bool enabled)
{
    if (m_desktopCaptureEnabled == enabled)
        return;
    m_desktopCaptureEnabled = enabled;
    ++m_captureGeneration;
    m_compositeCaptureClock.invalidate();
    updateCaptureExclusion();
    updateRefreshRate();
    if (m_backdropTimer) {
        if (enabled && isVisible() && !isMinimized())
            m_backdropTimer->start();
        else
            m_backdropTimer->stop();
    }
    if (enabled && isVisible())
        captureDesktopBackdrop();
}

void LiquidGlassWidget::updateRefreshRate()
{
    // 低频刷新只应用于鼠标穿透卡片，保留可交互组件的响应速度。
    const bool lowPower = m_lowPowerRefresh && m_mouseThrough;
    setRefreshInterval(lowPower ? 250 : 0);
    // 捕获变化会主动请求绘制，实时背景无需在交换帧回调中无限循环重绘。
    const bool occluded = fullyOccluded();
    bool observeFrames = false;
#ifdef Q_OS_WIN
    observeFrames = isVisible() && !isMinimized() && m_desktopCaptureEnabled && m_liveBackdropEnabled
                    && !wallpaperOnlyWhenIdle()
                    && !m_dragging && !m_systemCaptureActive && !occluded
                    && m_frameNotificationsEnabled;
#endif
    if (m_frameListenerActive != observeFrames) {
        m_frameListenerActive = observeFrames;
        m_frameAvailable = false;
        if (observeFrames) {
            m_captureCadence.changed();
            DesktopCapture::setFrameListener(this, [this] {
                if (!m_frameListenerActive || !isVisible() || isMinimized()) return;
                m_frameAvailable = true;
                captureDesktopBackdrop();
            });
        } else {
            DesktopCapture::setFrameListener(this, {});
        }
    }
    setContinuousRenderingEnabled(false);
    updateBackdropPolling();
}

void LiquidGlassWidget::updateBackdropPolling()
{
    if (!m_backdropTimer)
        return;
    const auto interval = wallpaperOnlyWhenIdle() && !m_dragging
        ? std::chrono::nanoseconds(kWallpaperIdleInterval)
        : m_captureCadence.interval(displayFrameInterval(screen()), m_frameListenerActive);
    if (m_backdropTimer->interval() != interval)
        m_backdropTimer->setInterval(interval);
}

bool LiquidGlassWidget::hasOverlappingDesktopWidget() const
{
    if (!m_desktopLayerEnabled || !isVisible())
        return false;
    const QRect bounds = frameGeometry();
    for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
        if (!widget || widget == this || !widget->m_desktopLayerEnabled
            || !widget->isVisible())
            continue;
        if (bounds.intersects(widget->frameGeometry()))
            return true;
    }
    return false;
}

void LiquidGlassWidget::refreshBackdropTopology()
{
    for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
        if (!widget || !widget->m_desktopLayerEnabled || !widget->isVisible())
            continue;
        widget->updateRefreshRate();
        if (widget->hasOverlappingDesktopWidget())
            widget->captureDesktopBackdrop();
    }
}

void LiquidGlassWidget::setGlassMargins(int horizontal, int vertical)
{
    m_glassMarginsX = qMax(0, horizontal);
    m_glassMarginsY = vertical < 0 ? m_glassMarginsX : qMax(0, vertical);
    updateGlassObjectGeometry();
    updateWindowMask();
}

void LiquidGlassWidget::setGlassRadius(qreal radius)
{
    m_glassRadius = qMax<qreal>(0.0, radius);
    if (m_glassObjectIndex >= 0)
        setGlassObjectCornerRadius(m_glassObjectIndex, float(m_glassRadius));
    updateWindowMask();
    update();
}

void LiquidGlassWidget::updateGlassObjectGeometry()
{
    if (m_glassObjectIndex < 0)
        return;
    const QSizeF glassSize(qMax(1, width() - m_glassMarginsX * 2),
                           qMax(1, height() - m_glassMarginsY * 2));
    setGlassObjectGeometry(m_glassObjectIndex,
                           QPointF(m_glassMarginsX, m_glassMarginsY), glassSize);
}

void LiquidGlassWidget::updateWindowMask()
{
#ifdef Q_OS_WIN
    // 原生窗口区域是二值裁剪，会破坏小数 DPI 的平滑圆角；使用帧缓冲 alpha 保留抗锯齿。
    clearMask();
#else
    QPainterPath shape;
    // 窗口区域与完整玻璃表面保持一致，额外内缩会出现第二层边框。
    shape.addRoundedRect(QRectF(rect()), m_glassRadius, m_glassRadius);
    setMask(QRegion(shape.toFillPolygon().toPolygon()));
#endif
}

void LiquidGlassWidget::moveToDesktopCorner(int margin)
{
    const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const QRect area = screen->availableGeometry();
    move(area.right() - width() - margin + 1, area.bottom() - height() - margin + 1);
}

bool LiquidGlassWidget::rebuildWallpaperCanvas(QScreen* screen)
{
    const auto& setting = wallpaperSettings();
    const QSize pixelSize = wallpaperCanvasSize(screen, renderScale());
    if (!m_wallpaperCanvas.isNull() && setting.signature == m_wallpaperSignature
        && screen->name() == m_wallpaperScreenName && pixelSize == m_wallpaperPixelSize)
        return false;

    m_wallpaperCanvas = sharedWallpaperCanvas(screen, setting, pixelSize);
    m_wallpaperSignature = setting.signature;
    m_wallpaperScreenName = screen->name();
    m_wallpaperPixelSize = pixelSize;
    return true;
}

void LiquidGlassWidget::updateCaptureExclusion(bool resetBackdrop)
{
    ++m_captureGeneration;
    if (resetBackdrop) {
        m_backdropCache.clear();
        m_compositeCanvas = {};
        m_compositeCaptureClock.invalidate();
    }
#ifdef Q_OS_WIN
    if (!isVisible())
        return;
    if (QOperatingSystemVersion::current()
        < QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 19041))
        return;
    const WId id = winId();
    // 关闭 Windows 非客户区矩形描边，圆角边缘由 GL 着色器和覆盖层统一绘制。
    using SetDwmAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static const auto setDwmAttribute = reinterpret_cast<SetDwmAttribute>(
        GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
    if (setDwmAttribute) {
        const int disabled = 1; // 禁用非客户区渲染。
        const DWORD noBorder = 0xfffffffe; // 不绘制 DWM 边框颜色。
        setDwmAttribute(reinterpret_cast<HWND>(id), 2, &disabled, sizeof(disabled));
        setDwmAttribute(reinterpret_cast<HWND>(id), 34, &noBorder, sizeof(noBorder));
    }
    if (m_registeredGlassWindow && m_registeredGlassWindow != id)
        NativeWindows::unregisterGlassWindow(m_registeredGlassWindow);
    m_registeredGlassWindow = id;
    NativeWindows::registerGlassWindow(id);
    // 进程内注册标记只控制自身背景合成，不改变系统截图或录屏策略。
    m_captureExcluded = true;
#endif
}

void LiquidGlassWidget::syncCaptureMonitor()
{
#ifdef Q_OS_WIN
    const bool anyVisible = std::any_of(s_liveGlassWidgets.cbegin(), s_liveGlassWidgets.cend(),
        [](const LiquidGlassWidget* widget) { return widget->isVisible() && !widget->isMinimized(); });
    if (!anyVisible) {
        if (s_captureMonitor)
            s_captureMonitor->stop();
        return;
    }
    if (!s_captureMonitor) {
        s_captureMonitor = new QTimer(qApp);
        s_captureMonitor->setInterval(200);
        QObject::connect(s_captureMonitor, &QTimer::timeout, qApp, [] {
            const quint64 epoch = wallpaperEpoch();
            const bool active = NativeWindows::isSystemCaptureActive();
            for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets))
                widget->updateSystemCaptureMode(active, epoch);
        });
    }
    if (!s_captureMonitor->isActive())
        s_captureMonitor->start();
#endif
}

void LiquidGlassWidget::updateSystemCaptureMode(bool active, quint64 epoch)
{
    if (!isVisible() || isMinimized())
        return;
    // Wallpaper changes also invalidate the fallback pixels used by live surfaces.
    if (epoch != m_wallpaperEpoch) {
        m_wallpaperEpoch = epoch;
        invalidateWallpaperBackdrop();
        QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    }
    // 定时检查作为原生层级事件的后备，仅修复层级错误的卡片。
    updateWindowLayer();
    setSystemCaptureMode(active);
}

void LiquidGlassWidget::invalidateWallpaperBackdrop()
{
    RenderDiagnostics::write(QString("backdrop.wallpaper/0x%1").arg(quintptr(this), 0, 16),
                             QStringLiteral("changed=1"));
    clearBackdropCache();
    // 被遮挡而暂停的卡片需要先恢复绘制，否则要等到下一次可见性变化才刷新。
    setRenderingSuspended(false);
    updateRefreshRate();
    update();
}

void LiquidGlassWidget::clearBackdropCache()
{
    m_wallpaperCanvas = {};
    m_wallpaperSignature.clear();
    m_wallpaperScreenName.clear();
    m_wallpaperPixelSize = {};
    m_wallpaperRefreshClock.invalidate();
    m_backdropCache.clear();
    m_compositeCanvas = {};
    m_compositeArea = {};
    m_compositeCaptureClock.invalidate();
    m_lastCompositedBackdrop = {};
    m_staticBackdropArea = {};
    m_captureCadence.changed();
    m_lastCropCanvasKey = 0;
    m_lastCropArea = {};
    m_lastCropSceneRevision = 0;
    m_lastCropHadLayers = false;
    m_lastCropHadOwnWindows = false;
    ++m_captureGeneration;
}

void LiquidGlassWidget::refreshDisplayBackdrop(bool enableCapture)
{
    if (!m_desktopCaptureEnabled && !enableCapture)
        return;
    clearBackdropCache();
    const QRect area = backdropCaptureArea();
    const QImage wallpaper = wallpaperBackdrop(area, devicePixelRatioF());
    if (wallpaper.isNull())
        setBackgroundImage({});
    else
        setCompositedBackdrop(wallpaper, area);
    if (m_desktopCaptureEnabled) {
        updateRefreshRate();
        QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    } else {
        setDesktopCaptureEnabled(true);
    }
}

void LiquidGlassWidget::setSystemCaptureMode(bool active)
{
    if (m_systemCaptureActive == active)
        return;
    m_systemCaptureActive = active;
    ++m_captureGeneration;
    m_compositeCaptureClock.invalidate();

    // 系统截图覆盖层活动时暂停采样，避免把过渡画面写入背景缓存。
    updateCaptureExclusion(false);
    updateRefreshRate();
    if (m_systemCaptureActive) {
        if (m_backdropTimer)
            m_backdropTimer->stop();
        return;
    }
    if (m_backdropTimer && m_desktopCaptureEnabled && isVisible() && !isMinimized()) {
        updateRefreshRate();
        m_backdropTimer->start();
        QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    }
}

int LiquidGlassWidget::activeDisplayInterval() const
{
    return qMax(1, int(std::chrono::duration_cast<std::chrono::milliseconds>(displayFrameInterval(screen())).count()));
}

QRect LiquidGlassWidget::backdropCaptureArea() const
{
    const QRect frame = frameGeometry();
    const QRect content = backdropContentRect();
    const QRect bounds = content == rect() ? frame : content.translated(mapToGlobal(QPoint()));
    const int margin = backdropSamplingMargin();
    QScreen* display = screen();
    const QRect padded = bounds.adjusted(-margin, -margin, margin, margin);
    return display ? padded.intersected(display->geometry()) : padded;
}

void LiquidGlassWidget::setCompositedBackdrop(const QImage& image, const QRect& area)
{
    if (image.isNull())
        return;
    const QRect sourceRect = area.translated(-frameGeometry().topLeft());
    if (m_lastCompositedBackdrop == image && sourceRect == m_lastBackdropRect)
        return;
    m_staticBackdropArea = {};
    if (m_frameListenerActive) {
        m_captureCadence.changed();
        updateBackdropPolling();
    }
    m_lastBackdropRect = sourceRect;
    m_lastCompositedBackdrop = image;
    if (sourceRect == QRect(QPoint(), size()))
        setBackgroundImage(image);
    else
        setBackgroundImage(image, sourceRect);
}

void LiquidGlassWidget::captureOpeningBackdrop()
{
    if (!m_desktopCaptureEnabled || isVisible())
        return;
    auto* display = QGuiApplication::screenAt(frameGeometry().center());
    if (!display)
        return;
    const QRect area = backdropCaptureArea().intersected(display->geometry());
    const qreal scale = display->devicePixelRatio() * requiredBackdropScale();
    QImage backdrop = DesktopCapture::grabVisibleBackdrop(area, scale);
    if (backdrop.isNull())
        backdrop = wallpaperBackdrop(area, scale);
    if (backdrop.isNull()) {
        m_lastCompositedBackdrop = {};
        setBackgroundImage({});
        return;
    }
    setCompositedBackdrop(backdrop, area);
}

bool LiquidGlassWidget::captureCompositedBackdrop(QScreen* screen, bool displayTick)
{
    if (!screen || !m_captureExcluded)
        return false;
    updateCompositeCrop();
    const bool live = m_liveBackdropEnabled;
    if (m_capturesInFlight >= (live && !m_dragging ? 2 : 1))
        return true;
    // The poll recovers missed frame notifications. Coalesce capture requests
    // from the poll, WGC and pointer movement within the same display period.
    const auto period = displayFrameInterval(screen).count();
    const auto minimumNs = displayTick ? period / 3 : period * 9 / 10;
    if (m_compositeCaptureClock.isValid()
        && m_compositeCaptureClock.nsecsElapsed() < minimumNs)
        return true;
    // 捕获区域预留少量移动余量，并限制为两个在途请求，兼顾拖动响应与像素传输量。
    const int padding = live && !m_dragging ? 0 : (m_dragging ? 96 : 56);
    const QRect sampleArea = backdropCaptureArea();
    if (sampleArea.isEmpty())
        return true;
    const QRect area = sampleArea.adjusted(-padding, -padding, padding, padding)
        .intersected(screen->geometry());
    if (area.isEmpty())
        return true;
    const quint64 generation = m_captureGeneration;
    m_frameAvailable = false;
    ++m_capturesInFlight;
    ++m_captureRequestsSubmitted;
    m_compositeCaptureClock.restart();
    // 只缓存外部桌面；玻璃层按当前位置与已完成帧单独合成。
    const float captureRenderScale = requiredBackdropScale();
    const qreal scale = screen->devicePixelRatio() * captureRenderScale;
    DesktopCapture::request(area, scale, winId(), this,
        [this, area, scale, captureRenderScale, generation](DesktopCapture::Frame frame) {
        --m_capturesInFlight;
        if (generation != m_captureGeneration || !isVisible() || isMinimized() || !m_desktopCaptureEnabled
            || m_systemCaptureActive || fullyOccluded())
            return;
        if (captureRenderScale != requiredBackdropScale()) {
            m_compositeCaptureClock.invalidate();
            QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
            return;
        }
        const std::function<QImage()> uncovered = m_liveBackdropEnabled
            ? std::function<QImage()>([this, area, scale] { return wallpaperBackdrop(area, scale); })
            : std::function<QImage()>{};
        QImage image = m_backdropCache.merge(std::move(frame), uncovered);
        if (!image.isNull()) {
            if (m_compositeArea != area || m_compositeCanvas != image) {
                m_compositeCanvas = std::move(image);
                m_compositeArea = area;
            }
            updateCompositeCrop(true);
        }
        // A new system frame may have arrived while both request slots were busy.
        // Resume it once; otherwise only the fallback timer probes for topology changes.
        if (m_frameListenerActive && m_frameAvailable)
            QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    }, m_dragging ? 1 : 0, true, m_dragging || backdropSamplingMargin() > 0);
    return true;
}

bool LiquidGlassWidget::fullyOccluded() const
{
#ifdef Q_OS_WIN
    if (!m_desktopLayerEnabled || m_dragging || !isVisible())
        return false;
    const WId current = winId();
    const auto& stack = NativeWindows::cachedStack();
    int index = -1;
    for (int i = 0; i < stack.size(); ++i)
        if (stack.at(i).id == current) { index = i; break; }
    if (index < 0)
        return false;
    QRegion visible(stack.at(index).bounds);
    for (int i = 0; i < index; ++i) {
        const NativeWindows::Window& above = stack.at(i);
        if (above.opaque) {
            visible -= above.bounds.adjusted(12, 12, -12, -12);
            if (visible.isEmpty())
                return true;
        }
    }
#endif
    return false;
}

void LiquidGlassWidget::updateCompositeCrop(bool captureCompleted)
{
    if (!isVisible() || isMinimized() || m_systemCaptureActive)
        return;
    if (fullyOccluded())
        return;
    if (wallpaperOnlyWhenIdle() && !m_dragging)
        return;
    const QRect sampleArea = backdropCaptureArea();
    if (m_compositeCanvas.isNull() || !m_compositeArea.contains(sampleArea))
        return;
    const bool sourceUnchanged = m_lastCropCanvasKey == m_compositeCanvas.cacheKey()
                              && m_lastCropArea == sampleArea
                              && m_lastBackdropRect == sampleArea.translated(-frameGeometry().topLeft());
    bool overlapping = false;
    for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
        if (widget != this && widget->isVisible() && sampleArea.intersects(widget->frameGeometry())) {
            overlapping = true;
            break;
        }
    }
    const bool layerUnchanged = overlapping == m_lastCropHadLayers
        && (!overlapping || m_lastCropSceneRevision == s_surfaceRevision);
    if (sourceUnchanged && layerUnchanged && !captureCompleted)
        return;

    // Registered QWidget layers, such as Settings, have their own paint
    // lifecycle and are absent from the capture and glass frame signals.
    const auto windows = QApplication::topLevelWidgets();
    const bool ownWindows = std::any_of(windows.cbegin(), windows.cend(), [&](QWidget* window) {
        return window->isVisible() && !dynamic_cast<LiquidGlassWidget*>(window)
            && sampleArea.intersects(window->frameGeometry())
            && NativeWindows::isGlassWindow(window->internalWinId());
    });
    if (sourceUnchanged && layerUnchanged && !ownWindows && !m_lastCropHadOwnWindows)
        return;
    // 无变化的裁剪不读取捕获像素；真正合成前仍须验证层级与重叠关系。
    if (!m_backdropCache.current(m_liveBackdropEnabled))
        return;
    m_lastCropHadLayers = overlapping;
    m_lastCropHadOwnWindows = ownWindows;
    m_lastCropSceneRevision = s_surfaceRevision;
    m_lastCropCanvasKey = m_compositeCanvas.cacheKey();
    m_lastCropArea = sampleArea;
    const qreal sx = m_compositeCanvas.width() / qreal(m_compositeArea.width());
    const qreal sy = m_compositeCanvas.height() / qreal(m_compositeArea.height());
    const QPoint offset = sampleArea.topLeft() - m_compositeArea.topLeft();
    const QRect crop(qRound(offset.x() * sx), qRound(offset.y() * sy),
                     qMax(1, qRound(sampleArea.width() * sx)),
                     qMax(1, qRound(sampleArea.height() * sy)));
    // 实时静止卡片没有裁剪余量，直接共享完整帧；有边距或下层玻璃时仍按原路径处理。
    QImage sample = crop == m_compositeCanvas.rect()
        ? m_compositeCanvas : m_compositeCanvas.copy(crop);
    compositeGlassWindows(sample, sampleArea, this);
    // 使用 QImage 的优化行比较，避免逐像素哈希的完整扫描开销。
    setCompositedBackdrop(sample, sampleArea);
}

void LiquidGlassWidget::captureDesktopBackdrop()
{
    refreshDesktopBackdrop(false);
}

void LiquidGlassWidget::refreshDesktopBackdrop(bool displayTick)
{
    if (!m_desktopCaptureEnabled || !isVisible() || isMinimized() || m_systemCaptureActive)
        return;
    // 换壁纸不会产生窗口层级事件，先确认下方壁纸是否还是同一张。
    const quint64 epoch = wallpaperEpoch();
    if (epoch != m_wallpaperEpoch) {
        m_wallpaperEpoch = epoch;
        invalidateWallpaperBackdrop();
    }
    QScreen* screen = this->screen();
    if (!screen)
        return;
    if (wallpaperOnlyWhenIdle() && !m_dragging) {
        // 从遮挡暂停切回壁纸模式时恢复绘制循环，并同步原生窗口层级。
        updateWindowLayer();
        setRenderingSuspended(false);
        refreshStaticWallpaper();
        return;
    }
    // 完全遮挡的卡片跳过捕获与 GPU 绘制，但继续检测可见性变化。
    updateWindowLayer();
    const bool occluded = fullyOccluded();
    setRenderingSuspended(occluded);
    if (occluded) {
        if (m_frameListenerActive) updateRefreshRate();
        return;
    }
    if (!m_frameListenerActive && m_frameNotificationsEnabled && m_liveBackdropEnabled)
        updateRefreshRate();

    captureCompositedBackdrop(screen, displayTick);
}

void LiquidGlassWidget::refreshStaticWallpaper()
{
    auto* display = screen();
    if (!display)
        return;
    const QRect sampleArea = backdropCaptureArea();
    const qreal scale = display->devicePixelRatio() * requiredBackdropScale();
    if (m_staticBackdropArea == sampleArea && m_staticBackdropScale == scale
        && !m_lastCompositedBackdrop.isNull())
        return;
    const QImage sample = wallpaperBackdrop(sampleArea, scale);
    if (sample.isNull())
        return;
    setCompositedBackdrop(sample, sampleArea);
    m_staticBackdropArea = sampleArea;
    m_staticBackdropScale = scale;
}

void LiquidGlassWidget::queueStaticBackdropRefresh()
{
    if (!isVisible() || !m_desktopCaptureEnabled || m_dragging || !wallpaperOnlyWhenIdle()
        || std::exchange(m_staticBackdropRefreshQueued, true))
        return;
    QTimer::singleShot(0, this, [this] {
        m_staticBackdropRefreshQueued = false;
        captureDesktopBackdrop();
    });
}

QImage LiquidGlassWidget::wallpaperBackdrop(const QRect& area, qreal scale)
{
    return cropWallpaper(area, scale, [this](QScreen* screen) {
        if (screen->name() != m_wallpaperScreenName || m_wallpaperCanvas.isNull()
            || !m_wallpaperRefreshClock.isValid() || m_wallpaperRefreshClock.elapsed() >= 1000) {
            rebuildWallpaperCanvas(screen);
            m_wallpaperRefreshClock.restart();
        }
        return m_wallpaperCanvas;
    });
}

void LiquidGlassWidget::resizeEvent(QResizeEvent* event)
{
    QtGlassFlowScene::resizeEvent(event);
    updateGlassObjectGeometry();
    updateWindowMask();
    queueStaticBackdropRefresh();
}

void LiquidGlassWidget::showEvent(QShowEvent* event)
{
    if (isMinimized()) {
        setRenderingSuspended(true);
        QtGlassFlowScene::showEvent(event);
        return;
    }
    if (m_desktopCaptureEnabled && wallpaperOnlyWhenIdle()) {
        const quint64 epoch = wallpaperEpoch();
        if (epoch != m_wallpaperEpoch) {
            m_wallpaperEpoch = epoch;
            clearBackdropCache();
        }
        refreshStaticWallpaper();
    }
    setRenderingSuspended(false);
    QtGlassFlowScene::showEvent(event);
    updateCaptureExclusion();
    // 显示窗口可能重置层级，强制同步一次原生层级。
    m_windowLayerInitialized = false;
    if (m_panelWindow)
        preparePanelOpening();
    updateWindowLayer();
    syncCaptureMonitor();
    if (m_backdropTimer && m_desktopCaptureEnabled) {
        updateRefreshRate();
        m_backdropTimer->start();
    }
    QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    QTimer::singleShot(0, this, &LiquidGlassWidget::refreshBackdropTopology);
}

void LiquidGlassWidget::hideEvent(QHideEvent* event)
{
    ++m_captureGeneration;
    m_frameListenerActive = false;
    m_frameAvailable = false;
    DesktopCapture::setFrameListener(this, {});
    finishWindowDrag();
    // 隐藏时同时停止背景采样与场景定时器，避免后台无效唤醒。
    if (m_backdropTimer)
        m_backdropTimer->stop();
    syncCaptureMonitor();
    if (m_systemCaptureActive)
        setSystemCaptureMode(false);
    QtGlassFlowScene::hideEvent(event);
    QTimer::singleShot(0, this, &LiquidGlassWidget::refreshBackdropTopology);
}

void LiquidGlassWidget::updateWindowLayer()
{
#ifdef Q_OS_WIN
    if (!m_desktopLayerEnabled || !isVisible() || isMinimized())
        return;
    const bool actualTopmost = NativeWindows::isTopmost(winId());
    if (m_dragging) {
        if (!m_windowLayerInitialized || !actualTopmost) {
            WId panel = 0;
            for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets))
                if (widget->m_panelWindow && widget->isVisible())
                    panel = widget->winId();
            NativeWindows::placeDragging(winId(), panel);
        }
    } else {
        QSet<WId> desktopWidgets;
        for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets))
            if (widget->m_desktopLayerEnabled && widget->isVisible())
                desktopWidgets.insert(widget->winId());
        if (!m_windowLayerInitialized || actualTopmost
            || !NativeWindows::isAtDesktopLayer(winId(), desktopWidgets))
            NativeWindows::placeDesktop(winId());
    }
    m_windowLayerInitialized = true;
#endif
}

void LiquidGlassWidget::preparePanelOpening()
{
    for (LiquidGlassWidget* widget : std::as_const(s_liveGlassWidgets)) {
        if (!widget->m_desktopLayerEnabled)
            continue;
        widget->finishWindowDrag();
        widget->m_windowLayerInitialized = false;
        widget->updateWindowLayer();
    }
}

void LiquidGlassWidget::finishWindowDrag()
{
    m_dragPending = false;
    if (std::exchange(m_dragMouseGrab, false) && mouseGrabber() == this)
        releaseMouse();
    if (!m_dragging)
        return;
    m_dragging = false;
    ++m_captureGeneration;
    m_compositeCaptureClock.invalidate();
    setInteractionActive(false);
    // 先吸附并隐藏放置预览，再降低层级与捕获最终背景，避免把预览写入材质。
    windowDragFinished();
    updateWindowLayer();
    // 立即丢弃拖动或临时置顶期间的旧捕获结果，包括尚未完成的请求。
    m_backdropCache.clear();
    m_compositeCanvas = {};
    updateRefreshRate();
    captureDesktopBackdrop();
    QTimer::singleShot(0, this, &LiquidGlassWidget::refreshBackdropTopology);
}

bool LiquidGlassWidget::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" && message && m_desktopLayerEnabled
        && !m_dragging && isVisible()) {
        const auto* native = static_cast<MSG*>(message);
        if (native->message == WM_MOUSEACTIVATE) {
            *result = MA_NOACTIVATE;
            return true;
        }
        if (native->message == WM_WINDOWPOSCHANGING) {
            auto* position = reinterpret_cast<WINDOWPOS*>(native->lParam);
            if (position && !(position->flags & SWP_NOZORDER)) {
                // 拖动与面板之外的卡片只修正插入锚点，避免点击或 Qt 提升窗口时盖住应用。
                position->hwndInsertAfter = reinterpret_cast<HWND>(
                    NativeWindows::desktopInsertAfter(reinterpret_cast<WId>(native->hwnd)));
            }
        }
    }
#endif
    return QtGlassFlowScene::nativeEvent(eventType, message, result);
}

bool LiquidGlassWidget::event(QEvent* event)
{
#ifdef Q_OS_WIN
    if (event->type() == QEvent::Move || event->type() == QEvent::Resize
        || event->type() == QEvent::Show || event->type() == QEvent::Hide
        || event->type() == QEvent::ZOrderChange || event->type() == QEvent::WinIdChange) {
        NativeWindows::invalidate();
        queueCompositeRefresh();
    }
#endif
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized()) {
            ++m_captureGeneration;
            m_frameListenerActive = false;
            m_frameAvailable = false;
            DesktopCapture::setFrameListener(this, {});
            if (m_backdropTimer) m_backdropTimer->stop();
            syncCaptureMonitor();
            setRenderingSuspended(true);
        } else if (isVisible()) {
            setRenderingSuspended(false);
            updateRefreshRate();
            if (m_backdropTimer && m_desktopCaptureEnabled) m_backdropTimer->start();
            syncCaptureMonitor();
            QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
        }
    }
    if (event->type() == QEvent::UngrabMouse
        || (event->type() == QEvent::WindowDeactivate && !m_desktopLayerEnabled))
        finishWindowDrag();
    if (event->type() == QEvent::ZOrderChange && m_desktopLayerEnabled && !m_dragging) {
        m_windowLayerInitialized = false;
        QTimer::singleShot(0, this, &LiquidGlassWidget::updateWindowLayer);
    }
    if (event->type() == QEvent::WinIdChange && isVisible()) {
        m_windowLayerInitialized = false;
        QTimer::singleShot(0, this, [this]() {
            // showEvent 可能已注册新句柄，不能再次清空刚启动的捕获并使首个回调过期。
            if (isVisible() && m_registeredGlassWindow != winId()) {
                updateCaptureExclusion();
                captureDesktopBackdrop();
            }
        });
    }
    if (event->type() == QEvent::DevicePixelRatioChange) {
        ++m_captureGeneration;
        m_backdropCache.clear();
        m_compositeCanvas = {};
        m_lastCompositedBackdrop = {};
        m_compositeCaptureClock.invalidate();
        m_staticBackdropArea = {};
        updateWindowMask();
        QTimer::singleShot(0, this, &LiquidGlassWidget::captureDesktopBackdrop);
    }
    return QtGlassFlowScene::event(event);
}

void LiquidGlassWidget::moveEvent(QMoveEvent* event)
{
    QtGlassFlowScene::moveEvent(event);
    // The display timer samples the latest position while dragging.
    if (m_desktopCaptureEnabled && isVisible() && !m_dragging) {
        m_compositeCaptureClock.invalidate();
        queueStaticBackdropRefresh();
    }
}

void LiquidGlassWidget::mousePressEvent(QMouseEvent* event)
{
    if (m_mouseThrough) {
        event->ignore();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        m_dragPending = true;
        m_pressPosition = event->globalPosition().toPoint();
        m_dragOffset = m_pressPosition - frameGeometry().topLeft();
        if (m_desktopLayerEnabled && isVisible() && mouseGrabber() != this) {
            grabMouse();
            m_dragMouseGrab = mouseGrabber() == this;
        }
        event->accept();
        return;
    }
    QtGlassFlowScene::mousePressEvent(event);
}

void LiquidGlassWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (m_mouseThrough) {
        event->ignore();
        return;
    }
    if (m_dragPending) {
        if (event->buttons() & Qt::LeftButton)
            updateWindowDragPosition(event->globalPosition().toPoint());
        else
            finishWindowDrag();
        event->accept();
        return;
    }
    QtGlassFlowScene::mouseMoveEvent(event);
}

void LiquidGlassWidget::updateWindowDragPosition(const QPoint& globalPosition)
{
    if (!m_dragging) {
        if ((globalPosition - m_pressPosition).manhattanLength() < QApplication::startDragDistance())
            return;
        m_dragging = true;
        ++m_captureGeneration;
        m_compositeCaptureClock.invalidate();
        setInteractionActive(true);
        updateWindowLayer();
        windowDragStarted();
        updateRefreshRate();
    }
    move(globalPosition - m_dragOffset);
}

void LiquidGlassWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_dragPending) {
        updateWindowDragPosition(event->globalPosition().toPoint());
        finishWindowDrag();
        event->accept();
        return;
    }
    QtGlassFlowScene::mouseReleaseEvent(event);
}
