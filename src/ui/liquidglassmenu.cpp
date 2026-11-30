#include "liquidglassmenu.h"
#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include "rendering/renderdiagnostics.h"
#include "rendering/responsivelayout.h"
#include "ui/settingsmotion.h"
#include "shell/shellappearance.h"
#include "shell/shellmotion.h"
#include "shell/shellpreferences.h"

#include <QAction>
#include <QWidgetAction>
#include <QContextMenuEvent>
#include <QClipboard>
#include <QLabel>
#include <QTextDocument>
#include <QLineEdit>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <memory>
#include <QApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmapCache>
#include <QScreen>
#include <QVector>
#include "app/appsettings.h"
#include <QShowEvent>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <QtMath>
#include <cstring>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
qreal menuMetric(const char* name) { return ShellAppearance::number(name); }
int menuPixels(const char* name) { return qRound(menuMetric(name)); }
// Menu padding reserves room for spring overshoot; layout and paint use it together.
constexpr auto kIconProperty = "liquidGlassMenuIcon";
constexpr auto kRasterProperty = "liquidGlassMenuRaster";
// 与设置页下拉菜单同一套弹簧：progress 峰值 1.0659，缩放峰值 0.60 + 0.40 × 1.0659 ≈ 1.026。
// 静止时缩放保持 1.0（面板填满窗口），只有回弹瞬间短暂超出，由窗口边界裁掉。

void drawMenuSymbol(QPainter &painter, const QRectF &box, const QString &name, const QColor &color)
{
    const QString key = QStringLiteral("menu-symbol-%1-%2").arg(name, color.name(QColor::HexArgb));
    QPixmap symbol;
    if (!QPixmapCache::find(key, &symbol)) {
        if (!symbol.load(QStringLiteral(":/finder-glyphs/%1.png").arg(name)))
            return;
        QPainter tint(&symbol);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(symbol.rect(), color);
        tint.end();
        QPixmapCache::insert(key, symbol);
    }
    painter.drawPixmap(box, symbol, symbol.rect());
}

void drawIcon(QPainter& painter, const QRectF& box, LiquidGlassMenu::Icon icon)
{
    painter.save();
    painter.translate(box.topLeft());
    painter.scale(box.width() / 18.0, box.height() / 18.0);
    QPen pen = painter.pen();
    pen.setWidthF(menuMetric("menu.glyphStroke"));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    switch (icon) {
    case LiquidGlassMenu::Icon::Add:
        painter.drawRoundedRect(QRectF(2, 2, 14, 14), 4, 4);
        painter.drawLine(QPointF(5.5, 9), QPointF(12.5, 9));
        painter.drawLine(QPointF(9, 5.5), QPointF(9, 12.5));
        break;
    case LiquidGlassMenu::Icon::Search:
        painter.drawEllipse(QRectF(2.5, 2.5, 9, 9));
        painter.drawLine(QPointF(10.5, 10.5), QPointF(15.5, 15.5));
        break;
    case LiquidGlassMenu::Icon::Remove:
        painter.drawLine(QPointF(2.5, 4.5), QPointF(15.5, 4.5));
        painter.drawRoundedRect(QRectF(6, 1.5, 6, 3), 1, 1);
        painter.drawRoundedRect(QRectF(4, 4.5, 10, 12), 2, 2);
        painter.drawLine(QPointF(7, 8), QPointF(7, 13));
        painter.drawLine(QPointF(11, 8), QPointF(11, 13));
        break;
    case LiquidGlassMenu::Icon::Edit:
        painter.drawPolygon(QPolygonF{QPointF(3, 11), QPointF(11, 3), QPointF(15, 7), QPointF(7, 15), QPointF(2, 16)});
        painter.drawLine(QPointF(9, 5), QPointF(13, 9));
        break;
    }
    painter.restore();
}
}

class MenuClosingGhost final : public QWidget
{
public:
    MenuClosingGhost(const QImage& frame, const QRect& frameGeometry,
                     qreal anchorX, qreal anchorY, qreal fadeDuration, bool easeOutFade = false)
        : QWidget(nullptr), m_frame(frame), m_anchorX(anchorX), m_anchorY(anchorY),
          m_fadeDuration(fadeDuration), m_easeOutFade(easeOutFade)
    {
        setObjectName(QStringLiteral("glassMenuClosingFrame"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                       | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(frameGeometry);
        // 与设置页下拉菜单的收盘用同一条弹簧（stiffness 1200 / damping 70，临界阻尼），
        // 而不是固定时长的缓动曲线，两处的收起手感才一致。
        m_ticker = new QTimer(this);
        m_ticker->setTimerType(Qt::PreciseTimer);
        m_ticker->setInterval(menuPixels("motion.popupTickMs"));
        connect(m_ticker, &QTimer::timeout, this, [this]() { tick(); });
    }
    ~MenuClosingGhost() override
    {
#ifdef Q_OS_WIN
        if (m_layerDc) {
            SelectObject(m_layerDc, m_oldBitmap);
            DeleteObject(m_bitmap);
            DeleteDC(m_layerDc);
        }
#endif
        NativeWindows::unregisterGlassWindow(internalWinId());
    }
    void setFrame(const QImage& frame, const QRect& frameGeometry)
    {
        m_frame = frame;
        setGeometry(frameGeometry);
#ifdef Q_OS_WIN
        if (m_fadeDuration > 0.)
            prepareLayer();
#endif
    }
    void alignTo(const QPoint& logicalOrigin, WId popupWindow)
    {
        move(logicalOrigin);
#ifdef Q_OS_WIN
        // The prepared ghost is shown directly by Win32. Its hidden QWidget
        // geometry does not always propagate to the layered native window.
        m_nativeOrigin = {};
        m_hasNativeOrigin = ClientToScreen(reinterpret_cast<HWND>(popupWindow), &m_nativeOrigin);
#else
        Q_UNUSED(popupWindow);
#endif
    }
    void prime()
    {
#ifdef Q_OS_WIN
        if (m_fadeDuration > 0. && prepareLayer() && presentLayer(0.)) {
            SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            NativeWindows::registerGlassWindow(winId());
        }
#endif
    }
    void startFade()
    {
        NativeWindows::registerGlassWindow(winId());
#ifdef Q_OS_WIN
        // Publish the existing layered surface before Qt withdraws the popup.
        if (m_fadeDuration > 0. && (m_layerDc || prepareLayer()) && presentLayer(1.)) {
            SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            m_nativeFade = true;
            m_clock.start();
            m_ticker->start();
            return;
        }
#endif
        show();
        NativeWindows::placeDragging(winId());
        if (m_fadeDuration <= 0.) {
            m_clock.start();
            m_ticker->start();
        }
    }
protected:
    void tick()
    {
        if (m_fadeDuration > 0.) {
            const qreal remaining = qMax(0., 1 - m_clock.elapsed() / m_fadeDuration);
            m_level = m_easeOutFade ? remaining * remaining : remaining;
#ifdef Q_OS_WIN
            if (m_nativeFade) {
                if (m_level > 0. && presentLayer(m_level))
                    return;
                ShowWindow(reinterpret_cast<HWND>(winId()), SW_HIDE);
                m_level = 0.;
            }
#endif
            if (m_level > 0.) {
                update();
                return;
            }
        } else {
            advanceSpring();
        }
        if (m_level > menuMetric("motion.popupCloseEpsilon")) {
            update();
            return;
        }
        m_ticker->stop();
        close();
        deleteLater();
        RenderDiagnostics::write(QStringLiteral("menu.ghost"),
            QStringLiteral("done frames=%1 elapsed=%2ms")
                .arg(m_frames).arg(m_clock.elapsed()));
    }
    void advanceSpring()
    {
        qreal remaining = qBound<qreal>(menuMetric("motion.popupMinimumDeltaMs"), qreal(m_clock.elapsed() - m_lastTick), menuMetric("motion.popupMaximumDeltaMs")) / 1000.0;
        m_lastTick = m_clock.elapsed();
        const qreal stiffness = SettingsAppearance::Motion::popupStiffnessOut();
        const qreal damping = SettingsAppearance::Motion::popupDampingOut();
        while (remaining > 0) {
            const qreal dt = qMin<qreal>(SettingsAppearance::Motion::popupIntegrationStep(stiffness, damping), remaining);
            m_velocity += (-stiffness * m_level - damping * m_velocity) * dt;
            m_level += m_velocity * dt;
            remaining -= dt;
        }
    }
    void paintEvent(QPaintEvent*) override
    {
        if (m_frame.isNull())
            return;
        QPainter painter(this);
        painter.setOpacity(m_level);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        // 与展开同一套映射：收起时缩回起始比例。
        const qreal scale = m_fadeDuration > 0. ? 1. : SettingsAppearance::Motion::popupScaleFrom()
                          + (1.0 - SettingsAppearance::Motion::popupScaleFrom()) * m_level;
        painter.translate((width() - width() * scale) * m_anchorX,
                          (height() - height() * scale) * m_anchorY);
        painter.scale(scale, scale);
        // 快照是设备像素（菜单 417x195 @ DPR1.5，逻辑尺寸 278x130），
        // 按 1:1 画会超出窗口被裁掉一圈，必须铺满整个逻辑矩形。
        painter.drawImage(QRectF(0, 0, width(), height()), m_frame);
        ++m_frames;
        if (m_fadeDuration > 0. && !m_clock.isValid()) {
            m_clock.start();
            m_ticker->start();
        }
    }
private:
#ifdef Q_OS_WIN
    bool prepareLayer()
    {
        const auto hwnd = reinterpret_cast<HWND>(winId());
        if (m_frame.isNull())
            return false;
        const QSize size = m_frame.size();
        if (m_layerDc && size != m_layerSize) {
            SelectObject(m_layerDc, m_oldBitmap);
            DeleteObject(m_bitmap);
            DeleteDC(m_layerDc);
            m_layerDc = nullptr;
        }
        if (!m_layerDc) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = size.width();
            info.bmiHeader.biHeight = -size.height();
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            m_layerDc = CreateCompatibleDC(nullptr);
            if (!m_layerDc)
                return false;
            m_bitmap = CreateDIBSection(m_layerDc, &info, DIB_RGB_COLORS, &m_layerPixels, nullptr, 0);
            if (!m_bitmap) {
                DeleteDC(m_layerDc);
                m_layerDc = nullptr;
                return false;
            }
            m_oldBitmap = SelectObject(m_layerDc, m_bitmap);
            m_layerSize = size;
        }
        const auto image = m_frame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        std::memcpy(m_layerPixels, image.constBits(), image.sizeInBytes());
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
        return true;
    }

    bool presentLayer(qreal opacity)
    {
        const auto hwnd = reinterpret_cast<HWND>(winId());
        SIZE extent{m_layerSize.width(), m_layerSize.height()};
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, BYTE(qRound(opacity * 255)), AC_SRC_ALPHA};
        return UpdateLayeredWindow(hwnd, nullptr, m_hasNativeOrigin ? &m_nativeOrigin : nullptr,
                                   &extent, m_layerDc, &source, 0, &blend, ULW_ALPHA);
    }

    HDC m_layerDc = nullptr;
    HBITMAP m_bitmap = nullptr;
    HGDIOBJ m_oldBitmap = nullptr;
    void* m_layerPixels = nullptr;
    QSize m_layerSize;
    POINT m_nativeOrigin{};
    bool m_hasNativeOrigin = false;
    bool m_nativeFade = false;
#endif
    QImage m_frame;
    qreal m_anchorX = 0.0;
    qreal m_anchorY = 0.0;
    qreal m_level = 1.0;
    qreal m_fadeDuration = 0.;
    bool m_easeOutFade = false;
    qreal m_velocity = 0.0;
    QTimer* m_ticker = nullptr;
    QElapsedTimer m_clock;
    qint64 m_lastTick = 0;
    int m_frames = 0;
};

class LiquidGlassMenuSurface final : public QtGlassFlowScene
{
public:
    explicit LiquidGlassMenuSurface(LiquidGlassMenu* menu)
        : QtGlassFlowScene(menu), m_menu(menu)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setAnimationEnabled(false);
        setLiquidGlassSurface(LiquidGlassStyle::Surface::ContextMenu);
        setAppKitMenuCompositionEnabled(true, menu->m_presentation == LiquidGlassMenu::Presentation::MenuBar);
        synchronizeMaterial();
        m_object = addGlassObject({}, QSizeF(menu->size()));
        setGlassObjectCornerRadius(m_object, float(menuMetric("menu.radius")));
        m_selectionObject = addGlassObject({}, {});
        setGlassObjectContinuousCorners(m_selectionObject, true);
        setGlassObjectVisible(m_selectionObject, false);
    }
    void synchronizeMaterial()
    {
        reloadMaterialFromSettings(ShellPreferences::instance()->dark(), true);
    }
    float backdropCaptureScale() const { return backdropRenderScale(); }
    void fit(const QRect& bounds)
    {
        setGeometry(bounds);
        m_bounds = bounds.size();
        updateOpenGeometry();
    }
    void setRadius(qreal radius)
    {
        m_radius = radius;
        updateOpenGeometry();
    }
    void setOpenAnchor(const QPointF& anchor)
    {
        m_openAnchor = anchor;
        updateOpenGeometry();
    }
    // 弹出动画进度：玻璃与内容按同一比例从锚点角长到最终大小。
    void setOpenProgress(qreal progress)
    {
        if (qFuzzyCompare(m_progress, progress))
            return;
        m_progress = progress;
        updateOpenGeometry();
        update();
    }
    // 整体淡入直接作用在玻璃透明度上，不用窗口透明度：后者每帧触发 DWM 重新合成，
    // 与子窗口的 GL 合成叠加时会掉帧，透明度也会跳变。
    void setSurfaceOpacity(qreal opacity)
    {
        const qreal next = qBound<qreal>(0.0, opacity, 1.0);
        if (qFuzzyCompare(m_surfaceOpacity, next))
            return;
        m_surfaceOpacity = next;
        setGlassPresentationOpacity(float(next));
    }
    bool drawsSelection(const QAction* action) const
    {
        return materialStyle() == LiquidGlassStyle::Style::LiquidGlass
            && m_menu->m_style.pillHighlight && action && action == m_menu->activeAction()
            && action->isVisible() && action->isEnabled() && !action->isSeparator()
            && !QRectF(m_menu->actionGeometry(const_cast<QAction*>(action))).adjusted(
                menuMetric("menu.highlightInset"), menuMetric("menu.highlightInset"),
                -menuMetric("menu.highlightInset"), -menuMetric("menu.highlightInset")).isEmpty();
    }
protected:
    void paintGL() override
    {
        const QAction* action = m_menu->activeAction();
        const bool selected = drawsSelection(action);
        setGlassObjectVisible(m_selectionObject, selected);
        if (selected) {
            const qreal scale = openScale();
            const qreal inset = menuMetric("menu.highlightInset");
            const QRectF row = QRectF(m_menu->actionGeometry(const_cast<QAction*>(action)))
                .adjusted(inset, inset, -inset, -inset);
            const qreal padding = menuPixels("menu.panelInset");
            setGlassObjectGeometry(m_selectionObject,
                panelRect().topLeft() + openOffset() + (row.topLeft() - QPointF(padding, padding)) * scale,
                row.size() * scale);
            // Native menu selection: radius 4 and continuous corners (26B131, 0x18ab706d4).
            setGlassObjectCornerRadius(m_selectionObject, float(menuMetric("menu.highlightRadius") * scale));
            const bool dark = darkModeEnabled();
            // NSVisualEffectViewColorMatrixImpl (26B131): emphasized materials
            // 35/36 set the accent as CALayer.backgroundColor and clear its filter.
            const QColor accent = ShellAppearance::color("menu.selectionAccent", dark);
            setGlassObjectFill(m_selectionObject, accent, accent, Qt::transparent, 0.0f,
                QRectF(panelRect().topLeft() + openOffset(), panelRect().size() * scale), float(m_radius * scale));
        }
        QtGlassFlowScene::paintGL();
    }
    void paintOverlay(QPainter& painter) override
    {
        painter.save();
        painter.setOpacity(m_surfaceOpacity);
        painter.translate(panelRect().topLeft() + openOffset());
        painter.scale(openScale(), openScale());
        // 内容严格裁在面板的圆角里：窗口四周的 10px 是留给回弹的透明留白，
        // 行底、高亮和分割线都不能画到面板之外。
        QPainterPath panelPath;
        panelPath.addRoundedRect(QRectF(QPointF(0, 0), panelRect().size()), m_radius, m_radius);
        painter.setClipPath(panelPath);
        m_menu->paintContents(painter);
        painter.restore();
    }
private:
    // 面板就是窗口去掉四周配置内边距的部分；行底顶到面板边缘（由菜单圆角裁形）。
    QRectF panelRect() const
    {
        return QRectF(QPointF(menuPixels("menu.panelInset"), menuPixels("menu.panelInset")),
                      QSizeF(qMax(1, m_bounds.width() - menuPixels("menu.panelInset") * 2),
                             qMax(1, m_bounds.height() - menuPixels("menu.panelInset") * 2)));
    }
    qreal openScale() const
    {
        if (m_menu->m_presentation != LiquidGlassMenu::Presentation::Default)
            return 1.;
        // 与设置里的下拉菜单同一套弹簧：从 60% 长起，带初速，越过 1.0 后回弹一次。
        // 窗口比面板每侧大 menuPixels("menu.panelInset")，回弹的空间由留白吸收；这里再按面板宽度
        // 夹一次上限，保证再宽的菜单也不会长出留白。
        const qreal from = SettingsAppearance::Motion::popupScaleFrom();
        const QRectF panel = panelRect();
        const qreal limit = 1.0 + menuPixels("menu.panelInset") / qMax<qreal>(1.0, panel.width());
        return qMin(limit, from + (1.0 - from) * m_progress);
    }
    QPointF openOffset() const
    {
        const QRectF panel = panelRect();
        const qreal scale = openScale();
        return QPointF((panel.width() - panel.width() * scale) * m_openAnchor.x(),
                       (panel.height() - panel.height() * scale) * m_openAnchor.y());
    }
    void updateOpenGeometry()
    {
        const QRectF panel = panelRect();
        const qreal scale = openScale();
        PointerSide side = PointerSide::None;
        if (m_menu->m_anchored) {
            switch (m_menu->m_facingEdge) {
            case Qt::BottomEdge: side = PointerSide::Bottom; break;
            case Qt::LeftEdge: side = PointerSide::Left; break;
            case Qt::RightEdge: side = PointerSide::Right; break;
            case Qt::TopEdge: side = PointerSide::Top; break;
            }
        }
        const bool horizontal = side == PointerSide::Bottom || side == PointerSide::Top;
        const qreal edgeLength = horizontal ? panel.width() : panel.height();
        const qreal pointerWidth = qMin(menuMetric("dock.menuPointerWidth"), qMax(0., edgeLength - 2 * m_radius));
        const qreal limit = qMax(0., (edgeLength - pointerWidth) / 2 - m_radius);
        setGlassObjectPointer(m_object, side, qBound(-limit, m_menu->m_pointerOffset, limit),
                              pointerWidth, qMin(menuMetric("dock.menuPointerDepth"), menuMetric("menu.panelInset")),
                              menuMetric("dock.stack.pointerOverlap"));
        setGlassObjectCornerRadius(m_object, float(m_radius * scale));
        setGlassObjectGeometry(m_object, panel.topLeft() + openOffset(),
                               QSizeF(panel.width() * scale, panel.height() * scale));
    }
    LiquidGlassMenu* m_menu;
    int m_object = -1;
    int m_selectionObject = -1;
    QSize m_bounds;
    QPointF m_openAnchor{0.0, 0.0};
    qreal m_progress = 1.0;
    qreal m_surfaceOpacity = 1.0;
    qreal m_radius = menuMetric("menu.radius");
};

LiquidGlassMenu::LiquidGlassMenu(const QFont& textFont, QWidget* parent, Presentation presentation)
    : QMenu(parent), m_presentation(presentation)
{
    if (auto* parentMenu = dynamic_cast<LiquidGlassMenu*>(parent))
        m_presentation = parentMenu->m_presentation;
    setHostWidget(parent);
    setObjectName(QStringLiteral("liquidGlassContextMenu"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    QFont menuFont = textFont;
    if (m_presentation == Presentation::Dock)
        menuFont.setPixelSize(menuPixels("dock.menuFont"));
    setFont(menuFont);
    // QMenu 只负责布局和命中区域，所有像素由透明玻璃子窗口绘制。
    applyMenuStyle();
    AppSettings settings;
    m_renderScale = qBound(.5f, settings.value(QStringLiteral("performance/renderScale"), 0.60).toFloat(), 1.5f);
    // QMenu::sizeHint can create the native raster window. Attach the GL child
    // first, so Qt selects texture composition before creating that handle.
    // No GL context/FBO is allocated until the menu is actually shown.
    createSurface();
    m_captureTimer.setInterval(menuPixels("menu.captureActiveMs"));
    connect(&m_captureTimer, &QTimer::timeout, this, &LiquidGlassMenu::refreshBackdrop);
    connect(this, &QMenu::hovered, this, [this]() {
        if (usesPreparedClosingFrame() && m_progress >= 1.)
            m_closingFrameDirty = true;
        if (m_surface)
            m_surface->update();
    });
}

void LiquidGlassMenu::setHostWidget(QWidget* host)
{
    if (m_hostWindow)
        setHostWindow(nullptr);
    if (m_hostWidget == host)
        return;
    QObject::disconnect(m_hostDestroyed);
    if (m_hostWidget)
        m_hostWidget->removeEventFilter(this);
    m_hostWidget = host;
    if (host) {
        host->installEventFilter(this);
        m_hostDestroyed = connect(host, &QObject::destroyed, this, &QWidget::close);
    }
}
void LiquidGlassMenu::setHostWindow(QWindow* host)
{
    if (m_hostWidget)
        setHostWidget(nullptr);
    if (m_hostWindow == host)
        return;
    QObject::disconnect(m_hostDestroyed);
    if (m_hostWindow)
        m_hostWindow->removeEventFilter(this);
    m_hostWindow = host;
    if (host) {
        host->installEventFilter(this);
        m_hostDestroyed = connect(host, &QObject::destroyed, this, &QWidget::close);
    }
    // Menu bar popups are natively owned by the bar or their parent menu.
    if (m_presentation == Presentation::MenuBar)
        return;
    if (host)
        winId();
    if (windowHandle())
        windowHandle()->setTransientParent(host);
}

bool LiquidGlassMenu::eventFilter(QObject* target, QEvent* event)
{
    if (target == m_hostWindow && (event->type() == QEvent::Hide || event->type() == QEvent::Close))
        close();
    if (target == m_hostWindow && event->type() == QEvent::WindowStateChange
        && m_hostWindow->windowState() == Qt::WindowMinimized)
        close();
    if (target == m_hostWidget && event->type() == QEvent::Hide && isVisible())
        close();
    return QMenu::eventFilter(target, event);
}

void LiquidGlassMenu::createSurface()
{
    if (m_surface)
        return;
    m_surface = new LiquidGlassMenuSurface(this);
    m_surface->setRenderScale(m_renderScale);
    m_surface->setRadius(m_style.radius);
    if (usesPreparedClosingFrame()) {
        connect(m_surface, &QOpenGLWidget::frameSwapped, this, [this] {
            if (!m_closingFrameDirty || !isVisible() || !m_registeredWindow || closingFrameDuration() <= 0)
                return;
            const QImage frame = m_surface->surfaceSnapshot(true);
            if (frame.isNull())
                return;
            m_closingFrameDirty = false;
            const QRect globalRect(m_surface->mapToGlobal(QPoint()), m_surface->size());
            if (auto* ghost = static_cast<MenuClosingGhost*>(m_preparedClosingGhost.data())) {
                ghost->setFrame(frame, globalRect);
            } else {
                auto* prepared = new MenuClosingGhost(frame, globalRect, 0, 0,
                                                      closingFrameDuration(),
                                                      m_presentation == Presentation::Dock);
                prepared->winId();
                prepared->alignTo(globalRect.topLeft(), m_registeredWindow);
                prepared->prime();
                m_preparedClosingGhost = prepared;
            }
        });
    }
}

void LiquidGlassMenu::applyMenuStyle()
{
    AppSettings settings;
    const LiquidGlassStyle::Style material = LiquidGlassStyle::styleFromIndex(
        settings.value(QStringLiteral("material/style"),
                       LiquidGlassStyle::styleIndex(LiquidGlassStyle::kDefaultStyle)).toInt());
    MenuStyle style;
    const bool blur = material == LiquidGlassStyle::Style::Ios18Blur;
    style.radius = menuMetric("menu.radius");
    style.rowPadding = menuPixels(blur ? "menu.blurRowPadding" : "menu.liquidRowPadding");
    style.minWidth = menuPixels(blur ? "menu.blurMinimumWidth" : "menu.liquidMinimumWidth");
    style.textInset = menuPixels("menu.textInset");
    style.textRightInset = menuPixels("menu.textRightInset");
    style.menuPadding = menuPixels("menu.panelInset");
    style.separatorHeight = menuPixels(blur ? "menu.blurSeparatorHeight" : "menu.liquidSeparatorHeight");
    style.rowDividers = blur;
    style.pillHighlight = !blur;
    style.separatorLine = !blur;
    if (m_presentation == Presentation::Dock) {
        const auto menuActions = actions();
        const bool hasLeadingGlyph = std::any_of(menuActions.cbegin(), menuActions.cend(),
            [](const QAction* action) {
                return action->isCheckable() || !action->icon().isNull() || action->property(kIconProperty).isValid();
            });
        style.radius = menuMetric("dock.menuRadius");
        style.rowPadding = qMax(0, (menuPixels("dock.menuRowHeight") - fontMetrics().height()) / 2);
        style.textInset = menuPixels(hasLeadingGlyph ? "menu.textInset" : "dock.menuTextInset");
        style.minWidth = 0;
        style.separatorHeight = menuPixels("dock.menuSeparatorHeight");
        style.rowDividers = false;
        style.pillHighlight = true;
        style.separatorLine = true;
    }
    const bool menuBar = m_presentation == Presentation::MenuBar;
    if (menuBar) {
        style.textInset = 16;
        style.textRightInset = 19;
        style.minWidth = 209;
        style.rowPadding = 0;
        style.separatorHeight = 11;
    }
    m_style = style;
    const int verticalPadding = style.menuPadding
        + (m_presentation == Presentation::Dock ? menuPixels("dock.menuVerticalInset") : menuBar ? 5 : 0);
    QString stylesheet = QStringLiteral(
        "QMenu { background: transparent; border: none; padding: %8px %3px; }"
        "QMenu::item { padding: %1px %6px %1px %5px; min-width: %2px; }"
        "QMenu::separator { height: %4px; margin: 0px %7px; }")
        .arg(style.rowPadding).arg(style.minWidth).arg(style.menuPadding)
        .arg(style.separatorHeight).arg(style.textInset)
        .arg(style.textRightInset)
        .arg(menuMetric("menu.separatorLayoutInset")).arg(verticalPadding);
    if (menuBar)
        stylesheet += QStringLiteral("QMenu::item { min-height: 24px; }");
    if (styleSheet() != stylesheet)
        setStyleSheet(stylesheet);
}

LiquidGlassMenu::~LiquidGlassMenu()
{
    // 部分宿主在 exec() 返回后直接析构菜单，析构路径也需要回收动画，
    // 所以回收动画必须在这里也触发一次。
    spawnClosingGhost();
    releaseBackdrop();
    delete m_surface;
    m_surface = nullptr;
}

QAction* LiquidGlassMenu::addGlassAction(const QString& text, Icon icon)
{
    QAction* action = addAction(text);
    action->setProperty(kIconProperty, int(icon));
    return action;
}

QAction* LiquidGlassMenu::addRasterAction(const QString& accessibleName, const QImage& image,
                                               const QSizeF& logicalSize)
{
    auto* action = new QWidgetAction(this);
    // This widget supplies QMenu's row geometry and accessibility only. The GL
    // overlay draws the raster so it shares clipping, scale and fade with text rows.
    auto* space = new QWidget;
    space->setAccessibleName(accessibleName);
    space->setAttribute(Qt::WA_TransparentForMouseEvents);
    space->setAttribute(Qt::WA_NoSystemBackground);
    space->setFocusPolicy(Qt::NoFocus);
    const int inset = menuPixels("menu.rasterInset");
    space->setFixedSize(qMax(1, qCeil(logicalSize.width())) + 2 * inset,
                        qMax(1, qCeil(logicalSize.height())) + 2 * inset);
    action->setText(accessibleName);
    action->setProperty(kRasterProperty, image);
    action->setDefaultWidget(space);
    addAction(action);
    return action;
}

void LiquidGlassMenu::showEvent(QShowEvent* event)
{
    if (!m_popupPrepared)
        move(preparePopup(pos() + QPoint(menuPixels("menu.panelInset"), menuPixels("menu.panelInset"))));
    m_popupPrepared = false;
    QMenu::showEvent(event);
    createSurface();
    m_surface->setRadius(m_style.radius);
    m_surface->fit(rect());
    m_surface->synchronizeMaterial();
    m_surface->setOpenAnchor(m_openAnchor);
    m_ghostSpawned = false;
    applyOpenProgress(m_presentation == Presentation::MenuBar ? 1. : 0.);
    m_surface->show();
    m_registeredWindow = winId();
    NativeWindows::registerGlassWindow(m_registeredWindow);
    raise();
    RenderDiagnostics::write(QStringLiteral("menu.show"),
        QStringLiteral("geometry=%1,%2 %3x%4 screenGeometry=%5,%6 %7x%8 dpr=%9 host=%10,%11 %12x%13")
            .arg(geometry().x()).arg(geometry().y()).arg(width()).arg(height())
            .arg(screen() ? screen()->geometry().x() : -1)
            .arg(screen() ? screen()->geometry().y() : -1)
            .arg(screen() ? screen()->geometry().width() : -1)
            .arg(screen() ? screen()->geometry().height() : -1)
            .arg(devicePixelRatioF())
            .arg(m_hostWidget ? m_hostWidget->frameGeometry().x() : -1)
            .arg(m_hostWidget ? m_hostWidget->frameGeometry().y() : -1)
            .arg(m_hostWidget ? m_hostWidget->frameGeometry().width() : -1)
            .arg(m_hostWidget ? m_hostWidget->frameGeometry().height() : -1));
    // 弹出后立刻补一次真实捕获：菜单这时还在淡入，替换背景不会被看见。
    QTimer::singleShot(0, this, &LiquidGlassMenu::refreshBackdrop);
    startOpenAnimation();
    m_frameNotificationsActive = true;
#ifdef QT_TESTLIB_LIB
    m_frameNotificationsActive = !property("forcePopupPollingForTest").toBool();
#endif
    if (m_frameNotificationsActive) {
        DesktopCapture::setFrameListener(this, [this] {
            if (!isVisible() || !m_registeredWindow) return;
            m_frameAvailable = true;
            refreshBackdrop();
        });
        m_captureTimer.setInterval(menuPixels("menu.captureIdleMs"));
    }
    m_captureTimer.start(); // Independent of the desktop-card live setting.
}

void LiquidGlassMenu::startOpenAnimation()
{
    if (!m_surface)
        return;
    if (m_presentation == Presentation::MenuBar
        || SettingsAppearance::motionSpeed(m_hostWidget ? m_hostWidget->window() : this) <= 0) {
        applyOpenProgress(1.0);
        return;
    }
    if (!m_openTicker) {
        m_openTicker = new QTimer(this);
        m_openTicker->setTimerType(Qt::PreciseTimer);
        m_openTicker->setInterval(menuPixels("motion.popupTickMs"));
        connect(m_openTicker, &QTimer::timeout, this, &LiquidGlassMenu::tickSpring);
    }
    // 与设置页下拉菜单同一套参数：带初速的弹簧，越过 1.0 后回弹一次再落定。
    m_progress = 0.0;
    m_velocity = SettingsAppearance::Motion::popupInitialVelocity();
    applyOpenProgress(0.0);
    m_openClock.start();
    m_openTicker->start();
}

void LiquidGlassMenu::tickSpring()
{
    if (m_presentation == Presentation::Dock) {
        const qreal progress = qMin(1., m_openClock.elapsed() / menuMetric("dock.menuFadeInMs"));
        applyOpenProgress(progress);
        if (progress >= 1.)
            m_openTicker->stop();
        return;
    }
    // Advance by elapsed wall time so a busy first frame cannot stretch the fade.
    qreal remaining = qBound<qreal>(menuMetric("motion.popupMinimumDeltaMs"), qreal(m_openClock.restart()), menuMetric("motion.popupMaximumDeltaMs")) / 1000.0;
    const qreal before = m_progress;
    const qreal stiffness = SettingsAppearance::Motion::popupStiffnessIn();
    while (remaining > 0) {
        const bool returning = m_progress > 1.0 && m_velocity <= 0;
        const qreal damping = returning ? 2.0 * std::sqrt(stiffness)
                                       : SettingsAppearance::Motion::popupDampingIn();
        const qreal dt = qMin<qreal>(SettingsAppearance::Motion::popupIntegrationStep(stiffness, damping), remaining);
        m_velocity += (stiffness * (1.0 - m_progress) - damping * m_velocity) * dt;
        m_progress += m_velocity * dt;
        remaining -= dt;
    }
    applyOpenProgress(m_progress);
    if ((before > 1.0 && m_progress <= 1.0)
        || (qAbs(m_progress - 1.0) < menuMetric("motion.popupPositionEpsilon")
            && qAbs(m_velocity) < menuMetric("motion.popupVelocityEpsilon"))) {
        m_openTicker->stop();
        applyOpenProgress(1.0);
    }
}

void LiquidGlassMenu::applyOpenProgress(qreal progress)
{
    m_progress = progress;
    // 透明度与设置页下拉菜单共用同一条映射：材质先于形状落定。
    const qreal fade = qBound<qreal>(0.0, progress, 1.0);
    if (usesPreparedClosingFrame() && fade >= 1.)
        m_closingFrameDirty = true;
    if (m_surface) {
        m_surface->setSurfaceOpacity(fade);
        m_surface->setOpenProgress(progress);
    }
}

QAction* LiquidGlassMenu::exec(const QPoint& position)
{
    if (m_executing)
        return nullptr;
    QPointer<LiquidGlassMenu> guard(this);
    m_executing = true;
    QAction* selected = QMenu::exec(preparePopup(position));
    if (guard)
        m_executing = false;
    return guard ? selected : nullptr;
}

LiquidGlassMenu* LiquidGlassMenu::reusable(QWidget* owner, const QString& role)
{
    if (!owner)
        return nullptr;
    LiquidGlassMenu* result = nullptr;
    for (auto* child : owner->children()) {
        auto* menu = dynamic_cast<LiquidGlassMenu*>(child);
        if (menu && menu->property("glassMenuRole").toString() == role) {
            if (menu->m_executing || menu->isVisible())
                return nullptr;
            result = menu;
            break;
        }
    }
    if (!result) {
        result = new LiquidGlassMenu(owner->font(), owner);
        result->setProperty("glassMenuRole", role);
    }
    result->clear();
    result->setFont(owner->font());
    result->setHostWidget(owner);
    return result;
}

void LiquidGlassMenu::setVisible(bool visible)
{
    if (!visible && isVisible() && m_presentation != Presentation::Default)
        spawnClosingGhost();
    QMenu::setVisible(visible);
}

void LiquidGlassMenu::popup(const QPoint& position)
{
    QElapsedTimer popupClock;
    popupClock.start();
    const QPoint origin = preparePopup(position);
    const double preparationMs = popupClock.nsecsElapsed() / 1e6;
    if (isVisible()) {
        m_popupPrepared = false;
        setGeometry(QRect(origin, sizeHint()));
        m_surface->setRadius(m_style.radius);
        m_surface->setOpenAnchor(m_openAnchor);
        if (m_presentation == Presentation::MenuBar) {
            m_closingFrameDirty = true;
            m_surface->repaint();
        } else {
            m_surface->update();
        }
        QTimer::singleShot(0, this, &LiquidGlassMenu::refreshBackdrop);
        update();
    } else {
        QMenu::popup(origin);
    }
    RenderDiagnostics::write("menu.popup.timing", QString("prepare_ms=%1 show_ms=%2")
        .arg(preparationMs).arg(popupClock.nsecsElapsed() / 1e6 - preparationMs));
}

void LiquidGlassMenu::popupAdjacent(const QRect& anchor, Qt::Edge facingEdge, int gap,
                                    AnchorAlignment alignment)
{
    QMenu::popup(preparePopup(anchor.center(), anchor, facingEdge, gap, alignment));
}

QPoint LiquidGlassMenu::preparePopup(const QPoint& position, const QRect& anchor, Qt::Edge facingEdge,
                                     int gap, AnchorAlignment alignment)
{
    QElapsedTimer preparationClock;
    preparationClock.start();
    double polishedMs = 0, layoutMs = 0, surfaceMs = 0;
    m_popupPrepared = true;
    m_anchored = anchor.isValid();
    m_facingEdge = facingEdge;
    m_pointerOffset = 0;
    if (m_closingGhost) { delete m_closingGhost; m_closingGhost = nullptr; }
    AppSettings settings;
    m_renderScale = qBound(.5f, settings.value(QStringLiteral("performance/renderScale"), 0.60).toFloat(), 1.5f);
    if (m_surface)
        m_surface->setRenderScale(m_renderScale);
    ++m_generation;
    m_cache.clear();
    m_capturePending = false;
    m_unchangedCaptures = 0;
    m_captureTimer.setInterval(menuPixels("menu.captureActiveMs"));
    // 材质决定菜单外观，必须在算 sizeHint 之前应用。
    applyMenuStyle();
    QScreen* output = QGuiApplication::screenAt(position);
    if (!output)
        output = m_hostWidget ? m_hostWidget->screen() : QGuiApplication::primaryScreen();
    // 窗口比面板每侧大 menuPixels("menu.panelInset")（留给回弹），原点反向补偿，面板仍对齐鼠标。
    QPoint origin = position - QPoint(menuPixels("menu.panelInset"), menuPixels("menu.panelInset"));
    if (output) {
        ensurePolished();
        polishedMs = preparationClock.nsecsElapsed() / 1e6;
        const QSize extent = sizeHint();
        layoutMs = preparationClock.nsecsElapsed() / 1e6;
        // 组件几何与 QScreen::geometry 在本应用里是同一套坐标（屏幕 2560x1440），
        // 不能再按 DPR 归一：那样会把屏幕高度缩成 960，把下方的可用空间算成负数，
        // 组件明明离屏幕底边还有几百像素也会被误判为「放不下」而翻到上方。
        // 工作区边缘仅做屏幕夹取，避免菜单落入任务栏。
        const QRect available = output->availableGeometry();
        // 以鼠标为面板原点；仅在屏幕边缘夹取，不再避让宿主组件。
        const QRect host = m_hostWidget ? m_hostWidget->frameGeometry() : QRect();
        m_openAnchor = QPointF(0, 0);
        if (m_anchored) {
            const int inset = m_style.menuPadding;
            const bool centered = alignment == AnchorAlignment::Center;
            const int leading = menuPixels("dock.menuAnchorInset");
            const int alongX = centered ? extent.width() / 2 : leading + inset;
            const int alongY = centered ? extent.height() / 2 : leading + inset;
            const int edgeInset = qFloor(inset - qMin(menuMetric("dock.menuPointerDepth"),
                                                       menuMetric("menu.panelInset")));
            switch (facingEdge) {
            case Qt::BottomEdge:
                origin = QPoint(position.x() - alongX, anchor.top() - gap - extent.height() + edgeInset);
                break;
            case Qt::LeftEdge:
                origin = QPoint(anchor.right() + 1 + gap - edgeInset, position.y() - alongY);
                break;
            case Qt::RightEdge:
                origin = QPoint(anchor.left() - gap - extent.width() + edgeInset, position.y() - alongY);
                break;
            case Qt::TopEdge:
                origin = QPoint(position.x() - alongX, anchor.bottom() + 1 + gap - edgeInset);
                break;
            }
        }
        origin.setX(qBound(available.left(), origin.x(), qMax(available.left(), available.right() - extent.width() + 1)));
        origin.setY(qBound(available.top(), origin.y(), qMax(available.top(), available.bottom() - extent.height() + 1)));
        const QRect captureArea(origin, extent);
        if (m_anchored) {
            const QPointF center = QRectF(captureArea).center();
            m_pointerOffset = facingEdge == Qt::BottomEdge || facingEdge == Qt::TopEdge
                ? position.x() - center.x() : position.y() - center.y();
        }
        RenderDiagnostics::write(QStringLiteral("menu.popup"),
            QStringLiteral("position=%1,%2 host=%3,%4 %5x%6 extent=%7x%8 origin=%9,%10 anchor=%11,%12 available=%13,%14 %15x%16")
                .arg(position.x()).arg(position.y())
                .arg(host.x()).arg(host.y()).arg(host.width()).arg(host.height())
                .arg(extent.width()).arg(extent.height())
                .arg(origin.x()).arg(origin.y())
                .arg(m_openAnchor.x()).arg(m_openAnchor.y())
                .arg(available.x()).arg(available.y())
                .arg(available.width()).arg(available.height()));
        // 弹出路径上不做同步抓屏：它要抓取整个菜单区域并合成下层玻璃快照，
        // 会把菜单的出现推迟 100 ms 以上。先用壁纸切片立即出图，
        // 真实捕获在弹出后的第一帧由 refreshBackdrop 补上，期间正处在淡入过程中。
        const auto material = LiquidGlassStyle::styleFromIndex(settings.value(
            QStringLiteral("material/style"), LiquidGlassStyle::styleIndex(LiquidGlassStyle::kDefaultStyle)).toInt());
        const qreal scale = output->devicePixelRatio()
            * LiquidGlassStyle::menuBackdropScale(material, qMin(1.0f, m_renderScale));
        QImage backdrop = LiquidGlassWidget::desktopWallpaper(captureArea, scale);
        if (backdrop.isNull()) {
            backdrop = QImage(QSize(qMax(1, qRound(extent.width() * scale)),
                                    qMax(1, qRound(extent.height() * scale))), QImage::Format_RGB32);
            backdrop.fill(QColor(42, 68, 72));
        }
        // 回退背景不包含玻璃合成结果，防止反馈。
        m_fallback = backdrop;
        m_lastBackdrop = backdrop;
        const double beforeSurfaceMs = preparationClock.nsecsElapsed() / 1e6;
        createSurface();
        surfaceMs = preparationClock.nsecsElapsed() / 1e6 - beforeSurfaceMs;
        m_surface->setBackgroundImage(backdrop);
    }
    RenderDiagnostics::write("menu.prepare.timing", QString("polished_ms=%1 layout_ms=%2 create_surface_ms=%3 total_ms=%4").arg(polishedMs).arg(layoutMs - polishedMs).arg(surfaceMs).arg(preparationClock.nsecsElapsed() / 1e6));
    return origin;
}

void LiquidGlassMenu::releaseBackdrop()
{
    delete m_preparedClosingGhost.data();
    m_closingFrameDirty = false;
    DesktopCapture::setFrameListener(this, {});
    m_frameNotificationsActive = false;
    m_frameAvailable = false;
    m_captureTimer.stop();
    if (m_openTicker)
        m_openTicker->stop();
    ++m_generation;
    m_capturePending = false;
    NativeWindows::unregisterGlassWindow(m_registeredWindow);
    m_registeredWindow = 0;
    m_cache.clear();
    m_fallback = {};
    m_lastBackdrop = {};
}

bool LiquidGlassMenu::usesPreparedClosingFrame() const
{
    return m_presentation == Presentation::Dock || m_presentation == Presentation::MenuBar;
}

int LiquidGlassMenu::closingFrameDuration() const
{
    if (m_presentation == Presentation::MenuBar)
        return ShellMotion::duration("menu.barFadeOutMs");
    if (m_presentation == Presentation::Dock
        && SettingsAppearance::motionSpeed(m_hostWidget ? m_hostWidget->window() : this) > 0)
        return menuPixels("dock.menuFadeOutMs");
    return 0;
}

void LiquidGlassMenu::spawnClosingGhost()
{
    const int fade = closingFrameDuration();
    if (m_ghostSpawned || !m_registeredWindow || !m_surface
        || (usesPreparedClosingFrame() ? fade <= 0
            : SettingsAppearance::motionSpeed(m_hostWidget ? m_hostWidget->window() : this) <= 0))
        return;
    m_ghostSpawned = true;
    if (auto* ghost = static_cast<MenuClosingGhost*>(m_preparedClosingGhost.data())) {
        m_preparedClosingGhost = nullptr;
        ghost->alignTo(m_surface->mapToGlobal(QPoint()), m_registeredWindow);
        m_closingGhost = ghost;
        ghost->startFade();
        return;
    }
    const QImage frame = m_surface->surfaceSnapshot(true);
    // 子控件的 geometry() 是相对父窗口的（永远是 0,0），必须映射成全局坐标，
    // 否则回收动画会被放到屏幕左上角。
    const QRect globalRect(m_surface->mapToGlobal(QPoint(0, 0)), m_surface->size());
    RenderDiagnostics::write(QStringLiteral("menu.close"),
        QStringLiteral("frame=%1x%2 geometry=%3,%4 %5x%6")
            .arg(frame.width()).arg(frame.height())
            .arg(globalRect.x()).arg(globalRect.y())
            .arg(globalRect.width()).arg(globalRect.height()));
    if (!frame.isNull()) {
        auto* ghost = new MenuClosingGhost(frame, globalRect, m_openAnchor.x(), m_openAnchor.y(), fade,
                                          m_presentation == Presentation::Dock);
        ghost->alignTo(globalRect.topLeft(), m_registeredWindow);
        m_closingGhost = ghost;
        ghost->startFade();
    }
}

void LiquidGlassMenu::hideEvent(QHideEvent* event)
{
    // 正常关闭路径。
    spawnClosingGhost();
    releaseBackdrop();
    QMenu::hideEvent(event);
}

void LiquidGlassMenu::resizeEvent(QResizeEvent* event)
{
    QMenu::resizeEvent(event);
    if (m_surface) {
        m_surface->fit(rect());
        if (usesPreparedClosingFrame() && isVisible() && m_progress >= 1.)
            m_closingFrameDirty = true;
    }
}

void LiquidGlassMenu::moveEvent(QMoveEvent* event)
{
    QMenu::moveEvent(event);
    if (isVisible() && m_registeredWindow) {
            m_unchangedCaptures = 0;
        m_captureTimer.setInterval(menuPixels("menu.captureActiveMs"));
        refreshBackdrop();
    }
}

void LiquidGlassMenu::refreshBackdrop()
{
    if (!isVisible() || !m_registeredWindow || m_capturePending)
        return;
    m_capturePending = true;
    m_frameAvailable = false;
    const quint64 generation = m_generation;
    const QRect area = geometry();
    const qreal scale = devicePixelRatioF() * m_surface->backdropCaptureScale();
    DesktopCapture::request(area, scale, m_registeredWindow, this,
        [this, generation, area](DesktopCapture::Frame frame) {
            if (generation != m_generation)
                return;
            m_capturePending = false;
            if (!isVisible())
                return;
            if (area != geometry()) {
                refreshBackdrop();
                return;
            }
            QImage backdrop = m_cache.merge(std::move(frame), [this]() { return m_fallback; });
            if (backdrop.isNull())
                return;
            LiquidGlassWidget::compositeDesktopGlass(backdrop, area, m_registeredWindow);
            const bool changed = backdrop != m_lastBackdrop;
            if (changed) {
                m_lastBackdrop = backdrop;
                m_surface->setBackgroundImage(backdrop);
            }
            m_unchangedCaptures = changed ? 0 : qMin(6, m_unchangedCaptures + 1);
            const int interval = m_frameNotificationsActive || m_unchangedCaptures >= 6
                                     ? menuPixels("menu.captureIdleMs") : menuPixels("menu.captureActiveMs");
            if (m_captureTimer.isActive() && m_captureTimer.interval() != interval)
                m_captureTimer.setInterval(interval);
            if (m_frameAvailable)
                QTimer::singleShot(0, this, [this, generation] {
                    if (generation == m_generation && m_frameAvailable) refreshBackdrop();
                });
        }, 1, true);
}

void LiquidGlassMenu::paintEvent(QPaintEvent*)
{
    // 子窗口独立绘制，父窗口不能再次调度子窗口更新，以免形成重绘循环。
}

bool LiquidGlassMenu::event(QEvent* event)
{
    const bool handled = QMenu::event(event);
    switch (event->type()) {
    case QEvent::WinIdChange:
        // A first QOpenGLWidget can recreate the native menu surface. Keep the
        // capture exclusion attached to the current handle, including cold opens.
        if (isVisible() && internalWinId() != m_registeredWindow) {
            NativeWindows::unregisterGlassWindow(m_registeredWindow);
            m_registeredWindow = internalWinId();
            NativeWindows::registerGlassWindow(m_registeredWindow);
            ++m_generation;
            m_capturePending = false;
        }
        break;
    case QEvent::KeyPress:
    case QEvent::Leave:
    case QEvent::ActionChanged:
    case QEvent::ActionAdded:
    case QEvent::ActionRemoved:
        if (m_surface && isVisible())
            m_surface->update();
        break;
    default:
        break;
    }
    return handled;
}

void LiquidGlassMenu::paintContents(QPainter& painter)
{
    const bool dark = m_surface->darkModeEnabled();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing,
        !(font().styleStrategy() & QFont::NoAntialias));
    painter.setFont(font());
    // QMenu 的行矩形已经含了面板外圈的内边距（配置的面板内边距），画笔也已按面板原点平移，
    // 这里必须把行坐标退回面板坐标系，否则内容会整体多偏一个内边距：
    // 表现为首行被撑高、分割线偏下、第二行被面板底边裁掉。
    painter.translate(-menuPixels("menu.panelInset"), -menuPixels("menu.panelInset"));

    const auto menuActions = actions();
    const bool menuBar = m_presentation == Presentation::MenuBar;
    const bool hasLeadingGlyph = menuBar && std::any_of(menuActions.cbegin(), menuActions.cend(),
        [](const QAction* action) {
            return action->isVisible() && !action->isSeparator()
                && (action->isCheckable() || !action->icon().isNull() || action->property(kIconProperty).isValid());
        });
    const qreal leading = hasLeadingGlyph
        ? qMax(qreal(m_style.textInset), menuMetric("menu.iconInset") + menuMetric("menu.iconSize") + 5)
        : m_style.textInset;

    QVector<QRectF> itemRows;
    QVector<QRectF> separatorRows;
    for (const QAction* action : menuActions) {
        if (!action->isVisible())
            continue;
        const QRectF geometry = actionGeometry(const_cast<QAction*>(action));
        if (geometry.isEmpty())
            continue;
        if (action->isSeparator())
            separatorRows.append(geometry);
        else
            itemRows.append(geometry);
    }

    if (m_style.rowDividers) {
        // 磨砂玻璃按 iPadOS：整个菜单是同一种底色，行与行之间只有一条 1px 发丝线，
        // 不再给「分隔带」铺底板、也不再给行铺亮底，否则线间会多出一条灰带。
        painter.setPen(QPen(ShellAppearance::color("menu.separator", dark), menuMetric("menu.separatorStroke")));
        for (int i = 0; i + 1 < itemRows.size(); ++i) {
            const QRectF& geometry = itemRows.at(i);
            painter.drawLine(QPointF(geometry.left(), geometry.bottom()),
                             QPointF(geometry.right(), geometry.bottom()));
        }
    } else if (m_style.separatorLine) {
        // 液态玻璃只在分组之间画一条内缩短线。
        painter.setPen(QPen(ShellAppearance::color("menu.separator", dark), menuMetric("menu.separatorStroke")));
        const qreal inset = m_presentation == Presentation::MenuBar
            ? m_style.menuPadding + m_style.textInset : menuMetric("menu.separatorPaintInset");
        for (const QRectF& separator : separatorRows)
            painter.drawLine(QPointF(inset, separator.center().y()),
                             QPointF(width() - inset, separator.center().y()));
    }

    for (const QAction* action : menuActions) {
        const QRectF item = actionGeometry(const_cast<QAction*>(action));
        if (!action->isVisible() || item.isEmpty() || action->isSeparator())
            continue;
        QFont rowFont = font();
        if (action == defaultAction())
            rowFont.setBold(true);
        painter.setFont(rowFont);
        const bool selected = action == activeAction() && action->isEnabled();
        const bool nativeSelection = m_surface->drawsSelection(action);
        if (selected && !nativeSelection) {
            if (m_style.pillHighlight) {
                // Other material styles retain their existing painted highlight.
                QLinearGradient highlight(item.topLeft(), item.bottomLeft());
                highlight.setColorAt(0, ShellAppearance::color("menu.highlightTop", dark));
                highlight.setColorAt(1, ShellAppearance::color("menu.highlightBottom", dark));
                painter.setBrush(highlight);
                painter.setPen(QPen(ShellAppearance::color("menu.highlightRim", dark), menuMetric("menu.highlightRimStroke")));
                const qreal inset = menuMetric("menu.highlightInset");
                const qreal radius = menuMetric("menu.highlightRadius");
                painter.drawRoundedRect(item.adjusted(inset, inset, -inset, -inset), radius, radius);
            } else {
                // 磨砂玻璃：行底顶到菜单边缘，形状由菜单圆角裁出（没有内缩、没有每行圆角）。
                painter.setPen(Qt::NoPen);
                painter.setBrush(ShellAppearance::color("menu.highlightFlat", dark));
                painter.drawRect(item);
            }
        }
        if (action->property(kRasterProperty).isValid()) {
            const QImage image = action->property(kRasterProperty).value<QImage>();
            const qreal inset = menuMetric("menu.rasterInset");
            const QRectF available = item.adjusted(inset, inset, -inset, -inset);
            const QSizeF size = QSizeF(image.size()).scaled(available.size(), Qt::KeepAspectRatio);
            const QRectF target(available.center() - QPointF(size.width(), size.height()) / 2, size);
            painter.save();
            if (!action->isEnabled())
                painter.setOpacity(painter.opacity() * menuMetric("menu.rasterDisabledOpacity"));
            painter.drawImage(target, image);
            painter.restore();
            continue;
        }
        const bool customIcon = action->property(kIconProperty).isValid();
        const auto icon = static_cast<Icon>(action->property(kIconProperty).toInt());
        const QColor color = !action->isEnabled() ? ShellAppearance::color("menu.disabled", dark)
            : nativeSelection ? ShellAppearance::color("menu.selectedForeground", dark)
            : customIcon && icon == Icon::Remove ? ShellAppearance::color("menu.destructive", dark) : ShellAppearance::color("menu.foreground", dark);
        painter.setPen(color);
        const qreal iconSize = menuMetric("menu.iconSize");
        const QRectF iconBox(item.left() + menuMetric("menu.iconInset"),
                             item.center().y() - iconSize / 2, iconSize, iconSize);
        if (action->isCheckable() && action->isChecked()) {
            drawMenuSymbol(painter, iconBox, QStringLiteral("checkmark"), color);
        } else if (!action->icon().isNull()) {
            action->icon().paint(&painter, iconBox.toRect(), Qt::AlignCenter,
                !action->isEnabled() ? QIcon::Disabled : nativeSelection ? QIcon::Selected : QIcon::Normal,
                action->isChecked() ? QIcon::On : QIcon::Off);
        } else if (customIcon) {
            drawIcon(painter, iconBox, icon);
        }
        const QString label = action->text().section(QLatin1Char('\t'), 0, 0);
        QString shortcut = action->text().section(QLatin1Char('\t'), 1);
        if (shortcut.isEmpty()) shortcut = action->shortcut().toString(QKeySequence::NativeText);
        const qreal shortcutWidth = shortcut.isEmpty() ? 0 : painter.fontMetrics().horizontalAdvance(shortcut) + menuMetric("menu.shortcutGap");
        const qreal trailing = m_style.textRightInset;
        const qreal submenuReserve = action->menu() ? menuMetric("menu.submenuReserve") : 0;
        const QRectF titleRect = item.adjusted(leading, 0, -trailing - shortcutWidth - submenuReserve, 0);
        painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic,
                         menuBar ? painter.fontMetrics().elidedText(label, Qt::ElideRight,
                             qMax(0, qFloor(titleRect.width())), Qt::TextShowMnemonic) : label);
        if (!shortcut.isEmpty()) {
            painter.setPen(action->isEnabled() && !nativeSelection ? ShellAppearance::color("menu.shortcut", dark) : color);
            painter.drawText(item.adjusted(leading, 0, -trailing - (menuBar ? submenuReserve : 0), 0), Qt::AlignRight | Qt::AlignVCenter, shortcut);
        }
        if (action->menu()) {
            const qreal glyph = menuMetric("menu.submenuGlyph");
            const qreal size = glyph * 3;
            const qreal right = item.right() - (menuBar ? trailing : menuMetric("menu.submenuInset"));
            drawMenuSymbol(painter, QRectF(right - size + glyph / 2, item.center().y() - size / 2,
                                          size, size), QStringLiteral("chevron-right"), color);
        }

    }
    painter.restore();
}

namespace {
class TextContextMenus final : public QObject
{
public:
    using QObject::QObject;
    static void copyActions(QMenu* source, LiquidGlassMenu* destination) {
        for (QAction* action : source->actions()) {
            if (action->menu()) {
                auto* submenu = new LiquidGlassMenu(destination->font(), destination);
                submenu->setTitle(action->text());
                submenu->setIcon(action->icon());
                submenu->setEnabled(action->isEnabled());
                copyActions(action->menu(), submenu);
                destination->addMenu(submenu);
            } else destination->addAction(action);
        }
    }
    bool eventFilter(QObject* target, QEvent* event) override
    {
        if (event->type() != QEvent::ContextMenu) return false;
        auto* widget = qobject_cast<QWidget*>(target);
        if (!widget || widget->contextMenuPolicy() != Qt::DefaultContextMenu) return false;
        auto* request = static_cast<QContextMenuEvent*>(event);
        QPointer<QMenu> source;
        if (auto* line = qobject_cast<QLineEdit*>(widget))
            source = line->createStandardContextMenu();
        else if (auto* text = qobject_cast<QTextEdit*>(widget))
            source = text->createStandardContextMenu();
        else if (auto* plain = qobject_cast<QPlainTextEdit*>(widget))
            source = plain->createStandardContextMenu();
        else if (auto* label = qobject_cast<QLabel*>(widget)) {
            if (!(label->textInteractionFlags() & (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard)))
                return false;
            source = new QMenu(widget);
            auto* copy = source->addAction(QApplication::translate("QWidgetTextControl", "&Copy"));
            copy->setShortcut(QKeySequence::Copy);
            copy->setEnabled(label->hasSelectedText());
            connect(copy, &QAction::triggered, label, [label] { QApplication::clipboard()->setText(label->selectedText()); });
            auto* selectAll = source->addAction(QApplication::translate("QWidgetTextControl", "Select All"));
            selectAll->setShortcut(QKeySequence::SelectAll);
            connect(selectAll, &QAction::triggered, label, [label] {
                QTextDocument text;
                if (label->textFormat() == Qt::RichText
                    || (label->textFormat() == Qt::AutoText && Qt::mightBeRichText(label->text())))
                    text.setHtml(label->text());
                else text.setPlainText(label->text());
                label->setSelection(0, text.toPlainText().size());
            });
        } else return false;
        if (!source) return false;
        QPointer<LiquidGlassMenu> menu = LiquidGlassMenu::reusable(
            widget->window(), QStringLiteral("textEditing"));
        if (!menu) {
            delete source.data();
            return true;
        }
        menu->setFont(widget->font());
        menu->setHostWidget(widget);
        copyActions(source, menu);
        const QPoint position = request->reason() == QContextMenuEvent::Keyboard
            ? widget->mapToGlobal(widget->rect().center()) : request->globalPos();
        menu->exec(position);
        if (menu)
            menu->clear(); // Standard editing actions belong to the short-lived source menu.
        delete source.data();
        event->accept();
        return true;
    }
};
}

void LiquidGlassMenu::installApplicationMenus()
{
    if (!qApp || qApp->property("glassTextMenusInstalled").toBool()) return;
    qApp->setProperty("glassTextMenusInstalled", true);
    // Qt raster popup effects cannot capture GL children correctly (black menus).
    // All menus use the material renderer's own opacity animation instead.
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
    QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
    qApp->installEventFilter(new TextContextMenus(qApp));
}

void LiquidGlassMenu::clear()
{
    // QMenu::clear removes the actions, but a submenu owned by this menu can
    // outlive its action. Retire only owned menus; borrowed menus stay intact.
    QList<QPointer<QMenu>> owned;
    for (auto* action : actions())
        if (auto* menu = action->menu(); menu && menu->parent() == this)
            owned.append(menu);
    QMenu::clear();
    for (const auto& menu : owned)
        if (menu) {
            menu->hide();
            menu->deleteLater();
        }
}
