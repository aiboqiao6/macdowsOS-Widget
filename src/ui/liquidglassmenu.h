#pragma once

#include "rendering/desktopcapture.h"
#include <QMenu>
#include <QPointF>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>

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
    void popup(const QPoint& position);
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
    // 两种材质对应两套菜单外观：磨砂是 iPadOS 的整行分隔与整行高亮，
    // 液态玻璃是 macOS 的圆角高亮块与分组细线。
    struct MenuStyle {
        qreal radius = 0;
        int rowPadding = 0;        // 每行上下内边距
        int textInset = 0;
        int textRightInset = 0;
        int minWidth = 0;        // 菜单最小宽度：iPadOS 的菜单明显更宽
        int menuPadding = 0;       // 菜单外圈留白：iPadOS 的行底顶到边缘，取 0
        int separatorHeight = 0;   // 分组分隔的高度：磨砂样式只剩 1px，避免线与高亮之间露白
        bool rowDividers = false;  // 行与行之间的整条发丝线
        bool pillHighlight = true; // 悬停高亮是内缩的圆角块
        bool separatorLine = true; // 分组分隔符自己画一条短线
    };
    void paintContents(QPainter& painter);
    void refreshBackdrop();
    void releaseBackdrop();
    QPoint preparePopup(const QPoint& position, const QRect& anchor = {},
                        Qt::Edge facingEdge = Qt::BottomEdge, int gap = 0,
                        AnchorAlignment alignment = AnchorAlignment::Leading);
    void createSurface();
    void applyMenuStyle();
    // 弹出动画：与设置页下拉菜单同一套弹簧，玻璃与内容一起从锚点角弹到位。
    void startOpenAnimation();
    void tickSpring();
    void applyOpenProgress(qreal progress);
    QPointer<QWidget> m_hostWidget;
    QPointer<QWindow> m_hostWindow;
    QMetaObject::Connection m_hostDestroyed;
    LiquidGlassMenuSurface* m_surface = nullptr;
    // 回收动画：菜单走 hide 或直接被析构两条路径都要触发，只播一次。
    void spawnClosingGhost();
    bool m_ghostSpawned = false;
    bool m_popupPrepared = false;
    bool m_executing = false;
    QPointer<QWidget> m_closingGhost;
    bool usesPreparedClosingFrame() const;
    int closingFrameDuration() const;
    QPointer<QWidget> m_preparedClosingGhost;
    bool m_closingFrameDirty = false;
    QTimer* m_openTicker = nullptr;
    QElapsedTimer m_openClock;
    QPointF m_openAnchor{0.0, 0.0};   // 菜单从离组件最近的那只角长出来。
    qreal m_progress = 1.0;
    qreal m_velocity = 0.0;
    MenuStyle m_style;
    Presentation m_presentation;
    Qt::Edge m_facingEdge = Qt::BottomEdge;
    bool m_anchored = false;
    qreal m_pointerOffset = 0;
    QTimer m_captureTimer;
    DesktopCapture::Cache m_cache;
    QImage m_fallback;
    QImage m_lastBackdrop;
    WId m_registeredWindow = 0;
    quint64 m_generation = 0;
    int m_unchangedCaptures = 0;
    bool m_capturePending = false;
    bool m_frameNotificationsActive = false;
    bool m_frameAvailable = false;
    float m_renderScale = 1.0f;
};
