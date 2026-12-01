#include "notificationstore.h"
#include "app/appsettings.h"
#include "shellpreferences.h"
#include <QApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#pragma comment(lib, "Wtsapi32.lib")
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>
#endif
namespace {
QString historyPath() {
    return QDir(QFileInfo(AppSettings::filePath()).absolutePath())
        .filePath("desktop-notifications.json");
}
#ifdef Q_OS_WIN
class NotificationSessionWindow final : public QWindow {
  public:
    explicit NotificationSessionWindow(std::function<void(bool)> onChange)
        : m_onChange(std::move(onChange)) {
        const auto window = reinterpret_cast<HWND>(winId());
        m_registered = WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION);
        if (m_registered)
            updateSession();
    }

    ~NotificationSessionWindow() override {
        if (m_registered)
            WTSUnRegisterSessionNotification(reinterpret_cast<HWND>(winId()));
    }

  protected:
    bool nativeEvent(const QByteArray &, void *message, qintptr *) override {
        const auto *event = static_cast<const MSG *>(message);
        if (event->message == WM_WTSSESSION_CHANGE) {
            switch (event->wParam) {
            case WTS_SESSION_LOCK:
            case WTS_SESSION_LOGOFF:
            case WTS_CONSOLE_DISCONNECT:
            case WTS_REMOTE_DISCONNECT:
                m_onChange(false);
                break;
            case WTS_SESSION_UNLOCK:
            case WTS_SESSION_LOGON:
            case WTS_CONSOLE_CONNECT:
            case WTS_REMOTE_CONNECT:
                updateSession();
                break;
            }
        }
        return false;
    }

  private:
    void updateSession() {
        LPWSTR buffer = nullptr;
        DWORD bytes = 0;
        bool unlocked = false;
        if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                        WTSSessionInfoEx, &buffer, &bytes)) {
            const auto *info = reinterpret_cast<const WTSINFOEXW *>(buffer);
            unlocked = info && bytes >= sizeof(*info) && info->Level == 1 &&
                info->Data.WTSInfoExLevel1.SessionState == WTSActive &&
                info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_UNLOCK;
            WTSFreeMemory(buffer);
        }
        m_onChange(unlocked);
    }

    std::function<void(bool)> m_onChange;
    bool m_registered = false;
};
#endif
} // namespace
NotificationStore::NotificationStore(QObject *parent) : QObject(parent) {
    m_status = QStringLiteral("尚未连接系统通知");
    load();
    m_poll.setInterval(3000);
    m_poll.setTimerType(Qt::CoarseTimer);
    connect(&m_poll, &QTimer::timeout, this, &NotificationStore::refreshSystem);
    m_systemChanges.setSingleShot(true);
    m_systemChanges.setInterval(35);
    connect(&m_systemChanges, &QTimer::timeout, this, [this] {
        if (!m_visible)
            return;
        if (m_readPending)
            m_readAgain = true;
        else
            refreshSystem();
    });
    connect(&m_reader, &QFutureWatcherBase::finished, this, [this] {
        const auto result = m_reader.result();
        m_activeRemove.clear();
        const QPointer<NotificationStore> owner(this);
        applyRead(result);
        // A changed observer may close the controller and destroy this store.
        if (!owner) return;
        m_readPending = false;
        const bool readAgain = std::exchange(m_readAgain, false) && m_visible;
        if (!m_remove.isEmpty() || readAgain)
            startRead(std::exchange(m_remove, {}));
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == previewSetting) {
                    emit previewVisibilityChanged();
                } else if (key == "shell/notifications/history") {
                    if (!ShellPreferences::instance()->value(key).toBool()) {
                        m_local.clear();
                        save();
                        emit changed();
                    }
                }
            });
#ifdef Q_OS_WIN
    m_sessionWindow = std::make_unique<NotificationSessionWindow>(
        [this](bool unlocked) { setSessionUnlocked(unlocked); });
#endif
}
NotificationStore::~NotificationStore() {
    m_readAlive->store(false, std::memory_order_relaxed);
    m_poll.stop();
    m_visible = false;
    updateEventSubscription();
    m_remove.clear();
    m_reader.disconnect(this);
    // The value-only task can finish independently. Waiting here blocks every
    // window, fade and input event while a system notification API is slow.
}
bool NotificationStore::showsPreviews() const {
    const int mode = ShellPreferences::instance()->value(previewSetting, Always).toInt();
    return mode == Always || (mode == WhenUnlocked && m_sessionUnlocked);
}

bool NotificationStore::localAlertsMuted() {
    return ShellPreferences::instance()->value(muteUntilSetting).toLongLong()
        > QDateTime::currentMSecsSinceEpoch();
}

bool NotificationStore::openSource(const DesktopNotification &notice) {
#ifdef Q_OS_WIN
    if (!notice.system || notice.appId.isEmpty())
        return false;
    IApplicationActivationManager *manager = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                IID_PPV_ARGS(&manager))))
        return false;
    DWORD process = 0;
    const auto appId = notice.appId.toStdWString();
    const HRESULT result = manager->ActivateApplication(appId.c_str(), nullptr, AO_NONE, &process);
    manager->Release();
    return SUCCEEDED(result);
#else
    Q_UNUSED(notice);
    return false;
#endif
}

void NotificationStore::setSessionUnlocked(bool unlocked) {
    const bool wasVisible = showsPreviews();
    m_sessionUnlocked = unlocked;
    if (showsPreviews() != wasVisible)
        emit previewVisibilityChanged();
}

QVector<DesktopNotification> NotificationStore::notifications() const {
    auto list = m_local;
    for (const auto &notice : m_system) {
        const QString systemId = notice.id.mid(7);
        if (!m_activeRemove.contains(systemId) && !m_remove.contains(systemId))
            list.append(notice);
    }
    std::stable_sort(list.begin(), list.end(),
                     [](const auto &a, const auto &b) { return a.time > b.time; });
    return list;
}
void NotificationStore::post(const QString &title, const QString &body, const QString &threadId) {
    auto *p = ShellPreferences::instance();
    if (!p->value("shell/notifications/enabled", true).toBool() || p->value("shell/focus").toBool())
        return;
    m_local.prepend({"local:" + QUuid::createUuid().toString(QUuid::WithoutBraces),
                     "macdowsOS.Desktop", "macdowsOS Desktop", title, body,
                     QDateTime::currentDateTime(), QImage(":/desktop/finder.png"), false, threadId});
    while (m_local.size() > 100)
        m_local.removeLast();
    save();
    const QPointer<NotificationStore> owner(this);
    emit changed();
    if (!owner) return;
    emit posted(title, body);
}
void NotificationStore::save() {
    QJsonArray list;
    if (ShellPreferences::instance()->value("shell/notifications/history", true).toBool())
        for (const auto &n : m_local)
            list.append(QJsonObject{{"id", n.id},
                                    {"title", n.title},
                                    {"body", n.body},
                                    {"threadId", n.threadId},
                                    {"time", n.time.toString(Qt::ISODateWithMs)}});
    QSaveFile file(historyPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
void NotificationStore::load() {
    if (!ShellPreferences::instance()->value("shell/notifications/history", true).toBool())
        return;
    QFile file(historyPath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024)
        return;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const auto o = value.toObject();
        if (m_local.size() >= 100)
            break;
        m_local.append({o["id"].toString(), "macdowsOS.Desktop", "macdowsOS Desktop",
                        o["title"].toString(), o["body"].toString(),
                        QDateTime::fromString(o["time"].toString(), Qt::ISODateWithMs),
                        QImage(":/desktop/finder.png"), false, o["threadId"].toString()});
    }
}
void NotificationStore::clear(const QString &id) {
    for (auto it = m_local.begin(); it != m_local.end();)
        if (it->id == id)
            it = m_local.erase(it);
        else
            ++it;
    if (id.startsWith("system:"))
        startRead({id.mid(7)});
    save();
    emit changed();
}
void NotificationStore::clearGroup(const QString &appId) {
    QSet<QString> ids;
    for (const auto &notice : m_local)
        if (notice.appId == appId)
            ids.insert(notice.id);
    for (const auto &notice : m_system)
        if (notice.appId == appId)
            ids.insert(notice.id);
    clearNotifications(ids);
}

void NotificationStore::clearNotifications(const QSet<QString> &ids) {
    const auto oldSize = m_local.size();
    m_local.removeIf([&ids](const auto &notice) { return ids.contains(notice.id); });
    QStringList remove;
    for (const auto &notice : m_system)
        if (ids.contains(notice.id) && notice.id.startsWith("system:"))
            remove.append(notice.id.mid(7));
    const bool localChanged = m_local.size() != oldSize;
    if (!localChanged && remove.isEmpty()) return;
    if (localChanged) save();
    if (!remove.isEmpty()) startRead(remove);
    emit changed();
}
void NotificationStore::clearAll() {
    QStringList ids;
    for (const auto &n : m_system)
        ids.append(n.id.mid(7));
    m_local.clear();
    save();
    if (!ids.isEmpty())
        startRead(ids);
    emit changed();
}
NotificationStore::Read NotificationStore::readSystem(
    QStringList remove, const std::shared_ptr<std::atomic_bool>& alive) {
    Read result;
    const auto cancelled = [&] {
        return alive && !alive->load(std::memory_order_relaxed);
    };
    if (cancelled()) return result;
#ifdef Q_OS_WIN
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct End {
            ~End() { winrt::uninit_apartment(); }
        } end;
        using namespace winrt::Windows::UI::Notifications;
        using namespace winrt::Windows::UI::Notifications::Management;
        auto listener = UserNotificationListener::Current();
        result.allowed =
            listener.GetAccessStatus() == UserNotificationListenerAccessStatus::Allowed;
        if (!result.allowed) {
            result.permissionDenied = true;
            result.error =
                QStringLiteral("系统通知授权已关闭；请重新连接或打开 Windows 通知中心。");
            return result;
        }
        for (const QString &id : remove) {
            if (cancelled()) return {};
            listener.RemoveNotification(id.toUInt());
        }
        if (cancelled()) return {};
        const auto items = listener.GetNotificationsAsync(NotificationKinds::Toast).get();
        QHash<QString, QImage> icons;
        for (auto item : items) {
            if (cancelled()) return {};
            if (result.items.size() >= 100)
                break;
            DesktopNotification n;
            n.id = "system:" + QString::number(item.Id());
            n.system = true;
            const auto app = item.AppInfo();
            const auto display = app.DisplayInfo();
            n.app = QString::fromWCharArray(display.DisplayName().c_str());
            n.appId = QString::fromWCharArray(app.AppUserModelId().c_str());
            n.time = QDateTime::fromSecsSinceEpoch(winrt::clock::to_time_t(item.CreationTime()));
            auto icon = icons.constFind(n.appId);
            if (icon == icons.cend()) {
                QImage image;
                try {
                    constexpr float logoPixels = 64.f;
                    if (const auto logo = display.GetLogo({logoPixels, logoPixels})) {
                        const auto stream = logo.OpenReadAsync().get();
                        if (stream.Size() > 0 && stream.Size() <= 1024 * 1024) {
                            winrt::Windows::Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
                            const auto size = reader.LoadAsync(uint32_t(stream.Size())).get();
                            QByteArray bytes(int(size), Qt::Uninitialized);
                            auto *data = reinterpret_cast<uint8_t*>(bytes.data());
                            reader.ReadBytes(winrt::array_view<uint8_t>(data, data + size));
                            image = QImage::fromData(bytes);
                        }
                    }
                } catch (const winrt::hresult_error &) {
                    // Desktop senders may publish a toast without an accessible app logo.
                }
                icon = icons.insert(n.appId, image.isNull() ? QImage(":/desktop/application.png") : image);
            }
            n.icon = *icon;
            auto binding =
                item.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric());
            if (binding) {
                QStringList text;
                for (auto element : binding.GetTextElements())
                    text.append(QString::fromWCharArray(element.Text().c_str()));
                if (!text.isEmpty())
                    n.title = text.takeFirst();
                n.body = text.join('\n');
            }
            result.items.append(std::move(n));
        }
        result.complete = true;
    } catch (const winrt::hresult_error &e) {
        result.error = QString::fromWCharArray(e.message().c_str());
    }
#else
    result.error = QStringLiteral("此平台不支持 Windows 通知监听");
#endif
    return result;
}
void NotificationStore::applyRead(const Read &result) {
    const bool wasConnected = m_connected;
    if (result.complete) {
        m_system = result.items;
        m_connected = result.allowed;
    } else if (result.permissionDenied) {
        m_system.clear();
        m_connected = false;
    }
    const QString status = result.error.isEmpty() ? (result.allowed ? QStringLiteral("已连接 Windows 通知")
                                                        : QStringLiteral("未获得系统通知权限"))
                                      : result.error;
    if (m_connected != wasConnected)
        updateEventSubscription();
    if (result.complete || m_connected != wasConnected || m_status != status) {
        m_status = status;
        emit changed();
    }
}
void NotificationStore::startRead(QStringList remove) {
    remove.removeDuplicates();
    if (m_readPending) {
        remove.removeIf([this](const QString &id) {
            return m_activeRemove.contains(id) || m_remove.contains(id);
        });
        m_remove.append(remove);
        return;
    }
    m_readPending = true;
    m_activeRemove = remove;
    const auto backend = m_readBackend;
    const auto alive = m_readAlive;
    m_reader.setFuture(QtConcurrent::run([remove, backend, alive] {
        if (!alive->load(std::memory_order_relaxed)) return Read{};
        return backend ? backend(remove) : readSystem(remove, alive);
    }));
}
void NotificationStore::refreshSystem() {
    startRead();
}
void NotificationStore::updateEventSubscription() {
#ifdef Q_OS_WIN
    if (!m_visible || !m_connected || m_readBackend) {
        if (auto unsubscribe = std::exchange(m_unsubscribeSystemChanges, {}))
            unsubscribe();
        m_subscriptionAttempted = false;
        m_systemChanges.stop();
        m_readAgain = false;
        return;
    }
    if (std::exchange(m_subscriptionAttempted, true))
        return;

    using namespace winrt::Windows::UI::Notifications::Management;
    using Handler = winrt::Windows::Foundation::TypedEventHandler<UserNotificationListener,
        winrt::Windows::UI::Notifications::UserNotificationChangedEventArgs>;

    // Access to notification snapshots does not imply that event registration is
    // available. Check the ABI results before C++/WinRT can turn them into throws.
    const auto factory = winrt::try_get_activation_factory<UserNotificationListener,
        IUserNotificationListenerStatics>();
    if (!factory)
        return;
    IUserNotificationListener listener{nullptr};
    const auto statics = reinterpret_cast<winrt::impl::abi_t<IUserNotificationListenerStatics> *>(
        winrt::get_abi(factory));
    if (FAILED(statics->get_Current(winrt::put_abi(listener))) || !listener)
        return;
    const auto abi = reinterpret_cast<winrt::impl::abi_t<IUserNotificationListener> *>(
        winrt::get_abi(listener));
    const QPointer<NotificationStore> guard(this);
    const Handler handler([guard](const auto &, const auto &) {
        if (auto *application = QCoreApplication::instance())
            QMetaObject::invokeMethod(application, [guard] {
                if (guard && guard->m_visible && guard->m_unsubscribeSystemChanges
                    && !guard->m_systemChanges.isActive())
                    guard->m_systemChanges.start();
            }, Qt::QueuedConnection);
    });
    winrt::event_token token{};
    const HRESULT result = abi->add_NotificationChanged(winrt::get_abi(handler), &token);
    if (FAILED(result)) {
        qDebug("Windows notification event registration failed (HRESULT 0x%08lx)",
               static_cast<unsigned long>(result));
        return;
    }
    m_unsubscribeSystemChanges = [listener, abi, token] {
        abi->remove_NotificationChanged(token);
    };
#endif
}
void NotificationStore::setVisible(bool visible) {
    m_visible = visible;
    updateEventSubscription();
    if (visible) {
        refreshSystem();
        m_poll.start();
    } else
        m_poll.stop();
}
void NotificationStore::connectSystem() {
#ifdef Q_OS_WIN
    try {
        using namespace winrt::Windows::UI::Notifications::Management;
        auto listener = UserNotificationListener::Current();
        auto operation = listener.RequestAccessAsync();
        QPointer<NotificationStore> guard(this);
        operation.Completed([guard](const auto &op,
                                    winrt::Windows::Foundation::AsyncStatus status) {
            bool allowed = false;
            QString error;
            try {
                if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
                    allowed = op.GetResults() == UserNotificationListenerAccessStatus::Allowed;
            } catch (const winrt::hresult_error &e) {
                error = QString::fromWCharArray(e.message().c_str());
            }
            QMetaObject::invokeMethod(
                qApp,
                [guard, allowed, error] {
                    if (!guard)
                        return;
                    guard->m_connected = allowed;
                    guard->updateEventSubscription();
                    guard->m_status = allowed           ? QStringLiteral("系统通知已授权")
                                      : error.isEmpty() ? QStringLiteral("系统通知权限未授予")
                                                        : error;
                    if (allowed)
                        guard->refreshSystem();
                    emit guard->changed();
                },
                Qt::QueuedConnection);
        });
    } catch (const winrt::hresult_error &e) {
        m_status = QString::fromWCharArray(e.message().c_str());
        emit changed();
    }
#endif
}
