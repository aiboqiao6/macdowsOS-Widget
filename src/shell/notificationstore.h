#pragma once
#include <QDateTime>
#include <QFutureWatcher>
#include <QImage>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <functional>
#include <atomic>
#include <memory>
struct DesktopNotification {
    QString id, appId, app, title, body;
    QDateTime time;
    QImage icon;
    bool system = false;
    QString threadId;
};
class QWindow;

class NotificationStore final : public QObject {
    Q_OBJECT
  public:
    explicit NotificationStore(QObject *parent = nullptr);
    ~NotificationStore() override;
    static constexpr auto previewSetting = "shell/notifications/previews";
    static constexpr auto muteUntilSetting = "shell/notifications/muteUntil";
    static constexpr auto takeOverSetting = "shell/notifications/takeOver";
    static constexpr auto relayBannerSetting = "shell/notifications/relayWindowsBanners";
    enum BannerRelayMode { RelayOff = 0, RelayAlways = 1, RelayWithFinder = 2 };
    static constexpr BannerRelayMode defaultBannerRelayMode = RelayAlways;
    enum PreviewMode { Always = 0, WhenUnlocked = 1, Never = 2 };
    QVector<DesktopNotification> notifications() const;
    bool showsPreviews() const;
    static bool localAlertsMuted();
    static bool openSource(const DesktopNotification &);
    bool activate(const DesktopNotification &notice, QObject *receiver,
                  std::function<void(bool)> completed);
    void post(const QString &title, const QString &body, const QString &threadId = {});
    void clear(const QString &id);
    void clearNotifications(const QSet<QString> &ids);
    void clearGroup(const QString &appId);
    void clearAll();
    void connectSystem();
    void refreshSystem();
    void setVisible(bool visible);
    void setSystemMonitoringEnabled(bool enabled);
    void enableNativeBannerTakeover();
    QString systemStatus() const;
    bool connected() const { return m_connected; }
    bool nativeBannersSuppressed() const;
  signals:
    void changed();
    void previewVisibilityChanged();
    void posted(const QString &title, const QString &body);
    void systemPosted(const DesktopNotification &notice);

  private:
    friend class WidgetRegression;
    class NativeBannerTakeover;
    struct Read {
        QVector<DesktopNotification> items;
        QString error;
        bool allowed = false, complete = false, permissionDenied = false, permissionUnspecified = false;
    };
    static Read readSystem(const QStringList &remove, QHash<QString, QImage> icons,
                           const std::shared_ptr<std::atomic_bool> &alive);
    void applyRead(const Read &result);
    void save();
    void load();
    void startRead(QStringList remove = {});
    void setSessionUnlocked(bool unlocked);
    void updateEventSubscription();
    void updateMonitoring();
    void synchronizeNativeBanners();
    bool monitoring() const { return m_visible || m_monitorSystem; }
    std::unique_ptr<QWindow> m_sessionWindow;
    std::unique_ptr<NativeBannerTakeover> m_nativeBanners;
    std::function<bool(bool)> m_nativeBannerBackend;
    bool m_nativeBannersSuppressed = false;
    bool m_systemReadHealthy = false;
    bool m_sessionUnlocked = false;
    QVector<DesktopNotification> m_local, m_system;
    QFutureWatcher<Read> m_reader;
    std::function<Read(QStringList)> m_readBackend;
    std::shared_ptr<std::atomic_bool> m_readAlive = std::make_shared<std::atomic_bool>(true);
    QTimer m_poll, m_systemChanges, m_nativeBannerLease;
    std::function<void()> m_unsubscribeSystemChanges;
    bool m_visible = false, m_monitorSystem = false;
    bool m_readAgain = false, m_subscriptionAttempted = false;
    QDateTime m_monitoringStarted;
    QHash<QString, QDateTime> m_relayedSystemNotices;
    QFutureWatcher<bool> m_activation;
    QString m_activatingNotice;
    bool m_accessPending = false, m_autoPrompted = false;
    QString m_status;
    bool m_connected = false;
    bool m_readPending = false;
    QStringList m_activeRemove, m_remove;
};
