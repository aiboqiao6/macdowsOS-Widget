#pragma once
#include "shell/search/applicationcatalog.h"
#include "shell/shellsurface.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QPointer>
#include <QRegion>
#include <QSet>
#include <QChronoTimer>
#include <QTimer>
#include <QVariantAnimation>
#include <memory>
#include <optional>
class WindowModel;
struct DesktopWindow;
class LiquidGlassMenu;
class DockTooltip;
class DockFolderStack;
class DockWindowPreviews;
class DockDisplayCopy;
class DockWindow final : public ShellSurface {
  public:
    DockWindow(ApplicationCatalog *apps, WindowModel *windows,
               std::function<void(const QString &)> action);
    ~DockWindow() override;
    void refreshItems();
    void applyPreferences();
    void setDesktopIntegrationEnabled(bool enabled);
    void observeDisplayEdgeMotion(QPoint delta);
    void pin(const QString &id, int before = -1);
    void unpin(const QString &id);
    QStringList pinned() const;
    QRect minimizeTarget(const DesktopWindow &window) const;
    QRectF itemRect(int index) const;

  protected:
    bool realtimeBackdrop() const override { return true; }
    bool event(QEvent *) override;
    void paintOverlay(QPainter &) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void updateWindowMask() override;
    QRect backdropContentRect() const override;
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;

  private:
    friend class WidgetRegression;
    struct Item {
        DesktopApplication app;
        quintptr window = 0;
        quint32 windowProcess = 0;
        QSize windowSize;
        QRectF rect;
        QImage dockIcon;
        QRectF transitionOrigin;
        QElapsedTimer launchBounce, attentionBounce;
        qint64 stopLaunchAt = -1;
        qint64 stopAttentionAt = -1;
        qreal size = 0, restCenter = 0;
        qreal opacity = 1, transitionOpacity = 1;
        bool running = false, pinned = false, special = false;
        int group = 0;
    };
    QVector<DesktopWindow> windowsForApp(const DesktopApplication &app) const;
    int sectionBreaks(int end) const;
    void layoutItems();
    QRect dockWorkArea() const;
    void positionOnDisplay();
    void moveDockToScreen(QScreen *output, bool fromEdge = false);
    void clearDisplaySwitch();
    void resetDisplayEdgeMotion();
    void completeDisplayEdgeMotion();
    QScreen *displayAtExposedEdge() const;
    bool canFollowDisplayEdge() const;
    void coverComposedFrame();
    void commitInputRegion(const QRegion &nativeRegion);
    bool wantsMagnification(Qt::KeyboardModifiers modifiers) const;
    bool updateMagnification(bool inside);
    void resetMagnification();
    void setTouchPressedItem(const QString &id);
    void endTouchInteraction();
    QRectF paintedTileRect(const Item &item) const;
    QRectF windowPreviewRect(const Item &item, const QRectF &tile) const;
    qreal scaledMetric(const char *key) const;
    QRect folderStackAnchor(int index);
    bool popupHoldsMagnification() const;
    void updateTooltip();
    void animate();
    void tick();
    void open(int index, bool fresh = false);
    void activateWindow(quintptr id, const QString &dockItemId);
    void menu(int index, const QPoint &position);
    void popupMenu(const QRect &anchor, const QRect &contextAnchor);
    void updateAutoHide();
    void refreshTrashState();
    void setTrashFull(bool full);
    void setVisibilityTarget(qreal target);
    qreal autoHideTravel() const;
    void startLaunchBounce(const QString &appId, bool deferUntilTile = false);
    void cancelLaunchBounce(const QString &appId);
    static qreal launchBounceFraction(qreal elapsedMs);
    static qreal launchBounceHeight(qreal tileSize);
    static qreal attentionBounceFraction(qreal elapsedMs);
    void beginAttention(quintptr window);
    void acknowledgeAttention(quintptr window);
    bool updateAttention();
    void trackHover(QPointF local, QPointF global);
    void trackDrag(QPointF position, const QString &draggedId);
    QString reorderBefore(QPointF position, const QString &draggedId) const;
    void updateReorderPreview(const QString &draggedId, const QString &beforeId);
    void finishDrag();
    void scheduleFolderSpring(QPointF position,bool external);
    QString documentTargetAt(QPointF position) const;
    QString folderTargetAt(QPointF position) const;
    int pinInsertionIndex(QPointF position, const QStringList &excluded = {}) const;
    int indexAt(QPointF point) const;
    bool edgeAt(QPointF point) const;
    bool dockContains(QPointF point, qreal slop = 0) const;
    bool retainsHoverAt(QPointF point) const;
    bool isDragRemovalPoint(QPointF point) const;
    bool isDockDragOutside(const QDropEvent *event) const;
    ApplicationCatalog *m_apps;
    WindowModel *m_windows;
    std::function<void(const QString &)> m_action;
    QVector<Item> m_items, m_retiringItems;
    QHash<QString, QElapsedTimer> m_launchWithoutTile;
    QVector<QRectF> m_separators, m_separatorOrigins;
    QRectF m_shelfOrigin;
    QChronoTimer m_tick;
    QTimer m_edgePoll, m_folderSpring, m_inputRegionSettle, m_trashPoll, m_holdMenu;
    QTimer m_attentionWake;
    QVariantAnimation m_touchPressAnimation;
    QString m_touchPressedItem;
    qreal m_touchPressScale = 1.;
    bool m_touchInteraction = false;
    bool m_attentionVisible = false;
#ifdef Q_OS_WIN
    std::unique_ptr<DockWindowPreviews> m_windowPreviews;
    std::unique_ptr<DockDisplayCopy> m_displayCopy;
    WId m_shellHookWindow = 0;
    unsigned int m_shellHookMessage = 0;
    void bindShellHook();
    void reserveWorkArea(int logicalDepth);
    void releaseWorkArea();
    void hideTaskbar();
    void restoreTaskbar();
    QTimer m_taskbarPoll;
    WId m_appBarWindow = 0, m_taskbarWindow = 0;
    std::optional<quintptr> m_originalTaskbarState;
    QSet<WId> m_hiddenTaskbars;
    QPointer<QScreen> m_reservedScreen;
    QRect m_requestedWorkArea, m_reservedWorkArea;
    int m_reservedDepth = 0, m_reservedPosition = -1;
    bool m_desktopIntegration = false, m_workAreaDirty = true;
#endif
    QFutureWatcher<std::optional<qint64>> m_trashQuery;
    bool m_trashFull = false;
    QString m_dropFolder, m_reorderId, m_reorderBefore, m_draggedId;
    QElapsedTimer m_left, m_itemTransition, m_visibilityClock, m_zoomClock;
    qreal m_base = 0, m_magnification = 1, m_maxMagnification = 1;
    qreal m_visible = 1, m_visibilityTarget = 1;
    qreal m_visibilityStart = 1, m_visibilityDurationMs = 0;
    int m_position = 0, m_hovered = -1, m_pressed = -1;
    QRectF m_shelf, m_restShelf;
    QRegion m_inputRegion, m_renderedInputRegion, m_composedInputRegion, m_nativeInputRegion;
    WId m_inputRegionWindow = 0;
    qreal m_shelfRadius = 0;
    qreal m_layoutPointer = 0, m_zoomLevel = 0, m_itemProgress = 1;
    bool m_hoverInputValid = false;
    qreal m_zoomStart = 0, m_zoomTarget = 0, m_zoomDurationMs = 0;
    bool m_layoutAnchorValid = false;
    QPoint m_press, m_resizePress;
    int m_resizeInitialSize = 0;
    bool isSizeHandle(QPointF point) const;
    QPointF m_leavePoint;
    QPointF m_pointer{-1000, -1000};
    bool m_dragging = false, m_dropActive = false, m_dropOperationPending = false;
    LiquidGlassMenu *m_menu = nullptr;
    DockTooltip* m_tooltip = nullptr;
    DockFolderStack* m_stack = nullptr;
    QPointer<QScreen> m_screen, m_displayEdgeCandidate;
    QString m_preferredDisplay;
    QTimer m_displayEdgeHold;
    QElapsedTimer m_lastDisplayEdgeMotion;
    QPointF m_displayEdgeMotion;
    bool m_displayEdgeReveal = false;
    bool m_switchingDisplay = false;
};
