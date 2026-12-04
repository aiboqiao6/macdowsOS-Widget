#pragma once
#include "shellsurface.h"
#include "applicationmenu.h"
#include "notificationarea.h"
#include <QFutureWatcher>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <optional>
class ApplicationCatalog;
class WindowModel;
class SystemControls;
class LiquidGlassMenu;
class QDragEnterEvent;
class QDropEvent;
class QQuickWindow;
class MenuBarWindow final : public ShellSurface {
    Q_OBJECT
  public:
    MenuBarWindow(ApplicationCatalog *, WindowModel *, SystemControls *,
                  std::function<void(const QString &)>);
    ~MenuBarWindow() override;
    void applyPreferences();
    QRect anchorFor(const QString &id) const;
    void showMenu(const QString &name, const QPoint &point);
    QScreen *targetScreen() const;
    bool isItemAt(const QString &id, const QPoint &globalPoint) const;
    bool opensControlAt(const QPoint &globalPoint) const;
    void setControlPanelOpen(bool open, const QString &item = {});

  signals:
    void controlAnchorChanged();

  protected:
    bool event(QEvent *) override;
    void paintOverlay(QPainter &) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void moveEvent(QMoveEvent *) override;
    void changeEvent(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;

  private:
    void presentMenu(const QString &name, const QPoint &point, const QVariantMap &updatedFinderContext);
    QVariantMap finderMenuContext(QQuickWindow *owner, const QString &name) const;
    void loadFinderMenuDetails(const QString &name, const QString &path, const QPointer<QQuickWindow> &owner,
                               const std::function<void(const QString &)> &dispatch);
    friend class WidgetRegression;
    void rebuild();
    void refreshTray();
    void refreshApplicationMenu();
    void clearTrayPress();
    void advanceTrayPage(int delta);
    const NotificationAreaIcon *trayIconAt(const QPointF &point) const;
    void sendTrayEvent(const NotificationAreaIcon &icon, NotificationArea::Event event, const QPoint &point);
    void releaseWorkArea();
    void reserveWorkArea(bool force = false);
    void scheduleClock();
    enum class EdgeDwell { None, Reveal, Hide };
    void checkHidden(EdgeDwell elapsed = EdgeDwell::None);
    void updateRevealTarget(bool hide, bool pointerInRevealArea, int hideDwellMs,
                            EdgeDwell elapsed = EdgeDwell::None);
    static int hideDwellMs(const QRectF &barFrame, qreal pointerY);
    static bool hidePolicy(int policy, const QRect &window, const QRect &display,
                           const QString &windowDisplay, const QString &targetDisplay);
    void animateHidden(bool hidden);
    QPoint revealPosition() const;
    int textSize() const;
    void updateBackground();
    void updateControlAnchor();
    ApplicationCatalog *m_apps;
    WindowModel *m_windows;
    SystemControls *m_system;
    std::function<void(const QString &)> m_action;
    QTimer m_clock, m_edge, m_edgeDwell, m_trayPoll, m_wifiScan;
    size_t m_wifiScanFrame = 0;
    EdgeDwell m_pendingDwell = EdgeDwell::None;
    QFutureWatcher<QList<NotificationAreaIcon>> m_trayScan;
    QTimer m_applicationMenuPoll;
    QFutureWatcher<QList<ApplicationMenu::Item>> m_applicationMenuScan;
    QList<ApplicationMenu::Item> m_applicationMenu;
    QHash<QString, ApplicationMenu::Item> m_applicationMenuHits;
    quintptr m_applicationMenuWindow = 0, m_applicationMenuQueryWindow = 0;
    quint32 m_applicationMenuProcess = 0, m_applicationMenuQueryProcess = 0;
    quint64 m_applicationMenuRevision = 0;
    bool m_applicationMenuScanning = false;
    QList<NotificationAreaIcon> m_trayIcons;
    QString m_trayPressed;
    Qt::MouseButton m_trayPressedButton = Qt::NoButton;
    qsizetype m_trayPage = 0, m_trayPageCount = 1;
    QVariantAnimation m_reveal;
    qreal m_hiddenProgress = 0;
    QString m_time, m_application, m_openMenu, m_controlItem;
    QHash<QString, QRectF> m_items;
    LiquidGlassMenu *m_menu = nullptr;
    QPointer<QQuickWindow> m_finderMenuWindow;
    QVariantMap m_finderMenuContext;
    QTimer m_finderMenuRefresh;
    quint64 m_menuTrackingRevision = 0;
    QPoint m_menuPointer;
    bool m_menuMotionQueued = false;
    bool m_menuPressHandled = false;
    std::optional<quint64> m_popupTitlePress;
    quintptr m_menuOwner = 0;
    quint32 m_menuOwnerProcess = 0;
    bool m_registered = false, m_applying = false, m_hidden = false;
    bool m_controlPanelOpen = false;
    QRect m_rest, m_reservedMonitor, m_reservedNative, m_controlAnchor;
    QPointer<QScreen> m_targetScreen;
    int m_reservedHeight = 0;
};
