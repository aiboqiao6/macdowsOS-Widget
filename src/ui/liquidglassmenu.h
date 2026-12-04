#pragma once

#include "rendering/desktopcapture.h"
#include <QMenu>
#include <QPointF>
#include <QPointer>
#include <QChronoTimer>
#include <QTimer>
#include <QVariantAnimation>

class LiquidGlassMenuSurface;
class QWindow;

// QMenu 管理输入、无障碍、布局和关闭；透明子窗口复用桌面玻璃渲染。
class LiquidGlassMenu final : public QMenu
{
public:
    enum class Icon { Add, Search, Remove, Edit };
    enum class Presentation { Default, Dock, MenuBar };
    explicit LiquidGlassMenu(const QFont& font, QWidget* parent = nullptr,
                             Presentation presentation = Presentation::Default);
    ~LiquidGlassMenu() override;
    void setHostWidget(QWidget* host);
    void setHostWindow(QWindow* host);
    static void installApplicationMenus();
    // One lazy surface per role and owning window. Busy modal menus are never repurposed.
    static LiquidGlassMenu* reusable(QWidget* owner, const QString& role);
    QAction* addGlassAction(const QString& text, Icon icon);
    QAction* addRasterAction(const QString& accessibleName, const QImage& image, const QSizeF& logicalSize);
    QAction* exec(const QPoint& position);
    void popup(const QPoint& position, const QRect& toggleAnchor = {});
    void popupForControl(const QRect& control);
    void dismissFromAnchor();
    void setVisible(bool visible) override;
    enum class AnchorAlignment { Leading, Center };
    void popupAdjacent(const QRect& anchor, Qt::Edge facingEdge, int gap,
                       AnchorAlignment alignment = AnchorAlignment::Leading);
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
    void paintContents(QPainter& painter);
    void refreshBackdrop();
    void invalidateBackdrop();
    void showInitialBackdrop();
    void releaseBackdrop();
    QPoint preparePopup(const QPoint& position, const QRect& anchor = {},
                        Qt::Edge facingEdge = Qt::BottomEdge, int gap = 0,
                        AnchorAlignment alignment = AnchorAlignment::Leading, const QRect& control = {});
    void createSurface();
    QPoint submenuOrigin(const LiquidGlassMenu& parent) const;
    void applyMenuStyle();
    QString shortcutText(const QAction* action) const;
    void startOpenAnimation();
    void applyOpenProgress(qreal progress);
    QPointer<QWidget> m_hostWidget;
    QPointer<QWindow> m_hostWindow;
    QMetaObject::Connection m_hostDestroyed;
    LiquidGlassMenuSurface* m_surface = nullptr;
    // 回收动画：菜单走 hide 或直接被析构两条路径都要触发，只播一次。
    void spawnClosingGhost();
    bool m_ghostSpawned = false;
    bool m_popupPrepared = false;
    QPoint m_popupOrigin;
    QRect m_toggleAnchor;
    bool m_executing = false;
    QPointer<QWidget> m_closingGhost;
    int menuFadeDuration(const char* metric) const;
    int closingFrameDuration() const;
    QVariantAnimation m_openFade;
    QMetaObject::Connection m_openFrame;
    MenuStyle m_style;
    Presentation m_presentation;
    Qt::Edge m_facingEdge = Qt::BottomEdge;
    bool m_anchored = false;
    qreal m_pointerOffset = 0;
    QChronoTimer m_captureTimer;
    DesktopCapture::Cache m_cache;
    QImage m_openingBackdrop, m_lastBackdrop;
    QRect m_openingBackdropArea;
    QRect m_lastBackdropRect, m_lastBackdropArea;
    WId m_registeredWindow = 0;
    quint64 m_generation = 0;
    bool m_capturePending = false;
    bool m_frameNotificationsActive = false;
    bool m_frameAvailable = false;
};
