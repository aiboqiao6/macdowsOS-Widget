#pragma once
#include <QDateTime>
#include <QFutureWatcher>
#include <QImage>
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
    enum PreviewMode { Always = 0, WhenUnlocked = 1, Never = 2 };
    QVector<DesktopNotification> notifications() const;
    bool showsPreviews() const;
    static bool localAlertsMuted();
    static bool openSource(const DesktopNotification &);
    void post(const QString &title, const QString &body, const QString &threadId = {});
    void clear(const QString &id);
    void clearNotifications(const QSet<QString> &ids);
    void clearGroup(const QString &appId);
    void clearAll();
    void connectSystem();
    void refreshSystem();
    void setVisible(bool visible);
    QString systemStatus() const { return m_status; }
    bool connected() const { return m_connected; }
  signals:
    void changed();
    void previewVisibilityChanged();
    void posted(const QString &title, const QString &body);

  private:
    friend class WidgetRegression;
    struct Read {
        QVector<DesktopNotification> items;
        QString error;
        bool allowed = false, complete = false, permissionDenied = false;
    };
    static Read readSystem(QStringList remove = {},
                           const std::shared_ptr<std::atomic_bool>& alive = {});
    void applyRead(const Read &result);
    void save();
    void load();
    void startRead(QStringList remove = {});
    void setSessionUnlocked(bool unlocked);
    void updateEventSubscription();
    std::unique_ptr<QWindow> m_sessionWindow;
    bool m_sessionUnlocked = false;
    QVector<DesktopNotification> m_local, m_system;
    QFutureWatcher<Read> m_reader;
    std::function<Read(QStringList)> m_readBackend;
    std::shared_ptr<std::atomic_bool> m_readAlive = std::make_shared<std::atomic_bool>(true);
    QTimer m_poll, m_systemChanges;
    std::function<void()> m_unsubscribeSystemChanges;
    bool m_visible = false, m_readAgain = false, m_subscriptionAttempted = false;
    QString m_status;
    bool m_connected = false;
    bool m_readPending = false;
    QStringList m_activeRemove, m_remove;
};
