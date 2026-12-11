#pragma once
#include "shell/shellsurface.h"
#include "notificationstore.h"
#include <QCache>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include "ui/dialogs/windowtransitions.h"
#include <QVariantAnimation>
class DesktopWidget;
class ApplicationCatalog;
class MenuBarWindow;

class NotificationPanel final : public ShellSurface {
  public:
    NotificationPanel(NotificationStore *, std::function<void(const QString &)>,
                      MenuBarWindow *menuBar = nullptr, const ApplicationCatalog *catalog = nullptr);
    void open(QScreen *screen, const QRect &clockAnchor = {});
    void dismiss() override;
    void addLibraryWidget(int encodedKind, const QString &definitionId, const QPoint &position);
    bool isClosing() const { return m_closing; }

  protected:
    bool isOutsidePressExempt(const QPoint &) const override;
    bool hasPopupFocus() const override;
    QRegion popupInkFootprint() const override;
    void paintOverlay(QPainter &) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;

  private:
    friend class WidgetRegression;
    void rebuild(bool animateIncoming = false);
    void layoutRows();
    void setGroupExpanded(const QString &appId, bool expanded);
    qreal groupExpansion(const QString &appId, qreal *velocity = nullptr) const;
    void refreshCards();
    bool saveSidebarWidgets(const QStringList &order, const QVariantMap &instances);
    QHash<QString, DesktopWidget *> m_sidebarInstances;
    enum class RowType { GroupHeader, Notice, Overflow, ClearFooter, Widget, EditWidgets };
    struct Row {
        RowType type;
        QRectF rect;
        int index = 0;
        qreal contentOpacity = 1;
        bool interactive = true;
        bool groupFront = false;
    };
    void updateRows();
    qreal appendNotificationRows(QVector<Row> &rows, bool afterRemoval) const;
    void updateRemovalLayout();
    qreal removalLayoutProgress() const;
    qreal widgetRemovalOffset() const;
    void updateHitsAndGlass();
    void updateGlass();
    qreal dismissButtonOpacity(const Row &row) const;
    void animatePresentation(qreal target);
    void animateGesturePresentation(qreal target);
    void startPresentationClock(qreal seconds);
    void applyPresentation(qreal progress);
    void updateDismissButtons();
    using WidgetPositions = QHash<QString, QPointF>;
    QVector<Row> widgetRows(qreal top, qsizetype from = -1, qsizetype to = -1) const;
    QString widgetGridKey(const Row &row) const;
    WidgetPositions widgetPositions(const QVector<Row> &rows, bool displayed) const;
    WidgetPositions widgetOffsets(const WidgetPositions &positions) const;
    void animateWidgetGrid(WidgetPositions from, WidgetPositions to);
    void updateWidgetDragLayout();
    const Row *widgetRowAt(const QPointF &point, bool displayed) const;
    qsizetype widgetDropIndex(const QPointF &point) const;
    const Row *draggedWidgetRow() const;
    QRectF draggedWidgetRect() const;
    void finishWidgetDrag(qsizetype destination = -1);
    void resetWidgetDrag();
    void moveWidget(const QString &id, qsizetype destination);
    void removeSidebarWidget(const QString &id);
    void updateWidgetRemoveTarget(const QPointF &position, Qt::KeyboardModifiers modifiers);
    struct CardTransition {
        qreal slide = 0;
        qreal opacity = 1;
    };
    struct NoticeSwipe {
        QSet<QString> ids;
        QPointF origin;
        qreal translation = 0;
        qreal velocity = 0;
        quint64 timestamp = 0;
        bool tracksGroup = false;
        bool active = false;
        bool committing = false;
    };
    void prepareNoticeSwipe(const QPointF &position, quint64 timestamp);
    bool updateNoticeSwipe(const QPointF &position, quint64 timestamp);
    bool handleHorizontalScroll(const QWheelEvent &event);
    void finishHorizontalScroll(bool allowCommit);
    void finishNoticeSwipe(bool commit);
    CardTransition noticeSwipeTransition(const QString &id) const;
    CardTransition currentNoticeTransition(const QString &id) const;
    void beginInsertions(const QVector<DesktopNotification> &notices);
    CardTransition insertionTransition(const QString &id) const;
    CardTransition noticeTransition(const Row &row) const;
    void finishRemoval();
    bool isRemoving(const Row &row) const;
    qreal transitionOpacity(const Row &row) const;
    QRectF displayRect(const Row &row, bool useWidgetGrid = true) const;
    int cardWidth(int columns) const;
    QRectF collapseButton(const QRectF &header) const;
    qreal noticeHeight(const DesktopNotification &, qreal bodyWidth, bool expanded) const;
    mutable QFont m_noticeLayoutFont;
    mutable QCache<QPair<QString, qreal>, QPair<int, int>> m_noticeHeights{256};
    QCache<QPair<QString, qint64>, QImage> m_noticeIcons{128};
    int m_noticeIconPixels = 0;
    QRectF noticeDetailsButton(const QRectF &) const;
    void toggleNoticeDetails(const QString &id);
    void openNoticeSource(const DesktopNotification &);
    QRectF dismissButton(const QRectF &notice) const;
    QRectF contentRect() const;
    QRectF contentRect(bool hasNotifications) const;
    QRectF widgetContentRect() const;
    QRectF editButton() const;
    struct ClearButton {
        QVariantAnimation motion;
        bool expanded = false;
        bool hovered = false;
        qreal progress = 0;
        void reset();
    };
    QRectF clearButton() const;
    qreal clearLabelWidth(const QString &text) const;
    void updateClearButtonHover(const QString &hitId);
    void setClearButtonHovered(ClearButton &button, bool hovered);
    void setClearButtonExpanded(ClearButton &button, bool expanded, bool pointerTransition);
    void activateClearButton(ClearButton &button);
    struct WidgetCard {
        QString id, name;
        QPointer<DesktopWidget> source;
        int columns = 1;
    };
    NotificationStore *m_store;
    const ApplicationCatalog *m_catalog;
    QPointer<MenuBarWindow> m_menuBar;
    std::function<void(const QString &)> m_action;
    QVector<WidgetCard> m_cards;
    QVector<int> m_shapes;
    QVector<Row> m_rows;
    QVector<DesktopNotification> m_notices;
    QStringList m_groupKeys;
    QHash<QString, QSet<QString>> m_groupMembers;
    QRect panelGeometry(QScreen *target, const QRect &clockAnchor) const;
    QPointer<QScreen> m_targetScreen;
    QRect m_clockAnchor;
    QRect m_openGeometry;
    quint64 m_openSequence = 0;
    bool m_closing = false;
    bool m_clearingAll = false;
    qreal m_presentation = 1;
    qreal m_presentationTarget = 1, m_presentationVelocity = 0;
    qreal m_presentationSlow = 0, m_presentationFast = 0;
    QVector<qreal> m_gesturePresentation;
    QVariantAnimation m_panelMotion, m_buttonFade, m_removal;
    WindowTransitions::FrameGate m_presentationFrame;
    ClearButton m_headerClear, m_footerClear;
    Qt::KeyboardModifiers m_activationModifiers = Qt::NoModifier;
    QString m_dismissTarget;
    QVariantAnimation m_widgetGridMotion;
    WidgetPositions m_widgetGridFrom, m_widgetGridTo;
    qreal m_widgetGridProgress = 1;
    QString m_dragWidget, m_widgetRemoveTarget;
    QPointF m_dragOrigin, m_dragPointer;
    QRectF m_dragStartFrame;
    bool m_draggingWidget = false;
    QHash<QString, qreal> m_dismissOpacity, m_dismissStart;
    struct Insertion {
        int startTime;
    };
    QVariantAnimation m_insertion;
    QHash<QString, Insertion> m_insertions;
    struct Removal {
        CardTransition from;
        CardTransition target;
    };
    QHash<QString, Removal> m_removing;
    NoticeSwipe m_noticeSwipe, m_returningSwipe;
    QVariantAnimation m_noticeSwipeReturn;
    enum class HorizontalScroll { None, Card, Sidebar };
    HorizontalScroll m_horizontalScroll = HorizontalScroll::None;
    QTimer m_horizontalScrollEnd;
    qreal m_horizontalOffset = 0;
    quint64 m_horizontalTime = 0;
    QSet<QString> m_removalRemaining;
    QHash<int, QRectF> m_removalNoticeTargets;
    QRectF m_removalFooterTarget;
    qreal m_removalWidgetTop = 0;
    int m_removalContentHeight = 0;
    qreal m_widgetTop = 0;
    bool m_privateMode = false;
    bool m_showOlderNotifications = false;
    QSet<QString> m_expanded;
    QSet<QString> m_expandedNotices;
    QHash<QString, qreal> m_detailFrom;
    QHash<QString, qreal> m_detailProgress;
    QVariantAnimation m_detailMotion;
    struct GroupTransition {
        qreal slowAmplitude;
        qreal fastAmplitude;
        int startTime;
    };
    QHash<QString, GroupTransition> m_groupTransitions;
    QVariantAnimation m_groupAnimation;
    QTimer m_refresh;
    int m_scroll = 0, m_contentHeight = 0;
};
