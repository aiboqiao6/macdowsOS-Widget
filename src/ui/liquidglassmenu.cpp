#include "liquidglassmenu.h"
#include "windowtransitions.h"
#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include "rendering/renderdiagnostics.h"
#include "rendering/responsivelayout.h"
#include "ui/settingsmotion.h"
#include "shell/shellappearance.h"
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
#include <QMouseEvent>
#include <QToolButton>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmapCache>
#include <QProxyStyle>
#include <QStyleOptionMenuItem>
#include <QScreen>
#include <QVector>
#include "app/appsettings.h"
#include <QShowEvent>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <QtMath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace {
qreal menuMetric(const char* name) { return ShellAppearance::number(name); }
int menuPixels(const char* name) { return qRound(menuMetric(name)); }
constexpr auto kIconProperty = "liquidGlassMenuIcon";
constexpr auto kRasterProperty = "liquidGlassMenuRaster";
constexpr int menuFontSize = 13;
constexpr int menuRowHeight = 24;
constexpr int menuSubmenuOverlap = 5;
constexpr int menuSubmenuColumn = 31;

const QStringList &menuFontFamilies()
{
    static const auto families = [] {
        QStringList result;
        for (const auto &path : {QStringLiteral(":/fonts/sfns-menu.ttf"), QStringLiteral(":/fonts/pingfang-ui-menu.ttf")}) {
            const int id = QFontDatabase::addApplicationFont(path);
            if (id >= 0)
                result.append(QFontDatabase::applicationFontFamilies(id));
        }
        return result;
    }();
    return families;
}

void disableNativePopupMotion(WId id)
{
#ifdef Q_OS_WIN
    if (id) {
        const BOOL disabled = TRUE;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(id), DWMWA_TRANSITIONS_FORCEDISABLED,
                              &disabled, sizeof(disabled));
    }
#else
    Q_UNUSED(id);
#endif
}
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

class LiquidGlassMenuStyle final : public QProxyStyle
{
public:
    explicit LiquidGlassMenuStyle(LiquidGlassMenu* menu) : m_menu(menu) { setParent(menu); }

    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override
    {
        switch (metric) {
        case PM_MenuPanelWidth: return 0;
        case PM_MenuHMargin: return m_menu->m_style.menuPadding;
        case PM_MenuVMargin: return m_menu->m_style.menuPadding + menuPixels("menu.verticalInset");
        case PM_SubMenuOverlap: return 1 - m_menu->m_style.menuPadding - menuSubmenuOverlap;
        default: return QProxyStyle::pixelMetric(metric, option, widget);
        }
    }

    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* result) const override
    {
        if (hint == SH_Menu_Scrollable)
            return true;
        return QProxyStyle::styleHint(hint, option, widget, result);
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents,
                           const QWidget* widget) const override
    {
        if (type == CT_Menu)
            return contents;
        if (type != CT_MenuItem)
            return QProxyStyle::sizeFromContents(type, option, contents, widget);
        const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
        if (!item)
            return contents;
        if (item->menuItemType == QStyleOptionMenuItem::Separator)
            return {1, m_menu->m_style.separatorHeight};
        int titleWidth = contents.width();
        if (item->menuItemType == QStyleOptionMenuItem::DefaultItem) {
            auto font = m_menu->font();
            font.setBold(true);
            const QString title = item->text.section(QLatin1Char('\t'), 0, 0);
            titleWidth = QFontMetrics(font).boundingRect({}, Qt::TextSingleLine | Qt::TextShowMnemonic, title).width();
        }
        int width = titleWidth + m_menu->m_style.textInset + m_menu->m_style.textRightInset;
        if (m_menu->m_style.hasShortcuts)
            width += menuPixels("menu.shortcutGap");
        if (item->menuItemType == QStyleOptionMenuItem::SubMenu)
            width += menuSubmenuColumn;
        return {width, menuRowHeight};
    }

private:
    LiquidGlassMenu* m_menu;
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
        setAppKitMenuCompositionEnabled(true);
        synchronizeMaterial();
        m_object = addGlassObject({}, QSizeF(menu->size()));
        setGlassObjectContinuousCorners(m_object, true);
        setGlassObjectCornerRadius(m_object, float(menuMetric("menu.radius")));
        m_selectionObject = addGlassObject({}, {});
        setGlassObjectContinuousCorners(m_selectionObject, true);
        setGlassObjectVisible(m_selectionObject, false);
    }
    void synchronizeMaterial()
    {
        const QVariant hostTheme = m_menu->m_hostWindow
            ? m_menu->m_hostWindow->property("settingsDark")
            : m_menu->m_hostWidget ? m_menu->m_hostWidget->window()->property("settingsDark") : QVariant{};
        setDarkModeEnabled(hostTheme.isValid() ? hostTheme.toBool() : ShellPreferences::instance()->dark());
        setLightSurface(true);
        setMaterialStyle(LiquidGlassStyle::Style::LiquidGlass);
        setLiquidGlassTransparency(LiquidGlassStyle::kDefaultTransparency);
        setMaterialParameters({});
    }
    LiquidGlassMenuSurface* beginClose(const QImage& backdrop, const QRect& sourceRect, int duration)
    {
        auto* closing = new LiquidGlassMenuSurface(m_menu);
        closing->setParent(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
            | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
        closing->setObjectName(QStringLiteral("glassMenuClosingFrame"));
        closing->setAttribute(Qt::WA_TranslucentBackground);
        closing->setAttribute(Qt::WA_OpaquePaintEvent, false);
        closing->setAttribute(Qt::WA_ShowWithoutActivating);
        closing->setProperty("windowTransitionsExcluded", true);
        closing->setRenderScale(renderScale());
        closing->setRadius(m_radius);
        closing->fit(QRect(QPoint(), size()));
        closing->move(mapToGlobal(QPoint()));
        closing->m_fadeBackdropRect = backdropRect();
        closing->m_fadeInk = QImage((QSizeF(size()) * devicePixelRatioF()).toSize(),
                                    QImage::Format_ARGB32_Premultiplied);
        closing->m_fadeInk.setDevicePixelRatio(devicePixelRatioF());
        closing->m_fadeInk.fill(Qt::transparent);
        {
            QPainter painter(&closing->m_fadeInk);
            drawInk(painter);
        }
        closing->updateSelection();
        closing->m_menu = nullptr;
        closing->setMenuBackdrop(backdrop, sourceRect);
        closing->setSurfaceOpacity(m_surfaceOpacity);

        closing->show();
        closing->m_fadeWindow = closing->winId();
        disableNativePopupMotion(closing->m_fadeWindow);
        NativeWindows::registerGlassWindow(closing->m_fadeWindow);
        auto* timer = new QChronoTimer(QtGlassFlowScene::displayFrameInterval(closing->screen()), closing);
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QChronoTimer::timeout, closing, &LiquidGlassMenuSurface::refreshClosingBackdrop);
        timer->start();

        auto* fade = new QVariantAnimation(closing);
        connect(fade, &QVariantAnimation::valueChanged, closing,
                [closing](const QVariant& value) { closing->setSurfaceOpacity(value.toReal()); });
        connect(fade, &QVariantAnimation::finished, closing, &QObject::deleteLater);
        QTimer::singleShot(duration + 500, closing, &QObject::deleteLater);
        connect(closing, &QOpenGLWidget::frameSwapped, fade,
            [closing, fade, from = m_surfaceOpacity, duration] {
                if (closing->hasCompleteFrame() && !fade->startValue().isValid())
                    WindowTransitions::startOpacity(*fade, from, 0., duration, QEasingCurve::OutQuad);
            });
        return closing;
    }
    ~LiquidGlassMenuSurface() override
    {
        NativeWindows::unregisterGlassWindow(m_fadeWindow);
    }
    float backdropCaptureScale() const { return backdropRenderScale(); }
    QRect backdropRect() const
    {
        const QRect face = m_menu->m_anchored ? rect() : panelRect().toAlignedRect();
        const int margin = 1 + backdropSamplingMargin();
        return face.adjusted(-margin, -margin, margin, margin);
    }
    void setMenuBackdrop(const QImage& image, const QRect& localRect)
    {
        setBackgroundImage(image, localRect);
    }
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
        return action && action == m_menu->activeAction()
            && action->isVisible() && action->isEnabled() && !action->isSeparator()
            && !selectionRect(action).isEmpty();
    }
protected:
    void paintGL() override
    {
        if (m_menu)
            updateSelection();
        QtGlassFlowScene::paintGL();
    }
    void paintOverlay(QPainter& painter) override
    {
        painter.save();
        painter.setOpacity(m_surfaceOpacity);
        if (m_menu)
            drawInk(painter);
        else
            painter.drawImage(QPoint(), m_fadeInk);
        painter.restore();
    }
private:
    void refreshClosingBackdrop()
    {
        if (m_fadePending || !screen())
            return;
        const QPoint origin = mapToGlobal(QPoint());
        const QRect area = m_fadeBackdropRect.translated(origin).intersected(screen()->geometry());
        const qreal scale = devicePixelRatioF() * backdropCaptureScale();
        m_fadePending = true;
        DesktopCapture::request(area, scale, m_fadeWindow, this,
            [this, area, origin, scale](DesktopCapture::Frame frame) {
                m_fadePending = false;
                QImage backdrop = m_fadeCache.merge(std::move(frame), [area, scale] {
                    return LiquidGlassWidget::desktopWallpaper(area, scale);
                });
                if (!backdrop.isNull()) {
                    LiquidGlassWidget::compositeDesktopGlass(backdrop, area, m_fadeWindow);
                    setMenuBackdrop(backdrop, area.translated(-origin));
                }
            }, 1, true);
    }
    void updateSelection()
    {
        const QAction* action = m_menu->activeAction();
        const bool selected = drawsSelection(action);
        setGlassObjectVisible(m_selectionObject, selected);
        if (selected) {
            const QRectF row = selectionRect(action);
            setGlassObjectGeometry(m_selectionObject, row.topLeft(), row.size());
            setGlassObjectCornerRadius(m_selectionObject, float(menuMetric("menu.highlightRadius")));
            const bool dark = darkModeEnabled();
            // NSVisualEffectViewColorMatrixImpl (26B131): emphasized materials
            // 35/36 set the accent as CALayer.backgroundColor and clear its filter.
            const QColor accent = ShellAppearance::color("menu.selectionAccent", dark);
            setGlassObjectFill(m_selectionObject, accent, accent, Qt::transparent, 0.0f,
                panelRect(), float(m_radius));
        }
    }
    void drawInk(QPainter& painter)
    {
        painter.save();
        painter.translate(panelRect().topLeft());
        QPainterPath panelPath;
        panelPath.addRoundedRect(QRectF(QPointF(0, 0), panelRect().size()), m_radius, m_radius);
        painter.setClipPath(panelPath);
        m_menu->paintContents(painter);
        painter.restore();
    }
    QRectF selectionRect(const QAction* action) const {
        const qreal horizontal = menuMetric("menu.highlightHorizontalInset");
        const qreal vertical = menuMetric("menu.highlightInset");
        return QRectF(m_menu->actionGeometry(const_cast<QAction*>(action)))
            .adjusted(horizontal, vertical, -horizontal, -vertical);
    }
    // 面板就是窗口去掉四周配置内边距的部分；行底顶到面板边缘（由菜单圆角裁形）。
    QRectF panelRect() const
    {
        return QRectF(QPointF(menuPixels("menu.panelInset"), menuPixels("menu.panelInset")),
                      QSizeF(qMax(1, m_bounds.width() - menuPixels("menu.panelInset") * 2),
                             qMax(1, m_bounds.height() - menuPixels("menu.panelInset") * 2)));
    }
    void updateOpenGeometry()
    {
        const QRectF panel = panelRect();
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
        setGlassObjectCornerRadius(m_object, float(m_radius));
        setGlassObjectGeometry(m_object, panel.topLeft(), panel.size());
    }
    LiquidGlassMenu* m_menu;
    QImage m_fadeInk;
    QRect m_fadeBackdropRect;
    DesktopCapture::Cache m_fadeCache;
    WId m_fadeWindow = 0;
    bool m_fadePending = false;
    int m_object = -1;
    int m_selectionObject = -1;
    QSize m_bounds;
    qreal m_surfaceOpacity = 1.0;
    qreal m_radius = menuMetric("menu.radius");
};

LiquidGlassMenu::LiquidGlassMenu(const QFont& textFont, QWidget* parent, Presentation presentation)
    : QMenu(parent), m_presentation(presentation)
{
    if (auto* parentMenu = dynamic_cast<LiquidGlassMenu*>(parent))
        m_presentation = parentMenu->m_presentation;
    setHostWidget(parent);
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
    QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
    connect(&m_openFade, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { applyOpenProgress(value.toReal()); });
    setObjectName(QStringLiteral("liquidGlassContextMenu"));
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setSeparatorsCollapsible(true);
    setFont(textFont);
    setStyle(new LiquidGlassMenuStyle(this));
    // QMenu 只负责布局和命中区域，所有像素由透明玻璃子窗口绘制。
    applyMenuStyle();
    connect(this, &QMenu::aboutToShow, this, &LiquidGlassMenu::applyMenuStyle);
    // QMenu::sizeHint can create the native raster window. Attach the GL child
    // first, so Qt selects texture composition before creating that handle.
    // No GL context/FBO is allocated until the menu is actually shown.
    createSurface();
    m_captureTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_captureTimer, &QChronoTimer::timeout, this, &LiquidGlassMenu::refreshBackdrop);
    connect(this, &QMenu::hovered, this, [this]() {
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
    if (m_toggleAnchor.isValid() && isVisible() && qobject_cast<QWidget*>(target)
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const auto global = mouse->globalPosition().toPoint();
        if (mouse->button() == Qt::LeftButton && m_toggleAnchor.contains(global)
            && !actionAt(mapFromGlobal(global))) {
            const auto* popup = QApplication::activePopupWidget();
            if (popup && (popup == this || !popup->geometry().contains(global))) {
                // QWidget::isAncestorOf stops at a popup window. Follow its owners instead.
                for (const auto* owner = popup; owner; owner = owner->parentWidget()) {
                    if (owner == this) {
                        event->accept();
                        dismissFromAnchor();
                        return true;
                    }
                }
            }
        }
    }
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
    connect(m_surface, &QtGlassFlowScene::displayCadenceChanged, this, [this] {
        m_captureTimer.setInterval(QtGlassFlowScene::displayFrameInterval(screen()));
    });
    m_surface->setRenderScale(qBound(.5f, AppSettings().value(QStringLiteral("performance/renderScale"), 0.60).toFloat(), 1.5f));
    m_surface->setRadius(m_style.radius);

}

QString LiquidGlassMenu::shortcutText(const QAction* action) const
{
    const QString explicitText = action->text().section(QLatin1Char('\t'), 1);
    if (!explicitText.isEmpty())
        return explicitText;
    return action->isShortcutVisibleInContextMenu() ? action->shortcut().toString(QKeySequence::NativeText)
                                                    : QString();
}

void LiquidGlassMenu::applyMenuStyle()
{
    auto menuFont = font();
    auto families = menuFontFamilies();
    for (const auto &family : menuFont.families())
        if (!families.contains(family))
            families.append(family);
    menuFont.setFamilies(families);
    menuFont.setHintingPreference(QFont::PreferNoHinting);
    menuFont.setPixelSize(menuFontSize);
    menuFont.setWeight(QFont::Normal);
    menuFont.setLetterSpacing(QFont::PercentageSpacing, 100);
    menuFont.setKerning(true);
    const auto menuActions = actions();
    const bool hasCheckmark = std::any_of(menuActions.cbegin(), menuActions.cend(), [](const QAction* action) {
        return action->isVisible() && action->isCheckable();
    });
    const bool hasIcon = std::any_of(menuActions.cbegin(), menuActions.cend(), [](const QAction* action) {
        return action->isVisible() && (!action->icon().isNull() || action->property(kIconProperty).isValid());
    });
    m_style.radius = menuMetric("menu.radius");
    const int plainInset = menuPixels("menu.plainTextInset");
    m_style.textInset = hasIcon ? menuPixels("menu.textInset") : plainInset;
    if (hasCheckmark)
        m_style.textInset = qMax(m_style.textInset, plainInset + 14);
    m_style.textRightInset = plainInset;
    m_style.menuPadding = menuPixels("menu.panelInset");
    m_style.separatorHeight = menuPixels("menu.liquidSeparatorHeight");
    m_style.hasShortcuts = std::any_of(menuActions.cbegin(), menuActions.cend(), [this](const QAction* action) {
        return action->isVisible() && !shortcutText(action).isEmpty();
    });
    const int minimumPanelWidth = m_presentation == Presentation::MenuBar
        ? (property("finderFileMenu").toBool() ? 244 : 142) : 0;
    setMinimumWidth(minimumPanelWidth ? minimumPanelWidth + 2 * m_style.menuPadding : 0);
    setFont(menuFont);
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
    if (isVisible())
        applyMenuStyle();
    return action;
}

QAction* LiquidGlassMenu::addRasterAction(const QString& accessibleName, const QImage& image,
                                               const QSizeF& logicalSize)
{
    auto* action = new QWidgetAction(this);
    // This widget supplies QMenu's row geometry and accessibility only. The GL
    // overlay draws the raster so it shares clipping and fade with text rows.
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
        preparePopup(pos() + QPoint(m_style.menuPadding, m_style.menuPadding));
    m_popupPrepared = false;
    QMenu::showEvent(event);
    if (!m_toggleAnchor.isValid()) {
        if (auto* button = qobject_cast<QToolButton*>(parentWidget()); button && button->menu() == this)
            m_toggleAnchor = QRect(button->mapToGlobal(QPoint()), button->size());
    }
    if (m_toggleAnchor.isValid())
        qApp->installEventFilter(this);
    const auto* parent = dynamic_cast<const LiquidGlassMenu*>(parentWidget());
    move(parent && parent->activeAction() && parent->activeAction()->menu() == this
        ? submenuOrigin(*parent) : m_popupOrigin);
    createSurface();
    m_surface->setRadius(m_style.radius);
    m_surface->fit(rect());
    m_surface->synchronizeMaterial();
    m_ghostSpawned = false;
    applyOpenProgress(0.);
    m_surface->show();
    m_registeredWindow = winId();
    disableNativePopupMotion(m_registeredWindow);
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
    showInitialBackdrop();
    startOpenAnimation();
    QTimer::singleShot(0, this, &LiquidGlassMenu::refreshBackdrop);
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
    }
    m_captureTimer.setInterval(QtGlassFlowScene::displayFrameInterval(screen()));
    m_captureTimer.start();
}

int LiquidGlassMenu::menuFadeDuration(const char* metric) const
{
    return SettingsAppearance::motion(m_hostWidget ? m_hostWidget->window() : this, menuPixels(metric));
}

void LiquidGlassMenu::startOpenAnimation()
{
    const int duration = menuFadeDuration("menu.fadeInMs");
    disconnect(m_openFrame);
    m_openFade.stop();
    const auto start = [this, duration] {
        WindowTransitions::startOpacity(m_openFade, m_surface->glassPresentationOpacity(), 1.,
                                        duration, QEasingCurve::OutCubic);
    };
    if (m_surface->hasCompleteFrame()) {
        start();
    } else {
        m_openFrame = connect(m_surface, &QOpenGLWidget::frameSwapped, this, [this, start] {
            if (isVisible() && m_surface->hasCompleteFrame()) {
                disconnect(m_openFrame);
                start();
            }
        });
    }
}

void LiquidGlassMenu::applyOpenProgress(qreal progress)
{
    if (!m_surface)
        return;
    m_surface->setSurfaceOpacity(progress);
    m_surface->update();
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
    if (visible && !isVisible()) {
        const QSize extent = sizeHint();
        m_surface->fit(QRect(QPoint(), extent));
        const auto* parent = dynamic_cast<const LiquidGlassMenu*>(parentWidget());
        const QPoint origin = parent && parent->activeAction() && parent->activeAction()->menu() == this
            ? submenuOrigin(*parent) : (m_popupPrepared ? m_popupOrigin : pos());
        auto* display = QGuiApplication::screenAt(QRect(origin, extent).center());
        if (!display)
            display = screen();
        if (display) {
            m_openingBackdropArea = m_surface->backdropRect().translated(origin).intersected(display->geometry());
            m_openingBackdrop = DesktopCapture::grabVisibleBackdrop(m_openingBackdropArea,
                display->devicePixelRatio() * m_surface->backdropCaptureScale());
        }
    } else if (!visible && isVisible()) {
        spawnClosingGhost();
    }
    QMenu::setVisible(visible);
}

void LiquidGlassMenu::popup(const QPoint& position, const QRect& toggleAnchor)
{
    m_toggleAnchor = toggleAnchor;
    QElapsedTimer popupClock;
    popupClock.start();
    const QPoint origin = preparePopup(position);
    const double preparationMs = popupClock.nsecsElapsed() / 1e6;
    if (isVisible()) {
        m_popupPrepared = false;
        setGeometry(QRect(origin, sizeHint()));
        m_surface->setRadius(m_style.radius);
        if (m_presentation == Presentation::MenuBar)
            raise();
        m_surface->update();
        QTimer::singleShot(0, this, &LiquidGlassMenu::refreshBackdrop);
        update();
    } else {
        QMenu::popup(origin);
    }
    RenderDiagnostics::write("menu.popup.timing", QString("prepare_ms=%1 show_ms=%2")
        .arg(preparationMs).arg(popupClock.nsecsElapsed() / 1e6 - preparationMs));
}

void LiquidGlassMenu::popupForControl(const QRect& control)
{
    m_toggleAnchor = control;
    QMenu::popup(preparePopup(control.center(), {}, Qt::TopEdge, menuPixels("menu.choiceGap"),
                              AnchorAlignment::Leading, control));
}

void LiquidGlassMenu::popupAdjacent(const QRect& anchor, Qt::Edge facingEdge, int gap,
                                    AnchorAlignment alignment)
{
    QMenu::popup(preparePopup(anchor.center(), anchor, facingEdge, gap, alignment));
}

QPoint LiquidGlassMenu::preparePopup(const QPoint& position, const QRect& anchor, Qt::Edge facingEdge,
                                     int gap, AnchorAlignment alignment, const QRect& control)
{
    QElapsedTimer preparationClock;
    preparationClock.start();
    double polishedMs = 0, layoutMs = 0, surfaceMs = 0;
    m_popupPrepared = true;
    m_anchored = anchor.isValid();
    m_facingEdge = facingEdge;
    m_pointerOffset = 0;
    if (!isVisible())
        delete m_closingGhost.data();
    ++m_generation;
    m_cache.clear();
    m_capturePending = false;
    if (m_surface)
        m_surface->setRenderScale(qBound(.5f, AppSettings().value(QStringLiteral("performance/renderScale"), 0.60).toFloat(), 1.5f));
    // 材质决定菜单外观，必须在算 sizeHint 之前应用。
    applyMenuStyle();
    QScreen* output = QGuiApplication::screenAt(position);
    if (!output)
        output = m_hostWidget ? m_hostWidget->screen() : QGuiApplication::primaryScreen();
    // 将外圈留白从弹出原点扣除，对齐可见的面板边缘。
    QPoint origin = position - QPoint(menuPixels("menu.panelInset"), menuPixels("menu.panelInset"));
    if (output) {
        ensurePolished();
        polishedMs = preparationClock.nsecsElapsed() / 1e6;
        QSize extent = sizeHint();
        layoutMs = preparationClock.nsecsElapsed() / 1e6;
        // 组件几何与 QScreen::geometry 在本应用里是同一套坐标（屏幕 2560x1440），
        // 不能再按 DPR 归一：那样会把屏幕高度缩成 960，把下方的可用空间算成负数，
        // 组件明明离屏幕底边还有几百像素也会被误判为「放不下」而翻到上方。
        // 工作区边缘仅做屏幕夹取，避免菜单落入任务栏。
        QRect available = output->availableGeometry();
        if (m_presentation == Presentation::MenuBar && !m_anchored)
            available.setTop(qMax(output->geometry().top(), qMin(available.top(), origin.y())));
        extent.setHeight(qMin(extent.height(), available.height()));
        // 以鼠标为面板原点；仅在屏幕边缘夹取，不再避让宿主组件。
        const QRect host = m_hostWidget ? m_hostWidget->frameGeometry() : QRect();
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
        if (control.isValid()) {
            const int inset = m_style.menuPadding;
            const int below = control.bottom() + 1 + gap - inset;
            const int above = control.top() - gap - extent.height() + inset;
            const bool placeBelow = below + extent.height() <= available.bottom() + 1
                || control.center().y() <= available.center().y();
            origin = QPoint(control.left() - inset, placeBelow ? below : above);
        }
        const int gutter = m_anchored ? 0 : m_style.menuPadding;
        const int left = available.left() - gutter;
        const int top = available.top() - gutter;
        origin.setX(qBound(left, origin.x(), qMax(left, available.right() + gutter - extent.width() + 1)));
        origin.setY(qBound(top, origin.y(), qMax(top, available.bottom() + gutter - extent.height() + 1)));
        const QRect captureArea(origin, extent);
        if (m_anchored) {
            const QPointF center = QRectF(captureArea).center();
            m_pointerOffset = facingEdge == Qt::BottomEdge || facingEdge == Qt::TopEdge
                ? position.x() - center.x() : position.y() - center.y();
        }
        RenderDiagnostics::write(QStringLiteral("menu.popup"),
            QStringLiteral("position=%1,%2 host=%3,%4 %5x%6 extent=%7x%8 origin=%9,%10 available=%11,%12 %13x%14")
                .arg(position.x()).arg(position.y())
                .arg(host.x()).arg(host.y()).arg(host.width()).arg(host.height())
                .arg(extent.width()).arg(extent.height())
                .arg(origin.x()).arg(origin.y())
                .arg(available.x()).arg(available.y())
                .arg(available.width()).arg(available.height()));
        const double beforeSurfaceMs = preparationClock.nsecsElapsed() / 1e6;
        createSurface();
        if (!isVisible()) {
            m_surface->setRadius(m_style.radius);
            m_surface->fit(QRect(QPoint(), extent));
            m_surface->synchronizeMaterial();
        }
        surfaceMs = preparationClock.nsecsElapsed() / 1e6 - beforeSurfaceMs;
    }
    RenderDiagnostics::write("menu.prepare.timing", QString("polished_ms=%1 layout_ms=%2 create_surface_ms=%3 total_ms=%4").arg(polishedMs).arg(layoutMs - polishedMs).arg(surfaceMs).arg(preparationClock.nsecsElapsed() / 1e6));
    m_popupOrigin = origin;
    return origin;
}

QPoint LiquidGlassMenu::submenuOrigin(const LiquidGlassMenu& parent) const
{
    const auto* display = parent.screen();
    if (!display)
        return m_popupOrigin;
    const int gutter = m_style.menuPadding;
    const int parentGutter = parent.m_style.menuPadding;
    const QRect panel = parent.geometry().adjusted(parentGutter, parentGutter, -parentGutter, -parentGutter);
    const QRect available = display->availableGeometry();
    const int right = panel.right() + 1 - menuSubmenuOverlap - gutter;
    const int left = panel.left() + menuSubmenuOverlap - width() + gutter;
    const bool fitsRight = right + width() - gutter <= available.right() + 1;
    const bool fitsLeft = left + gutter >= available.left();
    const bool opensRight = parent.isRightToLeft() ? !fitsLeft && fitsRight : fitsRight || !fitsLeft;
    const int xmin = available.left() - gutter;
    const int xmax = qMax(xmin, available.right() + 1 - width() + gutter);
    const int x = qBound(xmin, opensRight ? right : left, xmax);
    const auto row = parent.actionGeometry(parent.activeAction());
    const int firstRowOffset = gutter + menuPixels("menu.verticalInset");
    const int ymin = available.top() - gutter;
    const int ymax = qMax(ymin, available.bottom() + 1 - height() + gutter);
    const int y = qBound(ymin, parent.mapToGlobal(row.topLeft()).y() - firstRowOffset, ymax);
    return QPoint(x, y);
}

void LiquidGlassMenu::invalidateBackdrop()
{
    // A relocated popup needs a fresh sample from underneath its new bounds.
    ++m_generation;
    m_capturePending = false;
    m_frameAvailable = false;
    m_cache.clear();
    if (m_registeredWindow) {
        showInitialBackdrop();
    } else if (m_surface) {
        m_lastBackdrop = {};
        m_lastBackdropRect = {};
        m_lastBackdropArea = {};
        disconnect(m_openFrame);
        m_openFade.stop();
        applyOpenProgress(0.);
        m_surface->setMenuBackdrop({}, {});
    }
}

void LiquidGlassMenu::showInitialBackdrop()
{
    if (!screen())
        return;
    const QPoint origin = m_surface->mapToGlobal(QPoint());
    const QRect area = m_surface->backdropRect().translated(origin).intersected(screen()->geometry());
    const qreal scale = devicePixelRatioF() * m_surface->backdropCaptureScale();
    QImage backdrop = area == m_openingBackdropArea ? m_openingBackdrop : QImage{};
    m_openingBackdrop = {};
    m_openingBackdropArea = {};
    if (backdrop.isNull()) {
        backdrop = LiquidGlassWidget::desktopWallpaper(area, scale);
        const QRect overlap = area.intersected(m_lastBackdropArea);
        if (!backdrop.isNull() && !m_lastBackdrop.isNull() && !overlap.isEmpty()) {
            const auto project = [](const QRect &overlap, const QRect &area, const QImage &image) {
                const qreal sx = image.width() / qreal(area.width());
                const qreal sy = image.height() / qreal(area.height());
                return QRectF((overlap.x() - area.x()) * sx, (overlap.y() - area.y()) * sy,
                              overlap.width() * sx, overlap.height() * sy);
            };
            QPainter painter(&backdrop);
            painter.resetTransform();
            painter.scale(1. / backdrop.devicePixelRatio(), 1. / backdrop.devicePixelRatio());
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(project(overlap, area, backdrop), m_lastBackdrop,
                              project(overlap, m_lastBackdropArea, m_lastBackdrop));
        }
    }
    m_lastBackdrop = std::move(backdrop);
    m_lastBackdropArea = area;
    m_lastBackdropRect = area.translated(-origin);
    m_surface->setMenuBackdrop(m_lastBackdrop, m_lastBackdropRect);
}

void LiquidGlassMenu::releaseBackdrop()
{
    disconnect(m_openFrame);
    m_openFade.stop();
    DesktopCapture::setFrameListener(this, {});
    m_frameNotificationsActive = false;
    m_captureTimer.stop();
    NativeWindows::unregisterGlassWindow(m_registeredWindow);
    m_registeredWindow = 0;
    invalidateBackdrop();
}

int LiquidGlassMenu::closingFrameDuration() const
{
    return menuFadeDuration("menu.fadeOutMs");
}

void LiquidGlassMenu::dismissFromAnchor()
{
    // A click on the opener belongs to this popup, including when a submenu owns the grab.
    const auto stopReplayAndFade = [](LiquidGlassMenu* menu) {
        menu->setAttribute(Qt::WA_NoMouseReplay);
        menu->m_ghostSpawned = true;
        delete menu->m_closingGhost.data();
    };
    stopReplayAndFade(this);
    QList<QPointer<LiquidGlassMenu>> visibleSubmenus;
    for (auto* submenu : findChildren<QMenu*>()) {
        if (auto* glass = dynamic_cast<LiquidGlassMenu*>(submenu)) {
            stopReplayAndFade(glass);
            if (glass->isVisible())
                visibleSubmenus.prepend(glass);
        }
    }
    for (const auto& submenu : visibleSubmenus)
        if (submenu && submenu->isVisible())
            submenu->hide();
    hide();
}

void LiquidGlassMenu::spawnClosingGhost()
{
    if (m_ghostSpawned || !m_registeredWindow || !m_surface || m_lastBackdrop.isNull()
        || !m_surface->hasCompleteFrame() || m_surface->glassPresentationOpacity() <= 0.)
        return;
    const auto duration = closingFrameDuration();
    if (duration <= 0)
        return;
    m_ghostSpawned = true;
    m_closingGhost = m_surface->beginClose(m_lastBackdrop, m_lastBackdropRect, duration);
}

void LiquidGlassMenu::hideEvent(QHideEvent* event)
{
    // 正常关闭路径。
    qApp->removeEventFilter(this);
    m_toggleAnchor = {};
    spawnClosingGhost();
    releaseBackdrop();
    QMenu::hideEvent(event);
}

void LiquidGlassMenu::resizeEvent(QResizeEvent* event)
{
    QMenu::resizeEvent(event);
    if (m_surface)
        m_surface->fit(rect());
    if (isVisible() && m_registeredWindow && event->oldSize() != event->size()) {
        invalidateBackdrop();
        refreshBackdrop();
    }
}

void LiquidGlassMenu::moveEvent(QMoveEvent* event)
{
    QMenu::moveEvent(event);
    if (isVisible() && m_registeredWindow && event->oldPos() != event->pos()) {
        invalidateBackdrop();
        refreshBackdrop();
    }
}

void LiquidGlassMenu::refreshBackdrop()
{
    if (!isVisible() || !m_registeredWindow || m_capturePending || !screen())
        return;
    const QRect popupGeometry = geometry();
    const QRect localRect = m_surface->backdropRect();
    const QRect area = localRect.translated(popupGeometry.topLeft()).intersected(screen()->geometry());
    if (area.isEmpty())
        return;
    m_capturePending = true;
    m_frameAvailable = false;
    const quint64 generation = m_generation;
    const QRect sourceRect = area.translated(-popupGeometry.topLeft());
    const qreal scale = devicePixelRatioF() * m_surface->backdropCaptureScale();
    DesktopCapture::request(area, scale, m_registeredWindow, this,
        [this, generation, popupGeometry, area, sourceRect, scale](DesktopCapture::Frame frame) {
            if (generation != m_generation)
                return;
            m_capturePending = false;
            if (!isVisible() || !screen())
                return;
            if (scale != devicePixelRatioF() * m_surface->backdropCaptureScale()
                || popupGeometry != geometry() || sourceRect != m_surface->backdropRect().intersected(
                    screen()->geometry().translated(-popupGeometry.topLeft()))) {
                refreshBackdrop();
                return;
            }
            QImage backdrop = m_cache.merge(std::move(frame), [area, scale] {
                return LiquidGlassWidget::desktopWallpaper(area, scale);
            });
            if (backdrop.isNull()) {
                RenderDiagnostics::write("menu.backdrop-incomplete",
                    QString("pos=%1,%2 size=%3x%4").arg(area.x()).arg(area.y())
                        .arg(area.width()).arg(area.height()), 1000);
                return;
            }
            LiquidGlassWidget::compositeDesktopGlass(backdrop, area, m_registeredWindow);
            const bool changed = backdrop != m_lastBackdrop || sourceRect != m_lastBackdropRect;
            if (changed) {
                m_lastBackdrop = backdrop;
                m_lastBackdropArea = area;
                m_lastBackdropRect = sourceRect;
                m_surface->setMenuBackdrop(backdrop, sourceRect);
            }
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
    if (m_surface && isVisible() && (event->type() == QEvent::ActionAdded
        || event->type() == QEvent::ActionChanged || event->type() == QEvent::ActionRemoved))
        applyMenuStyle();
    const bool handled = QMenu::event(event);
    switch (event->type()) {
    case QEvent::WinIdChange:
        disableNativePopupMotion(internalWinId());
        // A first QOpenGLWidget can recreate the native menu surface. Keep the
        // capture exclusion attached to the current handle, including cold opens.
        if (isVisible() && internalWinId() != m_registeredWindow) {
            NativeWindows::unregisterGlassWindow(m_registeredWindow);
            m_registeredWindow = internalWinId();
            NativeWindows::registerGlassWindow(m_registeredWindow);
            invalidateBackdrop();
        }
        break;
    case QEvent::DevicePixelRatioChange:
        if (isVisible() && m_registeredWindow) {
            invalidateBackdrop();
            QTimer::singleShot(0, this, &LiquidGlassMenu::refreshBackdrop);
        }
        break;
    case QEvent::KeyPress:
    case QEvent::Leave:
    case QEvent::ActionChanged:
    case QEvent::ActionAdded:
    case QEvent::ActionRemoved:
        if (m_surface && isVisible()) {
            m_surface->update();
        }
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
    const qreal leading = m_style.textInset;

    const qreal inset = menuMetric("menu.separatorPaintInset");
    const QPen separatorPen(ShellAppearance::color("menu.separator", dark),
                            menuMetric("menu.separatorStroke"));
    painter.setPen(separatorPen);
    for (const QAction* action : menuActions) {
        if (!action->isVisible() || !action->isSeparator())
            continue;
        const QRectF row = actionGeometry(const_cast<QAction*>(action));
        if (row.width() > 2 * inset)
            painter.drawLine(QPointF(row.left() + inset, row.center().y()),
                             QPointF(row.right() - inset, row.center().y()));
    }

    for (const QAction* action : menuActions) {
        const QRectF item = actionGeometry(const_cast<QAction*>(action));
        if (!action->isVisible() || item.isEmpty() || action->isSeparator())
            continue;
        QFont rowFont = font();
        if (action == defaultAction())
            rowFont.setBold(true);
        painter.setFont(rowFont);
        const bool nativeSelection = m_surface->drawsSelection(action);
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
        const QString shortcut = shortcutText(action);
        const qreal shortcutWidth = shortcut.isEmpty() ? 0 : painter.fontMetrics().horizontalAdvance(shortcut) + menuMetric("menu.shortcutGap");
        const qreal trailing = m_style.textRightInset;
        const qreal submenuReserve = action->menu() ? menuSubmenuColumn : 0;
        const QRectF titleRect = item.adjusted(leading, 0, -trailing - shortcutWidth - submenuReserve, 0);
        painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic,
                         painter.fontMetrics().elidedText(label, Qt::ElideMiddle,
                             qMax(0, qFloor(titleRect.width())), Qt::TextShowMnemonic));
        if (!shortcut.isEmpty()) {
            painter.setPen(action->isEnabled() && !nativeSelection ? ShellAppearance::color("menu.shortcut", dark) : color);
            painter.drawText(item.adjusted(leading, 0, -trailing - submenuReserve, 0), Qt::AlignRight | Qt::AlignVCenter, shortcut);
        }
        if (action->menu()) {
            const qreal glyph = menuMetric("menu.submenuGlyph");
            const qreal size = glyph * 3;
            const qreal right = item.right() - menuMetric("menu.submenuInset");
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
