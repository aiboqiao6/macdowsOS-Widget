#pragma once

#include "shell/notifications/notificationstore.h"
#include <QQueue>
#include <optional>
#include <QObject>
#include <QPointer>
#include <QTimer>
class QWidget;
class ApplicationCatalog;
class WindowModel;
class SystemControls;
class DesktopInput;
class DesktopItems;
class DockWindow;
class MenuBarWindow;
class SearchPanel;
class ControlCenter;
class NotificationPanel;
class WindowOverview;
class ShellSurface;
class DesktopWidget;
class QScreen;
class DesktopController final : public QObject {
    Q_OBJECT
  public:
    explicit DesktopController(QObject *parent = nullptr, bool registerInput = true);
    ~DesktopController() override;
    void start();
    bool openFinderFolder(const QString &path);
    void revealFinderFile(const QString &path);
    Q_INVOKABLE void dispatch(const QString &action);
    ApplicationCatalog *applications() const { return m_apps; }
    WindowModel *windows() const { return m_windows; }
    SystemControls *system() const { return m_system; }
    NotificationStore *notifications() const { return m_notices; }
    DockWindow *dock() const { return m_dock; }
    MenuBarWindow *menuBar() const { return m_bar; }

  protected:
    bool eventFilter(QObject *, QEvent *) override;

  private:
    QScreen *targetScreen() const;
    void apply(const QString &key = {});
    void closePanels(QWidget *except = nullptr);
    void applyWidgets();
    void applyStageScreens(bool enabled);
    void applyDesktopItems();
    void updateNotificationRouting();
    bool allowsBanner(bool system) const;
    void queueNotificationBanner(DesktopNotification notice);
    void presentNextNotificationBanner();
    void editCommand(const QString &command);
    void power(const QString &command);
    ApplicationCatalog *m_apps;
    WindowModel *m_windows;
    SystemControls *m_system;
    NotificationStore *m_notices;
    DesktopInput *m_input = nullptr;
    DockWindow *m_dock;
    MenuBarWindow *m_bar;
    SearchPanel *m_search = nullptr;
    ControlCenter *m_control = nullptr;
    NotificationPanel *m_notificationPanel = nullptr;
    WindowOverview *m_overview = nullptr;
    QHash<QScreen *, WindowOverview *> m_stageStrips;
    DesktopItems* m_desktopItems = nullptr;
    std::optional<bool> m_nativeDesktopIconsBeforeOverride;
    QPointer<ShellSurface> m_about, m_toast;
    QQueue<DesktopNotification> m_notificationBanners;
    bool m_relayWindowsBanners = false;
    bool m_started = false, m_applying = false, m_widgetsPending = false, m_desktopLayoutPending = false;
};

