#pragma once
#include "shellsurface.h"
#include "notificationstore.h"
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantAnimation>
class DesktopWidget;
class MenuBarWindow;
class NotificationPanel final : public ShellSurface {
  public:
    NotificationPanel(NotificationStore *, std::function<void(const QString &)>,
                      MenuBarWindow *menuBar = nullptr);
    void open(QScreen *screen, const QRect &clockAnchor = {});

  protected:
    bool isOutsidePressExempt(const QPoint &) const override;
    void paintOverlay(QPainter &) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void resizeEvent(QResizeEvent *) override;

  private:
    friend class WidgetRegression;
    void rebuild();
    void layoutRows();
    void setGroupExpanded(const QString &appId, bool expanded);
    qreal groupExpansion(const QString &appId, qreal *velocity = nullptr) const;
    void refreshCards();
    enum class RowType { Empty, GroupHeader, Notice, Connection, Status, Widget };
    struct Row {
        RowType type;
        QRectF rect;
        int index = 0;
        qreal contentOpacity = 1;
        bool interactive = true;
        bool groupFront = false;
    };
    void updateRows();
    void updateHitsAndGlass();
    QRectF collapseButton(const QRectF &header) const;
    QRectF dismissButton(const QRectF &notice) const;
    QRectF contentRect() const;
    QRectF editButton() const;
    QRectF clearButton() const;
    struct WidgetCard {
        QString id, name;
        QImage image;
        QPointer<DesktopWidget> source;
    };
    NotificationStore *m_store;
    QPointer<MenuBarWindow> m_menuBar;
    std::function<void(const QString &)> m_action;
    QVector<WidgetCard> m_cards;
    QVector<int> m_shapes;
    QVector<Row> m_rows;
    QVector<DesktopNotification> m_notices;
    QStringList m_groupKeys;
    QHash<QString, QSet<QString>> m_groupMembers;
    QString m_status;
    bool m_privateMode = false;
    QSet<QString> m_expanded;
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
