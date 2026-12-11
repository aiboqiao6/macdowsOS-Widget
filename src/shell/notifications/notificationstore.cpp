#include "notificationstore.h"
#include "shell/search/applicationcatalog.h"
#include <algorithm>
#include "app/appsettings.h"
#include "shell/settings/shellpreferences.h"
#include <QApplication>
#include <QFile>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSettings>
#include <optional>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTimeZone>
#include <QUuid>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <appmodel.h>
#include <propkey.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>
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
// INotificationController's notification-centre vtable through ActivateNotification.
struct NOC_ITEM_ACTIVATION_DATA;
struct NOC_GROUP_ITEM_PAIR;
struct INotificationControllerDataSink;
struct INotificationControllerToastSink;
struct INotificationControllerToastFilterSink;
struct INotificationControllerBadgeSink;
struct __declspec(uuid("2537d644-8c2f-4449-b8b6-10928822630c")) WindowsNotificationController : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SaveNotificationDraft(PCWSTR, PCWSTR, const NOC_ITEM_ACTIVATION_DATA *) = 0;
    virtual HRESULT STDMETHODCALLTYPE RegisterDataSink(INotificationControllerDataSink *, ULONG *, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE RegisterToastSink(INotificationControllerToastSink *, ULONG *, ULONG, PCWSTR, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE RegisterToastFilterSink(INotificationControllerToastFilterSink *, ULONG *) = 0;
    virtual HRESULT STDMETHODCALLTYPE RegisterBadgeSink(INotificationControllerBadgeSink *, ULONG *, ULONG, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnregisterSink(ULONG) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetNocenterStatus(int) = 0;
    virtual HRESULT STDMETHODCALLTYPE ToastReportStatus(PCWSTR, PCWSTR, int) = 0;
    virtual HRESULT STDMETHODCALLTYPE DeleteNotifications(const NOC_GROUP_ITEM_PAIR *, ULONG) = 0;
    virtual HRESULT STDMETHODCALLTYPE ActivateNotificationGroup(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ActivateNotification(PCWSTR, PCWSTR, const NOC_ITEM_ACTIVATION_DATA *) = 0;
};

bool activateWindowsNotice(const QString &appId, const QString &itemId) {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
        return false;
    const auto uninitialize = qScopeGuard([apartment] {
        if (SUCCEEDED(apartment))
            CoUninitialize();
    });
    constexpr CLSID controllerClass{0x1ffe4ffd, 0x25b1, 0x40b1, {0xa1, 0xea, 0xef, 0x63, 0x33, 0x53, 0xbb, 0x4e}};
    Microsoft::WRL::ComPtr<WindowsNotificationController> controller;
    if (FAILED(CoCreateInstance(controllerClass, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&controller))))
        return false;
    // A null activation override runs the payload's default body action in Windows.
    return SUCCEEDED(controller->ActivateNotification(reinterpret_cast<PCWSTR>(appId.utf16()),
        reinterpret_cast<PCWSTR>(itemId.utf16()), nullptr));
}

// Retained to restore settings left by earlier builds.
struct __declspec(uuid("443b1739-3779-4aba-953b-9e4ff84dd4b6")) WindowsNotificationSettings : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetSettingsForAumid(PCWSTR appId, IUnknown **settings) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGlobalSetting(int setting, BOOL *enabled) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetGlobalSetting(int setting, BOOL enabled, int source) = 0;
};

class WindowsBannerSettings final {
  public:
    WindowsBannerSettings() {
        if (SUCCEEDED(m_apartment) || m_apartment == RPC_E_CHANGED_MODE)
            CoCreateInstance(settingsClass, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&m_settings));
    }
    ~WindowsBannerSettings() {
        m_settings.Reset();
        if (SUCCEEDED(m_apartment))
            CoUninitialize();
    }

    std::optional<bool> enabled(int setting) const {
        BOOL value = FALSE;
        if (!m_settings || FAILED(m_settings->GetGlobalSetting(setting, &value)))
            return std::nullopt;
        return value != FALSE;
    }

    bool setEnabled(bool enabled, int setting) const {
        constexpr int settingsSource = 1;
        return m_settings && SUCCEEDED(m_settings->SetGlobalSetting(setting, enabled, settingsSource))
            && this->enabled(setting) == enabled;
    }

  private:
    static constexpr CLSID settingsClass{0xd18705be, 0xfc2f, 0x44c8, {0xae, 0xff, 0x1c, 0xd4, 0x9a, 0xea, 0x8f, 0xc1}};
    const HRESULT m_apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Microsoft::WRL::ComPtr<WindowsNotificationSettings> m_settings;
};

// The system's selected Do Not Disturb profile. The legacy global Toast
// preference can read back disabled while Windows still presents banners.
struct __declspec(uuid("6bff4732-81ec-4ffb-ae67-b6c1bc29631f")) WindowsQuietHoursSettings : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetSelectedProfile(PWSTR *profile) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetSelectedProfile(PCWSTR profile) = 0;
};

class WindowsQuietHours final {
  public:
    WindowsQuietHours() {
        if (SUCCEEDED(m_apartment) || m_apartment == RPC_E_CHANGED_MODE)
            CoCreateInstance(settingsClass, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&m_settings));
    }

    ~WindowsQuietHours() {
        m_settings.Reset();
        if (SUCCEEDED(m_apartment))
            CoUninitialize();
    }

    QString selectedProfile() const {
        if (!m_settings)
            return {};
        PWSTR profile = nullptr;
        const HRESULT result = m_settings->GetSelectedProfile(&profile);
        const auto value = SUCCEEDED(result) && profile ? QString::fromWCharArray(profile) : QString{};
        CoTaskMemFree(profile);
        return value;
    }

    bool selectProfile(const QString &profile) const {
        return m_settings && SUCCEEDED(m_settings->SetSelectedProfile(qUtf16Printable(profile)))
            && selectedProfile() == profile;
    }

  private:
    static constexpr CLSID settingsClass{0xf53321fa, 0x34f8, 0x4b7f, {0xb9, 0xa3, 0x36, 0x18, 0x77, 0xcb, 0x94, 0xcf}};
    const HRESULT m_apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Microsoft::WRL::ComPtr<WindowsQuietHoursSettings> m_settings;
};

void restoreLegacyBannerSettings(QSettings &journal) {
    constexpr auto toastKey = "restoreWindowsBanners";
    constexpr auto hmdKey = "restoreWindowsToastFilter";
    if (!journal.value(toastKey).toBool() && !journal.value(hmdKey).toBool())
        return;

    const WindowsBannerSettings legacy;
    if (journal.value(toastKey).toBool() && (legacy.enabled(7) == true || legacy.setEnabled(true, 7)))
        journal.remove(toastKey);
    if (journal.value(hmdKey).toBool() && (legacy.enabled(10) == true || legacy.setEnabled(true, 10)))
        journal.remove(hmdKey);
    journal.sync();
}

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

class NotificationStore::NativeBannerTakeover {
  public:
    ~NativeBannerTakeover() {
        synchronize(false);
    }

    bool active() const { return m_active; }

    void synchronize(bool suppress) {
        if (m_retry.isValid() && m_requested == suppress && m_retry.elapsed() < 5000)
            return;
        m_requested = suppress;
        if (suppress)
            m_retry.start();
        else
            m_retry.invalidate();
        m_active = false;
#ifdef Q_OS_WIN
        const auto path = QDir(QFileInfo(AppSettings::filePath()).absolutePath())
            .filePath(QStringLiteral("windows-notification-presentation.ini"));
        QSettings journal(path, QSettings::IniFormat);
        restoreLegacyBannerSettings(journal);
        constexpr auto restoreKey = "previousQuietHoursProfile";
        const auto previous = journal.value(restoreKey).toString();
        if (!suppress && previous.isEmpty())
            return;

        const WindowsQuietHours settings;
        const auto selected = settings.selectedProfile();
        if (selected.isEmpty()) {
            qWarning("Could not read the Windows Do Not Disturb profile");
            return;
        }

        const auto takeoverProfile = QStringLiteral("Microsoft.QuietHoursProfile.AlarmsOnly");
        if (!suppress) {
            // Restore only a profile we still own. Windows Settings may have
            // selected another profile while the application was running.
            if (selected == takeoverProfile && !settings.selectProfile(previous)) {
                qWarning("Could not restore the Windows Do Not Disturb profile");
                return;
            }
            journal.remove(restoreKey);
            journal.sync();
            return;
        }

        if (selected == takeoverProfile) {
            m_active = true;
            return;
        }

        // Record the previous selection before changing it, including after
        // the user changes Windows Settings during a running session.
        journal.setValue(restoreKey, selected);
        journal.sync();
        if (journal.status() != QSettings::NoError) {
            qWarning("Could not save the Windows Do Not Disturb profile");
            return;
        }
        m_active = settings.selectProfile(takeoverProfile);
        if (!m_active)
            qWarning("Could not apply the Windows Do Not Disturb profile");
#endif
    }

  private:
    QElapsedTimer m_retry;
    std::optional<bool> m_requested;
    bool m_active = false;
};

NotificationStore::NotificationStore(QObject *parent) : QObject(parent) {
    m_status = QStringLiteral("尚未连接系统通知");
    load();
    // Release the system setting if a listener read stalls while routing is active.
    m_nativeBannerLease.setSingleShot(true);
    m_nativeBannerLease.setInterval(15000);
    connect(&m_nativeBannerLease, &QTimer::timeout, this, [this] {
        m_systemReadHealthy = false;
        synchronizeNativeBanners();
        emit changed();
    });
    m_poll.setTimerType(Qt::CoarseTimer);
    connect(&m_poll, &QTimer::timeout, this, &NotificationStore::refreshSystem);
    m_systemChanges.setSingleShot(true);
    m_systemChanges.setInterval(35);
    connect(&m_systemChanges, &QTimer::timeout, this, [this] {
        if (!monitoring())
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
        const bool readAgain = std::exchange(m_readAgain, false) && monitoring();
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
    m_visible = m_monitorSystem = false;
    synchronizeNativeBanners();
    updateEventSubscription();
    m_remove.clear();
    m_reader.disconnect(this);
    // The value-only task can finish independently. Waiting here blocks every
    // window, fade and input event while a system notification API is slow.
}
void NotificationStore::enableNativeBannerTakeover() {
#ifdef Q_OS_WIN
    if (!m_nativeBanners && !m_nativeBannerBackend) {
        m_nativeBanners = std::make_unique<NativeBannerTakeover>();
    }
#endif
    synchronizeNativeBanners();
}

void NotificationStore::synchronizeNativeBanners() {
    const bool suppress = m_monitorSystem && m_connected && m_systemReadHealthy;
    const bool wasSuppressed = m_nativeBannersSuppressed;
    const auto transitionTime = QDateTime::currentDateTimeUtc();
    if (m_nativeBannerBackend) {
        m_nativeBannersSuppressed = m_nativeBannerBackend(suppress);
    } else if (m_nativeBanners) {
        m_nativeBanners->synchronize(suppress);
        m_nativeBannersSuppressed = m_nativeBanners->active();
    }
    if (m_nativeBannersSuppressed && !wasSuppressed) {
        // Notices from before suppression could already have shown a Windows banner.
        m_monitoringStarted = transitionTime;
        m_relayedSystemNotices.clear();
        m_nativeBannerLease.start();
    } else if (!m_nativeBannersSuppressed) {
        m_nativeBannerLease.stop();
    }
}

bool NotificationStore::nativeBannersSuppressed() const {
    return m_monitorSystem && m_connected && m_nativeBannersSuppressed;
}

QString NotificationStore::systemStatus() const {
    if ((!m_nativeBanners && !m_nativeBannerBackend) || !m_monitorSystem || !m_connected)
        return m_status;
    return m_status + (m_nativeBannersSuppressed ? QStringLiteral(" · 由 macdowsOS 显示横幅")
                                                 : QStringLiteral(" · 原生横幅抑制未启用"));
}

bool NotificationStore::showsPreviews() const {
    const int mode = ShellPreferences::instance()->value(previewSetting, Always).toInt();
    return mode == Always || (mode == WhenUnlocked && m_sessionUnlocked);
}

bool NotificationStore::localAlertsMuted() {
    return ShellPreferences::instance()->value(muteUntilSetting).toLongLong()
        > QDateTime::currentMSecsSinceEpoch();
}

#ifdef Q_OS_WIN
namespace {
std::optional<bool> activateNotificationWindow(const QString &appId, const QString &imagePath = {}) {
    struct Match {
        const QString &appId;
        const QString &imagePath;
        HWND window = nullptr;
    } match{appId, imagePath};
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL {
        auto &match = *reinterpret_cast<Match *>(parameter);
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)
            || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
            return TRUE;

        if (match.imagePath.isEmpty()) {
            Microsoft::WRL::ComPtr<IPropertyStore> properties;
            if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&properties)))) {
                PROPVARIANT value{};
                const bool matches = SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &value))
                    && value.vt == VT_LPWSTR && value.pwszVal && match.appId.compare(
                        QString::fromWCharArray(value.pwszVal), Qt::CaseInsensitive) == 0;
                const bool hasExplicitId = value.vt == VT_LPWSTR && value.pwszVal && *value.pwszVal;
                PropVariantClear(&value);
                if (matches) {
                    match.window = window;
                    return FALSE;
                }
                if (hasExplicitId)
                    return TRUE;
            }
        }

        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (!pid || pid == GetCurrentProcessId())
            return TRUE;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process)
            return TRUE;
        const auto close = qScopeGuard([process] { CloseHandle(process); });

        if (match.imagePath.isEmpty()) {
            wchar_t identity[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
            UINT32 length = DWORD(std::size(identity));
            if (GetApplicationUserModelId(process, &length, identity) != ERROR_SUCCESS
                || match.appId.compare(QString::fromWCharArray(identity), Qt::CaseInsensitive) != 0)
                return TRUE;
        } else {
            wchar_t path[32768];
            DWORD length = DWORD(std::size(path));
            if (!QueryFullProcessImageNameW(process, 0, path, &length)
                || match.imagePath.compare(QDir::fromNativeSeparators(QString::fromWCharArray(path, length)),
                                           Qt::CaseInsensitive) != 0)
                return TRUE;
        }

        match.window = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&match));
    if (!match.window)
        return std::nullopt;
    if (IsIconic(match.window))
        ShowWindowAsync(match.window, SW_RESTORE);
    return GetForegroundWindow() == match.window || SetForegroundWindow(match.window) != FALSE;
}
}
#endif

bool NotificationStore::activate(const DesktopNotification &notice, QObject *receiver,
                                 std::function<void(bool)> completed) {
#ifdef Q_OS_WIN
    if (!receiver || !notice.system || !notice.id.startsWith(QLatin1String("system:"))
        || notice.appId.isEmpty() || notice.appId.contains(QChar::Null))
        return false;
    const QString itemId = notice.id.mid(7);
    bool numeric = false;
    const uint rawId = itemId.toUInt(&numeric);
    if (!numeric || itemId != QString::number(rawId))
        return false;
    if (!m_activatingNotice.isEmpty())
        return m_activatingNotice == notice.id;

    m_activatingNotice = notice.id;
    connect(&m_activation, &QFutureWatcher<bool>::finished, this,
            [this, target = QPointer(receiver), completed = std::move(completed)] {
                const bool success = m_activation.result();
                m_activatingNotice.clear();
                if (target && completed)
                    completed(success);
            }, Qt::SingleShotConnection);
    m_activation.setFuture(QtConcurrent::run([appId = notice.appId, itemId] {
        return activateWindowsNotice(appId, itemId);
    }));
    return true;
#else
    Q_UNUSED(notice);
    Q_UNUSED(receiver);
    Q_UNUSED(completed);
    return false;
#endif
}

bool NotificationStore::openSource(const DesktopNotification &notice) {
#ifdef Q_OS_WIN
    if (!notice.system || notice.appId.isEmpty() || notice.appId.contains(QChar::Null))
        return false;

    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
        return false;
    const auto uninitialize = qScopeGuard([apartment] {
        if (SUCCEEDED(apartment))
            CoUninitialize();
    });
    const QString identity = QDir::fromNativeSeparators(notice.appId);
    const int separator = identity.indexOf(QLatin1Char('/'));
    if (separator < 0 && !identity.contains(QLatin1Char(':'))) {
        if (const auto activated = activateNotificationWindow(identity))
            return *activated;
        const auto appId = identity.toStdWString();
        Microsoft::WRL::ComPtr<IApplicationActivationManager> manager;
        DWORD process = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
                                      IID_PPV_ARGS(&manager)))
            && SUCCEEDED(manager->ActivateApplication(appId.c_str(), nullptr, AO_NONE, &process)))
            return true;

        Microsoft::WRL::ComPtr<IShellItem> app;
        PIDLIST_ABSOLUTE item = nullptr;
        if (FAILED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, appId.c_str(), IID_PPV_ARGS(&app)))
            || FAILED(SHGetIDListFromObject(app.Get(), &item)))
            return false;
        const auto freeItem = qScopeGuard([item] { CoTaskMemFree(item); });
        SHELLEXECUTEINFOW execute{};
        execute.cbSize = sizeof(execute);
        execute.fMask = SEE_MASK_IDLIST | SEE_MASK_FLAG_NO_UI;
        execute.lpVerb = L"open";
        execute.lpIDList = item;
        execute.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&execute) != FALSE;
    }

    // Older Win32 senders can use a known-folder GUID plus a relative executable
    // path as their identity, for example the built-in Windows PowerShell sender.
    if (separator < 0 || !identity.startsWith(QLatin1Char('{'))
        || identity[separator - 1] != QLatin1Char('}'))
        return false;
    const GUID knownFolder = QUuid(identity.left(separator));
    if (knownFolder != FOLDERID_System && knownFolder != FOLDERID_SystemX86
        && knownFolder != FOLDERID_Windows && knownFolder != FOLDERID_ProgramFiles
        && knownFolder != FOLDERID_ProgramFilesX86 && knownFolder != FOLDERID_ProgramFilesX64)
        return false;
    const QString relative = QDir::cleanPath(identity.mid(separator + 1));
    if (relative.startsWith(QStringLiteral("../")) || relative.contains(QLatin1Char(':'))
        || QDir::isAbsolutePath(relative) || !relative.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
        return false;
    PWSTR folder = nullptr;
    const HRESULT folderResult = SHGetKnownFolderPath(knownFolder, KF_FLAG_DEFAULT, nullptr, &folder);
    const auto freeFolder = qScopeGuard([folder] { CoTaskMemFree(folder); });
    if (FAILED(folderResult) || !folder)
        return false;
    const QString path = QDir::cleanPath(QDir(QString::fromWCharArray(folder)).filePath(relative));
    return activateNotificationWindow(identity, path).value_or(false);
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
    const QStringList &remove, QHash<QString, QImage> icons,
    const std::shared_ptr<std::atomic_bool> &alive) {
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
        const auto access = listener.GetAccessStatus();
        result.allowed = access == UserNotificationListenerAccessStatus::Allowed;
        if (!result.allowed) {
            result.permissionDenied = true;
            result.permissionUnspecified = access == UserNotificationListenerAccessStatus::Unspecified;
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
        QVector<std::pair<QDateTime, winrt::Windows::UI::Notifications::UserNotification>> recent;
        for (const auto &item : items) {
            if (cancelled()) return {};
            try {
                const auto created = winrt::clock::to_sys(item.CreationTime()).time_since_epoch();
                recent.append({QDateTime::fromMSecsSinceEpoch(
                    std::chrono::duration_cast<std::chrono::milliseconds>(created).count(), QTimeZone::UTC), item});
            } catch (const winrt::hresult_error &) {
                // The notification may be removed while its metadata is read.
            }
        }
        std::stable_sort(recent.begin(), recent.end(), [](const auto &left, const auto &right) {
            return left.first > right.first;
        });
        for (const auto &[created, item] : recent) {
            if (cancelled()) return {};
            if (result.items.size() >= 100)
                break;
            try {
                DesktopNotification notice;
                notice.id = "system:" + QString::number(item.Id());
                notice.system = true;
                notice.time = created;
                const auto app = item.AppInfo();
                const auto display = app.DisplayInfo();
                notice.app = QString::fromWCharArray(display.DisplayName().c_str());
                notice.appId = QString::fromWCharArray(app.AppUserModelId().c_str());
                auto icon = icons.constFind(notice.appId);
                if (icon == icons.cend()) {
                    QImage image;
                    try {
                        constexpr float logoPixels = 128.f;
                        if (const auto logo = display.GetLogo({logoPixels, logoPixels})) {
                            const auto stream = logo.OpenReadAsync().get();
                            if (stream.Size() > 0 && stream.Size() <= 1024 * 1024) {
                                winrt::Windows::Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
                                const auto size = reader.LoadAsync(uint32_t(stream.Size())).get();
                                QByteArray bytes(int(size), Qt::Uninitialized);
                                auto *data = reinterpret_cast<uint8_t *>(bytes.data());
                                reader.ReadBytes(winrt::array_view<uint8_t>(data, data + size));
                                image = QImage::fromData(bytes);
                            }
                        }
                    } catch (const winrt::hresult_error &) {
                        // Some desktop senders have no accessible logo.
                    }
                    if (ApplicationCatalog::isApplicationPlaceholder(image))
                        image = ApplicationCatalog::systemApplicationIcon(notice.appId);
                    icon = icons.insert(notice.appId, std::move(image));
                }
                notice.icon = *icon;
                if (const auto binding = item.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric())) {
                    QStringList text;
                    for (const auto &element : binding.GetTextElements())
                        text.append(QString::fromWCharArray(element.Text().c_str()));
                    if (!text.isEmpty())
                        notice.title = text.takeFirst();
                    notice.body = text.join('\n');
                }
                result.items.append(std::move(notice));
            } catch (const winrt::hresult_error &) {
                // A sender can disappear while notification metadata is being read.
            }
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
    if (result.complete || result.permissionDenied || !result.error.isEmpty()) {
        if (result.complete || result.permissionDenied)
            m_connected = result.complete && result.allowed;
        m_systemReadHealthy = result.complete && result.allowed;
        synchronizeNativeBanners();
        if (m_nativeBannersSuppressed)
            m_nativeBannerLease.start();
    }

    QVector<DesktopNotification> arrived;
    if (result.complete) {
        if (m_monitorSystem && result.allowed) {
            const auto cutoff = qMax(QDateTime::currentDateTimeUtc().addSecs(-30), m_monitoringStarted);
            m_relayedSystemNotices.removeIf([&cutoff](const auto &item) { return item.value() < cutoff; });
            for (const auto &notice : result.items) {
                if (notice.time < cutoff || m_relayedSystemNotices.value(notice.id) == notice.time)
                    continue;
                m_relayedSystemNotices.insert(notice.id, notice.time);
                arrived.append(notice);
            }
            std::stable_sort(arrived.begin(), arrived.end(), [](const auto &left, const auto &right) {
                return left.time < right.time;
            });
        }
        m_system = result.items;
    } else if (result.permissionDenied) {
        m_relayedSystemNotices.clear();
        m_system.clear();
    }
    const QString status = result.error.isEmpty() ? (result.allowed ? QStringLiteral("已连接 Windows 通知")
                                                        : QStringLiteral("未获得系统通知权限"))
                                      : result.error;
    if (m_connected != wasConnected)
        updateMonitoring();
    if (m_monitorSystem && result.permissionUnspecified && !m_autoPrompted) {
        m_autoPrompted = true;
        QTimer::singleShot(0, this, [this] {
            if (m_monitorSystem && !m_connected)
                connectSystem();
        });
    }
    const QPointer<NotificationStore> owner(this);
    if (result.complete || m_connected != wasConnected || m_status != status) {
        m_status = status;
        emit changed();
    }
    for (const auto &notice : arrived) {
        if (!owner || !m_monitorSystem)
            break;
        emit systemPosted(notice);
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
    QHash<QString, QImage> icons;
    for (const auto &notice : m_system)
        if (!notice.appId.isEmpty() && !notice.icon.isNull())
            icons.insert(notice.appId, notice.icon);
    m_reader.setFuture(QtConcurrent::run([remove, backend, alive, icons = std::move(icons)]() mutable {
        if (!alive->load(std::memory_order_relaxed)) return Read{};
        return backend ? backend(remove) : readSystem(remove, std::move(icons), alive);
    }));
}
void NotificationStore::refreshSystem() {
    startRead();
}
void NotificationStore::updateEventSubscription() {
#ifdef Q_OS_WIN
    if (!monitoring() || !m_connected || m_readBackend) {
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
                if (guard && guard->monitoring() && guard->m_unsubscribeSystemChanges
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
    updateMonitoring();
    if (visible)
        refreshSystem();
}
void NotificationStore::setSystemMonitoringEnabled(bool enabled) {
    if (m_monitorSystem == enabled)
        return;
    m_monitorSystem = enabled;
    m_systemReadHealthy = false;
    m_monitoringStarted = enabled ? QDateTime::currentDateTimeUtc() : QDateTime{};
    m_relayedSystemNotices.clear();
    synchronizeNativeBanners();
    updateMonitoring();
    if (enabled)
        refreshSystem();
}
void NotificationStore::updateMonitoring() {
    updateEventSubscription();
    if (monitoring()) {
        const bool needsPollingForBanners = m_monitorSystem && m_connected && !m_unsubscribeSystemChanges;
        const int interval = needsPollingForBanners ? 750 : m_visible ? 1800 : 6000;
        if (!m_poll.isActive() || m_poll.interval() != interval)
            m_poll.start(interval);
    } else {
        m_poll.stop();
    }
}
void NotificationStore::connectSystem() {
#ifdef Q_OS_WIN
    if (m_accessPending)
        return;
    m_accessPending = true;
    m_autoPrompted = true;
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
                    guard->m_accessPending = false;
                    if (!allowed) {
                        Read denied;
                        denied.permissionDenied = true;
                        denied.error = error.isEmpty() ? QStringLiteral("系统通知权限未授予") : error;
                        guard->applyRead(denied);
                        return;
                    }
                    guard->m_status = QStringLiteral("系统通知已授权，正在读取");
                    if (guard->m_readPending)
                        guard->m_readAgain = true;
                    else
                        guard->refreshSystem();
                    emit guard->changed();
                },
                Qt::QueuedConnection);
        });
    } catch (const winrt::hresult_error &e) {
        m_accessPending = false;
        m_status = QString::fromWCharArray(e.message().c_str());
        emit changed();
    }
#endif
}
