#pragma once

#include "finder/WindowsIntegration.h"
#include "notificationstore.h"
#include <QQueue>
#include <optional>
#include <QObject>
#include <QPointer>
class QWidget;
class ApplicationCatalog;
class WindowModel;
class SystemControls;
class DesktopInput;
class DockWindow;
class MenuBarWindow;
class SearchPanel;
class ControlCenter;
class NotificationPanel;
class WindowOverview;
class ShellSurface;
class DesktopWidget;
class QScreen;
class FinderHost;
class DesktopController final : public QObject {
    Q_OBJECT
  public:
    explicit DesktopController(QObject *parent = nullptr, bool registerInput = true);
    ~DesktopController() override;
    void start();
    bool openFinderFolder(const QString &path);
    void revealFinderFile(const QString &path);
    ExplorerWindowActivation prepareExplorerWindow(const ExplorerWindowState &state);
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
    FinderHost *finderHost();
    QScreen *targetScreen() const;
    void apply(const QString &key = {});
    void closePanels(QWidget *except = nullptr);
    void applyWidgets();
    void applyStageScreens();
    void applyDesktopItems();
    void updateNotificationRouting();
    bool allowsBanner(bool system) const;
    void queueNotificationBanner(DesktopNotification notice);
    void presentNextNotificationBanner();
    void editCommand(const QString &command);
    void power(const QString &command);
    FinderHost *m_finder = nullptr;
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
    std::optional<bool> m_desktopIconsBeforeStage;
    QPointer<ShellSurface> m_about, m_toast;
    QQueue<DesktopNotification> m_notificationBanners;
    bool m_relayWindowsBanners = false;
    bool m_started = false, m_applying = false, m_widgetsPending = false;
};

