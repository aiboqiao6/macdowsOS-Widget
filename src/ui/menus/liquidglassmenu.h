#pragma once

#include "rendering/desktopcapture.h"
#include "ui/dialogs/windowtransitions.h"
#include "shell/settings/shellpreferences.h"
#include <QAbstractNativeEventFilter>
#include <QMenu>
#include <QPointF>
#include <QPointer>
#include <QChronoTimer>
#include <QTimer>
#include <QVariantAnimation>

class LiquidGlassMenuSurface;
class QWindow;

// QMenu 管理输入、无障碍、布局和关闭；透明子窗口复用桌面玻璃渲染。
class LiquidGlassMenu final : public QMenu, private QAbstractNativeEventFilter
{
public:
    enum class Icon { Add, Search, Remove, Edit };
    enum class Presentation { Default, Dock, MenuBar };
    enum class ContextTarget { Default, Desktop };
    explicit LiquidGlassMenu(const QFont& font, QWidget* parent = nullptr,
                             Presentation presentation = Presentation::Default);
    ~LiquidGlassMenu() override;
    void setHostWidget(QWidget* host);
    void setHostWindow(QWindow* host);
    static void installApplicationMenus();
    // One lazy surface per role and owning window. Busy modal menus are never repurposed.
    static LiquidGlassMenu* reusable(QWidget* owner, const QString& role);
    static void dismissHostedBy(QWidget* owner);
    QAction* addGlassAction(const QString& text, Icon icon);
    QAction* addRasterAction(const QString& accessibleName, const QImage& image, const QSizeF& logicalSize);
    QAction* exec(const QPoint& position, const QRect& contextAnchor = {});
    void popup(const QPoint& position, const QRect& toggleAnchor = {});
    void popupContext(QContextMenuEvent* request, ContextTarget target = ContextTarget::Default,
                      const QRect& repeatArea = {});
    void popupContext(const QPoint& position, ContextTarget target = ContextTarget::Default);
    void popupForControl(const QRect& control);
    void dismissFromAnchor();
    void setVisible(bool visible) override;
    enum class AnchorAlignment { Leading, Center };
    void popupAdjacent(const QRect& anchor, Qt::Edge facingEdge, int gap,
                       AnchorAlignment alignment = AnchorAlignment::Leading,
                       const QRect& contextAnchor = {});
    void clear();
protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* target, QEvent* event) override;

private:
    friend class LiquidGlassMenuSurface;
    friend class LiquidGlassMenuStyle;
    struct MenuStyle {
        qreal radius = 0;
        int textInset = 0;
        int textRightInset = 0;
        bool hasShortcuts = false;
        int menuPadding = 0;
        int separatorHeight = 0;
    };
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;
    void paintContents(QPainter& painter);
    void refreshBackdrop();
    void updateBackdropCadence();
    void invalidateBackdrop();
    void refreshMovedBackdrop();
    void showInitialBackdrop(const QPoint& origin, QScreen* display, QImage backdrop = {});
    void releaseBackdrop();
    void registerCaptureWindow();
    QPoint preparePopup(const QPoint& position, const QRect& anchor = {},
                        Qt::Edge facingEdge = Qt::BottomEdge, int gap = 0,
                        AnchorAlignment alignment = AnchorAlignment::Leading, const QRect& control = {});
    void createSurface();
    QPoint submenuOrigin(const LiquidGlassMenu& parent, const QSize& extent) const;
    void preparePresentation();
    void applyMenuStyle();
    QString shortcutText(const QAction* action) const;
    void startOpenAnimation(int duration);
    QPointer<QWidget> m_hostWidget;
    QPointer<QWindow> m_hostWindow;
    QMetaObject::Connection m_hostDestroyed;
    LiquidGlassMenuSurface* m_surface = nullptr;
    // 回收动画：菜单走 hide 或直接被析构两条路径都要触发，只播一次。
    void dismissPopupChain(bool animateScale);
    bool openSubmenuAt(const QPoint& point);
    bool isContextRepeatPoint(const QPoint& global) const;
    bool isDesktopDismissPoint(const QPoint& global) const;
    bool m_desktopContext = false;
    void suppressDockCloseFade(const QPoint& global);
    void spawnClosingGhost();
    bool m_ghostSpawned = false;
    bool m_popupPrepared = false;
    bool m_popupStarting = false;
    QPoint m_popupOrigin, m_popupClick;
    ShellPreferences::MenuAnimation m_menuMotion = ShellPreferences::MenuAnimation::Fade;
    QRect m_toggleAnchor;
    QRect m_contextAnchor;
    QRect m_contextRepeatArea;
    bool m_executing = false;
    QPointer<LiquidGlassMenuSurface> m_closingGhost;
    int menuFadeDuration(const char* metric) const;
    QVariantAnimation m_openFade;
    WindowTransitions::FrameGate m_openFrame;
    bool m_holdingClose = false;
    MenuStyle m_style;
    Presentation m_presentation;
    Qt::Edge m_facingEdge = Qt::BottomEdge;
    bool m_anchored = false;
    qreal m_pointerOffset = 0;
    QChronoTimer m_captureTimer;
    DesktopCapture::Cache m_cache;
    QImage m_lastBackdrop;
    QRect m_lastBackdropRect;
    WId m_registeredWindow = 0;
    quint64 m_generation = 0;
    bool m_capturePending = false;
    bool m_geometryRefreshPending = false;
    bool m_frameNotificationsActive = false;
    bool m_frameAvailable = false;
};
