#pragma once
#include "applicationcatalog.h"
#include "shellsurface.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QRegion>
#include <QTimer>
class WindowModel;
class LiquidGlassMenu;
class DockTooltip;
class DockFolderStack;
class DockWindow final : public ShellSurface {
  public:
    DockWindow(ApplicationCatalog *apps, WindowModel *windows,
               std::function<void(const QString &)> action);
    ~DockWindow() override;
    void refreshItems();
    void applyPreferences();
    void pin(const QString &id, int before = -1);
    void unpin(const QString &id);
    QStringList pinned() const;
    QRect minimizeTarget(const QString &executable) const;
    QRectF itemRect(int index) const;

  protected:
    void paintOverlay(QPainter &) override;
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
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;

  private:
    friend class WidgetRegression;
    struct Item {
        DesktopApplication app;
        quintptr window = 0;
        QRectF rect;
        QImage dockIcon;
        QRectF transitionOrigin;
        QElapsedTimer launchBounce;
        qreal size = 0, restCenter = 0;
        qreal opacity = 1, transitionOpacity = 1;
        bool running = false, pinned = false, special = false;
        int group = 0;
    };
    void layoutItems();
    void coverComposedFrame();
    void commitInputRegion(const QRegion &nativeRegion);
    bool updateMagnification(bool inside);
    void resetMagnification();
    qreal scaledMetric(const char *key) const;
    QRect folderStackAnchor(int index);
    bool popupHoldsMagnification() const;
    void updateTooltip();
    void animate();
    void tick();
    void open(int index, bool fresh = false);
    void activateWindow(quintptr id, const QString &dockItemId);
    void menu(int index, const QPoint &position);
    void popupMenu(const QRect &anchor);
    void updateAutoHide();
    void setVisibilityTarget(qreal target);
    qreal autoHideTravel() const;
    static qreal launchBounceFraction(qint64 elapsedMs);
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
    QVector<QRectF> m_separators, m_separatorOrigins;
    QRectF m_shelfOrigin;
    QTimer m_tick, m_edgePoll, m_folderSpring, m_inputRegionSettle;
    QString m_dropFolder, m_reorderId, m_reorderBefore, m_draggedId;
    QElapsedTimer m_left, m_itemTransition, m_visibilityClock, m_zoomClock;
    qreal m_base = 0, m_magnification = 1, m_visible = 1, m_visibilityTarget = 1;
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
    QPoint m_press;
    QPointF m_leavePoint;
    QPointF m_pointer{-1000, -1000};
    bool m_dragging = false, m_dropActive = false, m_dropOperationPending = false;
    LiquidGlassMenu *m_menu = nullptr;
    DockTooltip* m_tooltip = nullptr;
    DockFolderStack* m_stack = nullptr;
    QPointer<QScreen> m_screen;
};
