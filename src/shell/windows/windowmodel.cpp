#include "windowmodel.h"
#include "windowmotion.h"
#include "rendering/nativewindows.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellicons.h"
#include "shell/shellmotion.h"
#include <QVariantAnimation>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QScreen>
#include <QWidget>
#include <QWindow>
#include <QEvent>
#include <QtMath>
#include <algorithm>
#include <cstring>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <appmodel.h>
#include <propkey.h>
#include <propsys.h>
#include <psapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#pragma comment(lib, "dwmapi.lib")
#endif
namespace {
constexpr int stageAdmissionMs = 180;

bool sameApp(const QString &a, const QString &b) {
    const QString left = a == "builtin:settings" ? QCoreApplication::applicationFilePath() : a;
    const QString right = b == "builtin:settings" ? QCoreApplication::applicationFilePath() : b;
    return !left.isEmpty() && QDir::fromNativeSeparators(left).compare(
                                 QDir::fromNativeSeparators(right), Qt::CaseInsensitive) == 0;
}
bool sameStageApp(const DesktopWindow &a, const DesktopWindow &b) {
    if (!a.userModelId.isEmpty() || !b.userModelId.isEmpty())
        return !a.userModelId.isEmpty() && a.userModelId.compare(b.userModelId, Qt::CaseInsensitive) == 0;
    return sameApp(a.executable, b.executable) || (a.executable.isEmpty() && b.executable.isEmpty()
                                                  && a.process && a.process == b.process);
}
// Resolve Qt ownership on the UI thread; background scans receive only HWND values.
QSet<quintptr> ownedApplicationWindows() {
    QSet<quintptr> result;
    for (auto *widget : QApplication::topLevelWidgets())
        if ((widget->isVisible() || NativeWindows::isApplicationWindowHidden(widget->internalWinId()))
            && widget->windowType() == Qt::Window &&
            widget->property("desktopApplicationWindow").toBool())
            result.insert(widget->winId());
    for (auto *window : QGuiApplication::topLevelWindows())
        if ((window->isVisible() || NativeWindows::isApplicationWindowHidden(window->winId()))
            && window->property("desktopApplicationWindow").toBool())
            result.insert(window->winId());
    return result;
}
#ifdef Q_OS_WIN
// An owned dialog can request its own taskbar button with WS_EX_APPWINDOW.
QHash<quintptr, quintptr> stageOwnedWindows(const QVector<DesktopWindow> &windows) {
    QHash<quintptr, quint32> processes;
    for (const auto &window : windows)
        processes.insert(window.id, window.process);

    QHash<quintptr, quintptr> result;
    for (const auto &window : windows) {
        if (!window.process)
            continue;
        quintptr root = 0;
        for (HWND owner = GetWindow(reinterpret_cast<HWND>(window.id), GW_OWNER);
             owner; owner = GetWindow(owner, GW_OWNER)) {
            const auto id = reinterpret_cast<quintptr>(owner);
            if (processes.value(id) == window.process)
                root = id;
        }
        if (root)
            result.insert(window.id, root);
    }
    return result;
}

quintptr foldStageOwnedWindows(QVector<DesktopWindow> &windows, quintptr active) {
    const auto owned = stageOwnedWindows(windows);
    if (owned.isEmpty())
        return active;
    QSet<quintptr> focusedOwners;
    for (const auto &window : windows)
        if (window.active && owned.contains(window.id))
            focusedOwners.insert(owned.value(window.id));
    windows.removeIf([&owned](const auto &window) { return owned.contains(window.id); });
    for (auto &window : windows)
        window.active |= focusedOwners.contains(window.id);
    return owned.value(active, active);
}

QString monitorDeviceName(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    return GetMonitorInfoW(monitor, &info) ? QString::fromWCharArray(info.szDevice).toCaseFolded() : QString();
}

struct VirtualDesktopState {
    QUuid current;
    QSet<QUuid> available;
};

QByteArray readVirtualDesktopValue(const QString &path, const wchar_t *name) {
    DWORD size = 0;
    const auto key = reinterpret_cast<const wchar_t *>(path.utf16());
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS
        || !size || size % sizeof(GUID) != 0)
        return {};
    QByteArray value(size, Qt::Uninitialized);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_BINARY, nullptr, value.data(), &size) != ERROR_SUCCESS)
        return {};
    value.truncate(size);
    return value;
}

QUuid desktopGuid(const char *bytes) {
    GUID guid{};
    std::memcpy(&guid, bytes, sizeof(guid));
    return QUuid(guid);
}

VirtualDesktopState virtualDesktopState(bool includeAvailable = false) {
    // IVirtualDesktopManager can query a window's membership. The Explorer
    // values identify the active desktop even when it has no application HWND.
    const QString explorer = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\");
    const QString path = explorer + QStringLiteral("VirtualDesktops");
    auto current = readVirtualDesktopValue(path, L"CurrentVirtualDesktop");
    if (current.size() != qsizetype(sizeof(GUID))) {
        DWORD session = 0;
        if (ProcessIdToSessionId(GetCurrentProcessId(), &session)) {
            const auto sessionPath = explorer + QStringLiteral("SessionInfo\\%1\\VirtualDesktops").arg(session);
            current = readVirtualDesktopValue(sessionPath, L"CurrentVirtualDesktop");
        }
    }
    VirtualDesktopState state;
    if (current.size() == qsizetype(sizeof(GUID)))
        state.current = desktopGuid(current.constData());
    if (includeAvailable || state.current.isNull()) {
        const auto desktops = readVirtualDesktopValue(path, L"VirtualDesktopIDs");
        for (qsizetype offset = 0; offset + qsizetype(sizeof(GUID)) <= desktops.size(); offset += sizeof(GUID)) {
            const auto id = desktopGuid(desktops.constData() + offset);
            if (!id.isNull())
                state.available.insert(id);
        }
        if (state.current.isNull() && state.available.size() == 1)
            state.current = *state.available.cbegin();
        if (!state.available.contains(state.current))
            state.available.clear();
    }
    return state;
}

HWND desktopList() {
    HWND found = nullptr;
    EnumWindows(
        [](HWND window, LPARAM output) -> BOOL {
            HWND view = FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr);
            if (const HWND list = view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr) {
                *reinterpret_cast<HWND *>(output) = list;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&found));
    return found;
}
#endif
} // namespace
QVector<DesktopWindow> WindowModel::enumerate(const QSet<quintptr> &ownedWindows) {
    return enumerateCurrent(ownedWindows, false);
}

QVector<DesktopWindow> WindowModel::enumerateCurrent(const QSet<quintptr> &ownedWindows, bool checkWorkspaces) {
    QVector<DesktopWindow> result;
#ifdef Q_OS_WIN
    struct Apartment {
        HRESULT initialization;
        ~Apartment() { if (SUCCEEDED(initialization)) CoUninitialize(); }
    } apartment{checkWorkspaces ? CoInitializeEx(nullptr, COINIT_MULTITHREADED) : E_FAIL};
    Microsoft::WRL::ComPtr<IVirtualDesktopManager> desktops;
    if (SUCCEEDED(apartment.initialization) || apartment.initialization == RPC_E_CHANGED_MODE)
        CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(desktops.GetAddressOf()));
    struct Context {
        QVector<DesktopWindow> *out;
        HWND active;
        DWORD self;
        const QSet<quintptr> *owned;
        IVirtualDesktopManager *desktops;
    };
    Context context{&result, GetForegroundWindow(), GetCurrentProcessId(), &ownedWindows, desktops.Get()};
    EnumWindows(
        [](HWND handle, LPARAM parameter) -> BOOL {
            auto *c = reinterpret_cast<Context *>(parameter);
            if ((!IsWindowVisible(handle)
                 && !NativeWindows::isApplicationWindowHidden(reinterpret_cast<WId>(handle)))
                || GetWindowTextLengthW(handle) == 0)
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(handle, &pid);
            const bool owned = pid == c->self && c->owned->contains(reinterpret_cast<quintptr>(handle));
            if (pid == c->self && !owned)
                return TRUE;
            const LONG_PTR style = GetWindowLongPtrW(handle, GWL_EXSTYLE);
            if (!owned && (style & WS_EX_TOOLWINDOW) && !(style & WS_EX_APPWINDOW))
                return TRUE;
            if (!owned && GetWindow(handle, GW_OWNER) && !(style & WS_EX_APPWINDOW))
                return TRUE;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(handle, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked)
                return TRUE;
            wchar_t name[1024]{};
            GetClassNameW(handle, name, 1024);
            const QString klass = QString::fromWCharArray(name);
            if (klass == "Progman" || klass == "WorkerW" || klass == "Shell_TrayWnd" ||
                klass == "Shell_SecondaryTrayWnd")
                return TRUE;
            BOOL onCurrentDesktop = TRUE;
            if (c->desktops && SUCCEEDED(c->desktops->IsWindowOnCurrentVirtualDesktop(handle, &onCurrentDesktop))
                && !onCurrentDesktop)
                return TRUE;
            wchar_t title[2048]{};
            GetWindowTextW(handle, title, 2048);
            DesktopWindow w;
            w.id = reinterpret_cast<quintptr>(handle);
            w.process = pid;
            w.title = QString::fromWCharArray(title);
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (process) {
                wchar_t file[32768]{};
                DWORD size = 32768;
                if (QueryFullProcessImageNameW(process, 0, file, &size))
                    w.executable = QString::fromWCharArray(file, size);
                if (!owned) {
                    wchar_t identity[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
                    UINT32 length = DWORD(std::size(identity));
                    if (GetApplicationUserModelId(process, &length, identity) == ERROR_SUCCESS)
                        w.userModelId = QString::fromWCharArray(identity);
                }
                CloseHandle(process);
            }
            if (!owned && w.userModelId.isEmpty()
                && w.executable.endsWith(QStringLiteral("ApplicationFrameHost.exe"), Qt::CaseInsensitive)) {
                Microsoft::WRL::ComPtr<IPropertyStore> properties;
                if (SUCCEEDED(SHGetPropertyStoreForWindow(handle, IID_PPV_ARGS(&properties)))) {
                    PROPVARIANT identity{};
                    if (SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &identity))
                        && identity.vt == VT_LPWSTR && identity.pwszVal)
                        w.userModelId = QString::fromWCharArray(identity.pwszVal);
                    PropVariantClear(&identity);
                }
            }
            RECT rect{};
            GetWindowRect(handle, &rect);
            w.bounds = QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
            w.minimized = IsIconic(handle);
            w.display = monitorDeviceName(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST));
            if (!w.minimized) {
                w.visibleFrame = NativeWindows::visibleFrameBounds(w.id);
                MONITORINFO info{sizeof(info)};
                const auto monitor = MonitorFromWindow(handle, MONITOR_DEFAULTTONULL);
                if (GetMonitorInfoW(monitor, &info)) {
                    const auto &r = info.rcMonitor;
                    const QRect screen(r.left, r.top, r.right - r.left, r.bottom - r.top);
                    const auto frame = w.visibleFrame.isEmpty() ? w.bounds : w.visibleFrame;
                    w.fullscreen = !(GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION)
                        && !IsZoomed(handle) && frame.adjusted(-1, -1, 1, 1).contains(screen);
                }
            }
            w.active = false;
            DWORD_PTR icon = 0;
            SendMessageTimeoutW(handle, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                15, &icon);
            if (!icon)
                icon = GetClassLongPtrW(handle, GCLP_HICONSM);
            if (icon)
                w.icon = QImage::fromHICON(reinterpret_cast<HICON>(icon));
            c->out->append(std::move(w));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));
    resolveActiveWindow(result, reinterpret_cast<quintptr>(context.active));
#else
    Q_UNUSED(ownedWindows);
    Q_UNUSED(checkWorkspaces);
#endif
    return result;
}
QString WindowModel::stageDisplay(const QScreen *screen) {
    if (!screen)
        return {};
#ifdef Q_OS_WIN
    if (const auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>())
        return monitorDeviceName(native->handle());
#endif
    return screen->name().toCaseFolded();
}

void WindowModel::resolveActiveWindow(QVector<DesktopWindow> &windows, quintptr foreground) {
    for (auto &window : windows) window.active = false;
#ifdef Q_OS_WIN
    // Resolve the nearest included native owner; dialogs do not become Dock entries.
    HWND focused = GetAncestor(reinterpret_cast<HWND>(foreground), GA_ROOT);
    QSet<quintptr> visited;
    while (focused && !visited.contains(reinterpret_cast<quintptr>(focused))) {
        for (auto &window : windows)
            if (window.id == reinterpret_cast<quintptr>(focused)) {
                window.active = true;
                return;
            }
        visited.insert(reinterpret_cast<quintptr>(focused));
        focused = GetWindow(focused, GW_OWNER);
    }
#else
    Q_UNUSED(foreground);
#endif
}
WindowModel::WindowModel(QObject *parent, bool autoTrack) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(45);
    connect(&m_debounce, &QTimer::timeout, this, &WindowModel::refresh);
    if (autoTrack)
        NativeWindows::observeTopology(this, [this] {
            if (!m_debounce.isActive())
                m_debounce.start();
        }, true);
    m_verify.setInterval(2500);
    m_verify.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_verify, &QTimer::timeout, this, &WindowModel::refresh);
    m_stageAdmission.setSingleShot(true);
    m_stageAdmission.setTimerType(Qt::PreciseTimer);
    connect(&m_stageAdmission, &QTimer::timeout, this, &WindowModel::refresh);
    if (autoTrack) {
        m_verify.start();
        qApp->installEventFilter(this);
    }
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        auto snapshot = m_scan.result();
        bool shellForeground = false;
        QSet<QUuid> availableWorkspaces;
#ifdef Q_OS_WIN
        const auto state = virtualDesktopState(true);
        if (snapshot.workspace != state.current) {
            m_again = false;
            QTimer::singleShot(50, this, &WindowModel::refresh);
            return;
        }
        availableWorkspaces = state.available;
        DWORD process = 0;
        const HWND foreground = GetForegroundWindow();
        GetWindowThreadProcessId(foreground, &process);
        resolveActiveWindow(snapshot.windows, reinterpret_cast<quintptr>(foreground));
        shellForeground = process == GetCurrentProcessId();
#endif
        acceptSnapshot(std::move(snapshot.windows), shellForeground, snapshot.workspace, availableWorkspaces);
        if (m_again) {
            m_again = false;
            QTimer::singleShot(50, this, &WindowModel::refresh);
        }
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (m_nativeTakeover && (key.isEmpty() || key == "shell/dock/enabled"
                    || key == "shell/dock/minimizeAnimation" || key == "shell/dock/nativeMinimize"))
                    updateNativeMinimizeWindows();
                if (key == "shell/stage/allWindows" && m_stage) {
                    reconcileStages();
                    emit changed();
                }
            });
    if (autoTrack)
        QTimer::singleShot(0, this, &WindowModel::refresh);
}
const WindowModel::StageWorkspace &WindowModel::stageWorkspace() const {
    const auto found = m_stageWorkspaces.constFind(m_stageWorkspaceId);
    static const StageWorkspace empty;
    return found == m_stageWorkspaces.cend() ? empty : found.value();
}

WindowModel::StageWorkspace &WindowModel::stageWorkspace() {
    return m_stageWorkspaces[m_stageWorkspaceId];
}

bool WindowModel::stageWorkspaceIsCurrent() {
#ifdef Q_OS_WIN
    const auto current = virtualDesktopState().current;
    if (!m_stageWorkspaceId.isNull() && !current.isNull() && current != m_stageWorkspaceId) {
        refresh();
        return false;
    }
#endif
    return true;
}

void WindowModel::acceptSnapshot(QVector<DesktopWindow> next, bool shellForeground,
                                 const QUuid &workspace, const QSet<QUuid> &availableWorkspaces) {
#ifdef Q_OS_WIN
    if (m_stage)
        foldStageOwnedWindows(next, 0);
#endif
    const bool workspaceChanged = !workspace.isNull() && workspace != m_stageWorkspaceId;
    if (workspaceChanged) {
        restoreWallpaperWindows();
        if (m_stageWorkspaceId.isNull() && m_stageWorkspaces.contains(m_stageWorkspaceId))
            m_stageWorkspaces.insert(workspace, m_stageWorkspaces.take(m_stageWorkspaceId));
        m_stageWorkspaceId = workspace;
        m_stageIncoming = 0;
        DesktopWindowMotion::cancelStageRestores();
        for (const auto outgoing : DesktopWindowMotion::stageExitPreviewSources())
            DesktopWindowMotion::cancelStageExit(outgoing);
    }
    if (!availableWorkspaces.isEmpty() && availableWorkspaces.contains(m_stageWorkspaceId))
        m_stageWorkspaces.removeIf([&availableWorkspaces](const auto &entry) {
            return !availableWorkspaces.contains(entry.key());
        });
    auto &stage = stageWorkspace();
    quintptr active = 0;
    bool previousTargetValid = true;
    bool stageIncomingValid = true;
    bool desktopChanged = false;
    QSet<quintptr> live;
    QSet<QString> connectedDisplays;
    for (const auto *screen : QGuiApplication::screens())
        connectedDisplays.insert(stageDisplay(screen));
    for (auto &window : next) {
        if (QFileInfo(window.executable).fileName().compare(QStringLiteral("explorer.exe"), Qt::CaseInsensitive) == 0) {
            window.executable = QStringLiteral("builtin:finder");
            window.icon = QImage(QStringLiteral(":/desktop/finder.png"));
        }
        if (window.process == QCoreApplication::applicationPid()) {
            for (const auto *owned : QGuiApplication::topLevelWindows()) {
                if (owned->winId() != window.id)
                    continue;
                const auto applicationId = owned->property("desktopApplicationId").toString();
                if (!applicationId.isEmpty())
                    window.executable = applicationId;
                break;
            }
        }
        const auto previous = m_trackedWindows.constFind(window.id);
        const bool known = previous != m_trackedWindows.cend() && previous->process == window.process;
        if (previous != m_trackedWindows.cend() && !known) {
            previousTargetValid &= m_active != window.id;
            stageIncomingValid &= m_stageIncoming != window.id;
            for (auto &saved : m_stageWorkspaces) {
                saved.recency.remove(window.id);
                saved.returnBounds.remove(window.id);
                for (auto &order : saved.stripOrder)
                    order.removeAll(window.id);
                saved.selections.removeIf([&window](const auto &selection) {
                    return selection.value() == window.id;
                });
                for (auto &group : saved.groups)
                    group.remove(window.id);
            }
            m_restore.remove(window.id);
            m_tileRequests.remove(window.id);
            m_hidden.remove(window.id);
            m_stageHidden.remove(window.id);
            m_pendingMinimize.remove(window.id);
        }
        if (m_stage && !workspaceChanged && previous != m_trackedWindows.cend()
            && previous->process == window.process && previous->display != window.display
            && !window.minimized && connectedDisplays.contains(previous->display)) {
#ifdef Q_OS_WIN
            // Commit the display change when the system's title-bar drag finishes.
            GUITHREADINFO info{sizeof(info)};
            const auto thread = GetWindowThreadProcessId(reinterpret_cast<HWND>(window.id), nullptr);
            if (thread && GetGUIThreadInfo(thread, &info) && (info.flags & GUI_INMOVESIZE)
                && reinterpret_cast<quintptr>(info.hwndMoveSize) == window.id)
                window.display = previous->display;
#endif
            if (window.display != previous->display) {
                if (window.active || stage.selections.value(previous->display) == window.id) {
                    stage.selections.insert(window.display, window.id);
                    desktopChanged |= stage.desktopDisplays.remove(window.display);
                }
                for (auto &group : stage.groups)
                    if (group.size() > 1)
                        group.remove(window.id);
            }
        }
        if (!window.minimized)
            window.lastVisibleBounds = window.bounds;
        else if (previous != m_trackedWindows.cend() && previous->process == window.process) {
            window.lastVisibleBounds = previous->lastVisibleBounds;
            window.visibleFrame = previous->visibleFrame;
            if (connectedDisplays.contains(previous->display))
                window.display = previous->display;
        }
        QDeadlineTimer admission;
        if (m_stage && !workspaceChanged && !window.active && !window.minimized) {
            // A window can be enumerated before its initial foreground event arrives.
            admission = known ? previous->stageAdmission : QDeadlineTimer(stageAdmissionMs, Qt::PreciseTimer);
        }
        m_trackedWindows.insert(window.id, {window.process, window.lastVisibleBounds,
                                            window.visibleFrame, window.display, admission});
        live.insert(window.id);
        if (window.active)
            active = window.id;
        window.activated = stage.recency.value(window.id);
    }
    auto retained = live;
#ifdef Q_OS_WIN
    // Cloaking hides other desktops' HWNDs from enumeration without closing them.
    for (auto it = m_trackedWindows.cbegin(); it != m_trackedWindows.cend(); ++it) {
        if (live.contains(it.key()))
            continue;
        DWORD process = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(it.key()), &process);
        if (process && process == it->process)
            retained.insert(it.key());
    }
#endif
    m_trackedWindows.removeIf([&retained](const auto &entry) {
        return !retained.contains(entry.key());
    });
    bool desktopDisplayRemoved = false;
    for (auto &saved : m_stageWorkspaces) {
        saved.selections.removeIf([&retained](const auto &entry) { return !retained.contains(entry.value()); });
        saved.recency.removeIf([&retained](const auto &entry) { return !retained.contains(entry.key()); });
        saved.returnBounds.removeIf([&retained](const auto &entry) { return !retained.contains(entry.key()); });
        for (auto &order : saved.stripOrder)
            order.removeIf([&retained](quintptr id) { return !retained.contains(id); });
        for (auto &group : saved.groups)
            group.intersect(retained);
        saved.groups.removeIf([](const auto &group) { return group.isEmpty(); });
        const auto disconnected = saved.desktopDisplays.removeIf([&connectedDisplays](const auto &entry) {
            return !entry.key().isEmpty() && !connectedDisplays.contains(entry.key());
        });
        if (&saved == &stage)
            desktopDisplayRemoved = disconnected != 0;
    }
    for (auto it = m_restore.begin(); it != m_restore.end();)
        if (!live.contains(it.key()))
            it = m_restore.erase(it);
        else
            ++it;
    for (auto it = m_tileRequests.begin(); it != m_tileRequests.end();)
        if (!live.contains(it.key()))
            it = m_tileRequests.erase(it);
        else
            ++it;
    m_pendingMinimize.intersect(retained);
    for (const auto &window : next)
        if (window.minimized)
            m_pendingMinimize.remove(window.id);
    m_hidden.intersect(retained);
    m_stageHidden.intersect(retained);
    const bool staging = m_stageIncoming && stageIncomingValid && live.contains(m_stageIncoming)
                         && DesktopWindowMotion::stageRestorePreviewVisible(m_stageIncoming);
    // Windows may focus an outgoing group member as the foreground window minimizes.
    const bool outgoingFocus = staging && m_stageHidden.contains(m_active)
        && (m_stageHidden.contains(active) || stageGroup(m_active).contains(active));
    if (!workspaceChanged && previousTargetValid && live.contains(m_active)
        && (outgoingFocus || (!active && (shellForeground || staging))))
        active = m_active;
    const auto foreground = std::find_if(next.cbegin(), next.cend(), [active](const auto &window) {
        return window.id == active && window.active && !window.minimized;
    });
    const bool interrupted = m_stageIncoming && (!staging || active != m_active);
    if (foreground != next.cend() && (!staging || interrupted) && !m_pendingMinimize.contains(active)) {
        const auto &display = foreground->display;
        // Windows chooses a foreground window during a desktop switch.
        // Restore the stage and wallpaper state saved for the destination.
        const auto selected = stage.selections.value(display);
        const auto saved = std::find_if(next.cbegin(), next.cend(), [this, selected, &display](const auto &window) {
            return window.id == selected && window.display == display && stageWindowAvailable(window);
        });
        if (!workspaceChanged || !m_stage || (saved == next.cend() && !stage.desktopDisplays.contains(display))) {
            stage.selections.insert(display, active);
            desktopChanged |= stage.desktopDisplays.remove(display);
        }
    }
    const bool activeChange = workspaceChanged || active != m_active || !previousTargetValid;
    if (activeChange && active && (!workspaceChanged || !stage.recency.contains(active)))
        for (auto &window : next)
            if (window.id == active && window.active) {
                window.activated = QDateTime::currentMSecsSinceEpoch();
                stage.recency[active] = window.activated;
                break;
            }
    const auto *prefs = ShellPreferences::instance();
    if (!m_stage && m_minimizeTarget && foreground != next.cend() &&
        prefs->value("shell/dock/enabled").toBool() &&
        prefs->value("shell/dock/minimizeAnimation").toInt() == DesktopWindowMotion::Genie) {
        DesktopWindowMotion::primeGenieSource(foreground->id,
                                             foreground->visibleFrame.intersected(foreground->bounds));
    }
    m_windows = std::move(next);
    if (m_nativeTakeover)
        updateNativeMinimizeWindows();
    m_active = active;
    if (activeChange || interrupted) {
        m_stageIncoming = 0;
        DesktopWindowMotion::cancelStageRestores(active, m_stage && !workspaceChanged);
    }
    if (m_stage)
        reconcileStages();
    if (workspaceChanged)
        emit stageWorkspaceChanged();
    if (workspaceChanged || desktopChanged || desktopDisplayRemoved)
        emit stageDesktopChanged();
    emit changed();
    if (activeChange)
        emit activeChanged(active);
}
WindowModel::~WindowModel() {
    setMinimizeTarget({});
    qApp->removeEventFilter(this);
    DesktopWindowMotion::cancelStageRestores();
    DesktopWindowMotion::cancelAll();
    restoreWallpaperWindows();
    // Enumeration only returns a value snapshot. Do not join OS icon readers
    // on the GUI thread while closing a window/controller.
    m_verify.stop();
    m_debounce.stop();
    disconnect(&m_scan, nullptr, this, nullptr);
    m_scan.cancel();
    restoreHidden();
}
void WindowModel::refresh() {
    if (m_scan.isRunning()) {
        m_again = true;
        return;
    }
    const auto owned = ownedApplicationWindows();
    m_scan.setFuture(QtConcurrent::run([owned] {
#ifdef Q_OS_WIN
        const auto state = virtualDesktopState(true);
        return WindowSnapshot{enumerateCurrent(owned, state.available.size() > 1), state.current};
#else
        return WindowSnapshot{enumerate(owned), {}};
#endif
    }));
}
bool WindowModel::eventFilter(QObject *object, QEvent *event) {
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::WindowActivate:
    case QEvent::WindowDeactivate:
    case QEvent::WindowStateChange:
    case QEvent::WindowTitleChange:
    case QEvent::WinIdChange:
    case QEvent::Destroy:
        if ((qobject_cast<QWidget *>(object) || qobject_cast<QWindow *>(object)) &&
            object->property("desktopApplicationWindow").toBool() && !m_debounce.isActive())
            m_debounce.start();
        break;
    default:
        break;
    }
    return QObject::eventFilter(object, event);
}
DesktopWindow WindowModel::activeWindow() const {
    for (const auto &w : m_windows)
        if (w.id == m_active)
            return w;
    return {};
}
QVector<DesktopWindow> WindowModel::forApplication(const QString &path) const {
    QVector<DesktopWindow> list;
    for (const auto &w : m_windows)
        if (sameApp(w.executable, path))
            list.append(w);
    return list;
}
bool WindowModel::exists(quintptr id) {
#ifdef Q_OS_WIN
    return id && IsWindow(reinterpret_cast<HWND>(id));
#else
    return false;
#endif
}
bool WindowModel::activate(quintptr id) {
    return m_stage ? activateStageSelection(id) : activateWindow(id, {});
}

bool WindowModel::activateStageSelection(quintptr id, const QRect &dockAnchor) {
    const auto *window = windowById(id);
    if (!window || (!stageWindowMinimized(*window) && !m_stageHidden.contains(id)))
        return activateWindow(id, {});
    const auto selection = stageSelection(window->display);
    const auto plan = stagePlan(id);
    QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> exits;
    for (const auto outgoing : plan.minimize)
        if (const auto *source = windowById(outgoing))
            exits.insert(outgoing, stageMotionTarget(*source, id));
    QList<QPair<quintptr, DesktopWindowMotion::StagePreviewSlices>> companions;
    for (const auto member : plan.restore)
        if (member != id)
            if (const auto *source = windowById(member))
                companions.append({member, stageMotionTarget(*source, selection)});
    return activateFromStage(id, stageMotionTarget(*window, selection, dockAnchor), exits, {}, companions);
}

bool WindowModel::activateWindow(quintptr id, const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets,
                                 const QRect &restoreBounds) {
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(id);
    if (!exists(id) || (m_stage && !stageWorkspaceIsCurrent()))
        return false;
    m_stageIncoming = 0;
    DesktopWindowMotion::cancelStageRestores(id, m_stage);
    DesktopWindowMotion::cancelStageExit(id);
    const QRect stageBounds = m_stage ? stageWorkspace().returnBounds.take(id) : QRect{};
    const QRect effectiveBounds = restoreBounds.isEmpty() ? stageBounds : restoreBounds;
    const bool restoredHidden = NativeWindows::restoreApplicationWindow(id);
    const bool stageMinimizeQueued = DesktopWindowMotion::stageNativeMinimizePending(id);
    for (auto entry = m_wallpaperWindows.begin(); entry != m_wallpaperWindows.end();) {
        entry->removeIf([id](const DesktopWindow& window) { return window.id == id; });
        if (entry->isEmpty())
            entry = m_wallpaperWindows.erase(entry);
        else
            ++entry;
    }
    if (IsIconic(handle) || m_pendingMinimize.contains(id) || stageMinimizeQueued) {
        if (m_stage || stageMinimizeQueued)
            DesktopWindowMotion::setStageWindowMinimized(id, false, effectiveBounds);
        else
            ShowWindowAsync(handle, SW_RESTORE);
    } else if (!restoredHidden && !IsWindowVisible(handle)) {
        ShowWindowAsync(handle, SW_SHOW);
    }
    m_pendingMinimize.remove(id);
    if (m_stage) {
        if (const auto *window = windowById(id)) {
            stageWorkspace().selections.insert(window->display, id);
            if (stageWorkspace().desktopDisplays.remove(window->display))
                emit stageDesktopChanged();
            auto plan = stagePlan(id);
            // The selected HWND already has a native restore request above.
            if (plan.restore.removeOne(id))
                m_stageHidden.remove(id);
            applyStagePlan(plan, exitTargets);
        }
    }
    const auto popup = GetWindow(handle, GW_ENABLEDPOPUP);
    SetForegroundWindow(popup && IsWindowVisible(popup) && !IsIconic(popup) ? popup : handle);
    m_hidden.remove(id);
    stageWorkspace().recency[id] = QDateTime::currentMSecsSinceEpoch();
    refresh();
    if (m_stage)
        emit changed();
    return true;
#else
    return false;
#endif
}
bool WindowModel::activateFromStage(quintptr id,
                                    const QList<DesktopWindowMotion::StagePreviewSlice> &preview,
                                    const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets,
                                    const QRect &restoreBounds,
                                    const QList<QPair<quintptr, DesktopWindowMotion::StagePreviewSlices>> &companions) {
    if (!stageWorkspaceIsCurrent())
        return false;
    DesktopWindowMotion::cancelStageRestores(id, true);
    const auto *source = windowById(id);
    if (m_stage && source && (m_stageHidden.contains(id) || stageWindowMinimized(*source)) && !preview.isEmpty()) {
        const QPointer<WindowModel> self(this);
        const QRect saved = stageWorkspace().returnBounds.value(id, source->lastVisibleBounds);
        const QRect target = restoreBounds.isEmpty() ? saved : restoreBounds;
        const auto group = stageGroup(id);
        for (const auto &[member, slices] : companions) {
            const auto *window = windowById(member);
            if (!window || member == id || !group.contains(member) || !m_stageHidden.contains(member))
                continue;
            const QRect bounds = stageWorkspace().returnBounds.value(member, window->lastVisibleBounds);
            // Start at the back of the pile, restoring each HWND when its own preview lands.
            DesktopWindowMotion::restoreFromStage(member, bounds, slices, [self, member] {
                if (self && self->m_stage && self->m_stageHidden.contains(member)) {
                    self->restoreManagedWindow(member);
                    self->m_stageHidden.remove(member);
                }
            }, ShellIcons::stageWindowIcon(window->executable, window->icon));
        }
        if (DesktopWindowMotion::restoreFromStage(id, target, preview, [self, id, exitTargets, restoreBounds] {
                if (self && self->stageEnabled() && self->m_stageIncoming == id)
                    self->activateWindow(id, exitTargets, restoreBounds);
            }, ShellIcons::stageWindowIcon(source->executable, source->icon))) {
            m_stageIncoming = id;
            for (auto target = exitTargets.cbegin(); target != exitTargets.cend(); ++target)
                minimizeStageWindow(target.key(), target.value(), false);
            emit changed();
            return true;
        }
    }
    return activateWindow(id, exitTargets, restoreBounds);
}

QRect WindowModel::stageCycleBounds(quintptr id, quintptr outgoing) const {
#ifdef Q_OS_WIN
    const auto *anchor = windowById(outgoing);
    const auto *window = windowById(id);
    if (!anchor || !window || id == outgoing || window->display != anchor->display
        || anchor->lastVisibleBounds.isEmpty() || window->lastVisibleBounds.isEmpty())
        return {};
    const auto native = reinterpret_cast<HWND>(id);
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (IsIconic(native) && GetWindowPlacement(native, &placement)
        && !(placement.flags & WPF_RESTORETOMAXIMIZED))
        return QRect(anchor->lastVisibleBounds.topLeft(), window->lastVisibleBounds.size());
#else
    Q_UNUSED(id);
    Q_UNUSED(outgoing);
#endif
    return {};
}

bool WindowModel::activateFromDock(quintptr id, const QRect &dockItem, int dockPosition) {
    if (m_stage)
        return activateStageSelection(id, dockItem);
    const auto *prefs = ShellPreferences::instance();
    if (!dockItem.isEmpty() &&
        prefs->value("shell/dock/minimizeAnimation").toInt() == DesktopWindowMotion::Genie) {
        const auto item = std::find_if(m_windows.cbegin(), m_windows.cend(),
                                       [id](const DesktopWindow &window) { return window.id == id; });
        const QRect lastBounds = item == m_windows.cend() ? QRect() : item->lastVisibleBounds;
        const QRect lastVisibleFrame = item == m_windows.cend() ? QRect() : item->visibleFrame;
        const QPointer<WindowModel> self(this);
        if (DesktopWindowMotion::restoreFromDock(id, lastBounds, dockItem, dockPosition, [self, id] {
                if (self)
                    self->activate(id);
            }, lastVisibleFrame))
            return true;
    }
    return activate(id);
}

void WindowModel::setMinimizeTarget(std::function<QRect(const DesktopWindow &)> resolver, bool nativeTakeover) {
    m_minimizeTarget = std::move(resolver);
    if (!m_nativeTakeover && !nativeTakeover)
        return;
    m_nativeTakeover = nativeTakeover;
    updateNativeMinimizeWindows();
}

bool WindowModel::nativeMinimizeEnabled() const {
    const auto *prefs = ShellPreferences::instance();
    return m_nativeTakeover && m_minimizeTarget
        && prefs->value("shell/dock/enabled").toBool()
        && prefs->value("shell/dock/nativeMinimize").toBool()
        && prefs->value("shell/dock/minimizeAnimation").toInt() != 2;
}

void WindowModel::updateNativeMinimizeWindows() {
    if (!m_nativeTakeover || (!m_stage && !nativeMinimizeEnabled())) {
        DesktopWindowMotion::setNativeMinimizeWindows({});
        return;
    }
    QSet<WId> windows;
    for (const auto &window : m_windows)
        windows.insert(window.id);
    DesktopWindowMotion::setNativeMinimizeWindows(
        [this](WId id) { return nativeMinimizeStarted(id); }, windows);
}

DockMinimizeHook::Result WindowModel::nativeMinimizeStarted(quintptr id) {
    using Result = DockMinimizeHook::Result;
    const auto *match = windowById(id);
    if (!match || m_stageHidden.contains(id))
        return Result::PassThrough;
#ifdef Q_OS_WIN
    DWORD process = 0;
    const auto window = reinterpret_cast<HWND>(id);
    if (!GetWindowThreadProcessId(window, &process) || process != match->process)
        return Result::PassThrough;
    const bool iconic = IsIconic(window);
    if (m_stage) {
        if (m_pendingMinimize.contains(id) || match->minimized
            || (id != m_active && !stageGroup(stageSelection(match->display)).contains(id)))
            return Result::PassThrough;
        if (iconic) {
            sendToStageStrip(id, match->display);
            return Result::PassThrough;
        }
        // The source thread is waiting in the CBT hook. Issue any window commands
        // after replying to it.
        QTimer::singleShot(0, this, [this, id, process] {
            DWORD currentProcess = 0;
            const auto handle = reinterpret_cast<HWND>(id);
            if (!GetWindowThreadProcessId(handle, &currentProcess) || currentProcess != process)
                return;
            if (const auto *source = windowById(id); source && sendToStageStrip(id, source->display))
                return;
            if (!m_stageHidden.contains(id)) {
                m_pendingMinimize.insert(id);
                if (!DesktopWindowMotion::setStageWindowMinimized(id, true))
                    m_pendingMinimize.remove(id);
            }
        });
        return Result::MoveToStage;
    }
    if (match->minimized && !iconic)
        return Result::PassThrough;
#endif
    if (!nativeMinimizeEnabled())
        return Result::PassThrough;
    const auto *prefs = ShellPreferences::instance();
    const QRect bounds = match->lastVisibleBounds.isEmpty() ? match->bounds : match->lastVisibleBounds;
    if (!DesktopWindowMotion::animateNativeMinimize(id, bounds, m_minimizeTarget(*match),
        prefs->value("shell/dock/minimizeAnimation").toInt(), prefs->value("shell/dock/position").toInt(),
        match->visibleFrame))
        return Result::PassThrough;
    emit dockMinimizeStarted();
    return Result::AnimateInDock;
}

bool WindowModel::minimize(quintptr id) {
#ifdef Q_OS_WIN
    if (!exists(id))
        return false;
    DesktopWindowMotion::cancelMaximize(id);
    if (m_stage) {
        if (m_stageHidden.contains(id))
            return true;
        if (const auto *window = windowById(id); window && sendToStageStrip(id, window->display))
            return true;
        return DesktopWindowMotion::setStageWindowMinimized(id, true);
    }
    auto *prefs = ShellPreferences::instance();
    const int style = prefs->value("shell/dock/minimizeAnimation").toInt();
    if (style != 2 &&
        (!nativeMinimizeEnabled() || !DesktopWindowMotion::isNativeMinimizeAttached(id))) {
        QRect target;
        if (m_minimizeTarget) {
            const auto item = std::find_if(m_windows.cbegin(), m_windows.cend(),
                [id](const DesktopWindow &window) { return window.id == id; });
            if (item != m_windows.cend()) {
                target = m_minimizeTarget(*item);
            } else {
                DesktopWindow window;
                window.id = id;
                window.visibleFrame = NativeWindows::visibleFrameBounds(id);
                target = m_minimizeTarget(window);
            }
        }
        if (DesktopWindowMotion::minimize(id, target, style, prefs->value("shell/dock/position").toInt())) {
            m_pendingMinimize.insert(id);
            emit dockMinimizeStarted();
            return true;
        }
    }
    const bool accepted = ShowWindowAsync(reinterpret_cast<HWND>(id), SW_MINIMIZE);
    if (accepted)
        m_pendingMinimize.insert(id);
    return accepted;
#else
    return false;
#endif
}
bool WindowModel::closeWindow(quintptr id) {
#ifdef Q_OS_WIN
    const bool accepted = exists(id) && PostMessageW(reinterpret_cast<HWND>(id), WM_CLOSE, 0, 0);
    if (accepted)
        m_tileRequests.remove(id);
    return accepted;
#else
    return false;
#endif
}
bool WindowModel::forceQuit(quintptr id) {
#ifdef Q_OS_WIN
    if (!exists(id))
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(id), &pid);
    if (pid == GetCurrentProcessId() || pid <= 4)
        return false;
    HANDLE process = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        emit failed(QStringLiteral("Windows 拒绝结束此进程"));
        return false;
    }
    BOOL critical = TRUE;
    const BOOL queried = IsProcessCritical(process, &critical);
    wchar_t file[32768]{};
    DWORD length = 32768;
    QueryFullProcessImageNameW(process, 0, file, &length);
    const QString exe = QFileInfo(QString::fromWCharArray(file)).fileName();
    bool allowed = queried && !critical && exe.compare("explorer.exe", Qt::CaseInsensitive) != 0;
    const bool ok = allowed && TerminateProcess(process, 1);
    CloseHandle(process);
    if (!ok)
        emit failed(QStringLiteral("此进程受系统保护，无法强制退出"));
    return ok;
#else
    return false;
#endif
}
QRect WindowModel::tileRectangle(const QRect &workArea, int layout, int gap, const QSize &currentSize) {
    if (layout < Left || layout > Center || workArea.isEmpty())
        return {};
    if (layout == Fill)
        return workArea;
    if (layout == Center) {
        if (currentSize.isEmpty())
            return {};
        return QRect(workArea.topLeft() + QPoint((workArea.width() - currentSize.width()) / 2,
                                                (workArea.height() - currentSize.height()) / 2),
                     currentSize);
    }
    gap = qMax(0, gap);
    QRect area = workArea.adjusted(gap, gap, -gap, -gap);
    if (area.width() <= gap || area.height() <= gap)
        return {};
    const int leftWidth = (area.width() - gap) / 2;
    const int topHeight = (area.height() - gap) / 2;
    if (leftWidth == 0 || topHeight == 0)
        return {};
    const bool left = layout == Left || layout == TopLeft || layout == BottomLeft;
    const bool right = layout == Right || layout == TopRight || layout == BottomRight;
    const bool top = layout == Top || layout == TopLeft || layout == TopRight;
    const bool bottom = layout == Bottom || layout == BottomLeft || layout == BottomRight;
    return QRect(right ? area.x() + leftWidth + gap : area.x(),
                 bottom ? area.y() + topHeight + gap : area.y(),
                 left ? leftWidth : right ? area.width() - leftWidth - gap : area.width(),
                 top ? topHeight : bottom ? area.height() - topHeight - gap : area.height());
}
void WindowModel::positionTile(quintptr id, quint32 process, int layout, quint64 request,
                               int attempts) {
#ifdef Q_OS_WIN
    if (m_tileRequests.value(id) != request)
        return;
    const HWND handle = reinterpret_cast<HWND>(id);
    DWORD currentProcess = 0;
    GetWindowThreadProcessId(handle, &currentProcess);
    if (!IsWindow(handle) || currentProcess != process) {
        m_tileRequests.remove(id);
        return;
    }
    if (IsZoomed(handle) || IsIconic(handle)) {
        if (attempts >= 40) {
            m_tileRequests.remove(id);
            emit failed(QStringLiteral("窗口尚未响应还原，请稍后重试平铺。"));
            return;
        }
        if (!attempts)
            ShowWindowAsync(handle, SW_RESTORE);
        QTimer::singleShot(16, this, [this, id, process, layout, request, attempts] {
            positionTile(id, process, layout, request, attempts + 1);
        });
        return;
    }
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    qreal scale = GetDpiForWindow(handle) / 96.;
    for (auto *screen : QGuiApplication::screens())
        if (screen->name() == QString::fromWCharArray(monitor.szDevice))
            scale = screen->devicePixelRatio();
    const int gap = ShellPreferences::instance()->value("shell/windows/margins").toBool()
                        ? qRound(8 * qMax(1., scale))
                        : 0;
    const QRect workArea(monitor.rcWork.left, monitor.rcWork.top,
                         monitor.rcWork.right - monitor.rcWork.left,
                         monitor.rcWork.bottom - monitor.rcWork.top);
    RECT outer{}, visible{};
    const bool hasOuter = GetWindowRect(handle, &outer);
    const bool hasVisible = hasOuter &&
        SUCCEEDED(DwmGetWindowAttribute(handle, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)));
    const RECT current = hasVisible ? visible : outer;
    QRect dest = tileRectangle(workArea, layout, gap, QSize(current.right - current.left, current.bottom - current.top));
    m_tileRequests.remove(id);
    if (dest.isEmpty())
        return;
    if (hasVisible) {
        // Align the visible frame, excluding Windows' invisible resize border.
        const int limit = qCeil(32 * qMax(1., scale));
        const int left = qBound(0, int(visible.left - outer.left), limit);
        const int top = qBound(0, int(visible.top - outer.top), limit);
        const int right = qBound(0, int(outer.right - visible.right), limit);
        const int bottom = qBound(0, int(outer.bottom - visible.bottom), limit);
        dest.adjust(-left, -top, right, bottom);
    }
    if (!SetWindowPos(handle, nullptr, dest.x(), dest.y(), dest.width(), dest.height(),
                      SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS))
        emit failed(QStringLiteral("Windows 无法平铺此窗口。"));
#else
    Q_UNUSED(id);
    Q_UNUSED(process);
    Q_UNUSED(layout);
    Q_UNUSED(attempts);
#endif
}
bool WindowModel::tile(quintptr id, const QString &operation) {
    static const QHash<QString, int> layouts{
        {"restore", Restore}, {"left", Left}, {"right", Right}, {"maximize", Fill},
        {"topLeft", TopLeft}, {"topRight", TopRight}, {"bottomLeft", BottomLeft},
        {"bottomRight", BottomRight}, {"top", Top}, {"bottom", Bottom}, {"center", Center}};
    const auto layout = layouts.constFind(operation);
    return layout != layouts.cend() && tile(id, *layout);
}
bool WindowModel::canRestoreTile(quintptr id) const {
#ifdef Q_OS_WIN
    DWORD process = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(id), &process);
    const auto found = m_restore.constFind(id);
    return found != m_restore.cend() && found->process == process;
#else
    return false;
#endif
}
bool WindowModel::tile(quintptr id, int layout) {
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(id);
    if (!exists(id) || layout < Restore || layout > Center)
        return false;
    DWORD process = 0;
    GetWindowThreadProcessId(handle, &process);
    auto found = m_restore.find(id);
    if (found != m_restore.end() && found->process != process) {
        m_restore.erase(found);
        found = m_restore.end();
    }
    if (layout != Fill)
        DesktopWindowMotion::cancelMaximize(id);
    if (layout == Restore) {
        m_tileRequests.remove(id);
        if (found == m_restore.end() || found->bytes.size() != sizeof(WINDOWPLACEMENT))
            return false;
        WINDOWPLACEMENT place{};
        memcpy(&place, found->bytes.constData(), sizeof(place));
        place.flags |= WPF_ASYNCWINDOWPLACEMENT;
        if (!SetWindowPlacement(handle, &place))
            return false;
        m_restore.remove(id);
        return true;
    }
    if (found == m_restore.end()) {
        WINDOWPLACEMENT place{};
        place.length = sizeof(place);
        if (!GetWindowPlacement(handle, &place))
            return false;
        m_restore.insert(
            id, {process, QByteArray(reinterpret_cast<const char *>(&place), sizeof(place))});
    }
    if (layout == Fill) {
        m_tileRequests.remove(id);
        return DesktopWindowMotion::maximize(id) || ShowWindowAsync(handle, SW_MAXIMIZE);
    }
    const auto request = ++m_tileSerial;
    m_tileRequests.insert(id, request);
    positionTile(id, process, layout, request);
    return true;
#else
    return false;
#endif
}
void WindowModel::hideApplication(const QString &path, bool others) {
    if (path.isEmpty())
        return;
    for (const auto &w : m_windows) {
        const bool same = sameApp(w.executable, path);
        if ((others ? !same : same) && !w.minimized) {
            if (minimize(w.id))
                m_hidden.insert(w.id);
        }
    }
}
void WindowModel::restoreManagedWindow(quintptr id) {
    DesktopWindowMotion::cancelStageExit(id);
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    DWORD process = 0;
    const auto tracked = m_trackedWindows.constFind(id);
    const bool stageManaged = m_stageHidden.contains(id);
    // A stale iconic snapshot can clear m_pendingMinimize before the HWND handles the request.
    const bool stageMinimizeQueued = stageManaged && DesktopWindowMotion::stageNativeMinimizePending(id);
    if (GetWindowThreadProcessId(window, &process)
        && (tracked == m_trackedWindows.cend() || tracked->process == process)
        && (IsIconic(window) || m_pendingMinimize.contains(id) || stageMinimizeQueued)) {
        if (stageManaged)
            DesktopWindowMotion::setStageWindowMinimized(id, false, stageWorkspace().returnBounds.take(id));
        else
            ShowWindowAsync(window, SW_RESTORE);
    }
#endif
    m_pendingMinimize.remove(id);
}
void WindowModel::restoreHidden() {
#ifdef Q_OS_WIN
    const auto hidden = m_hidden | m_stageHidden;
    for (quintptr id : hidden)
        restoreManagedWindow(id);
#endif
    m_hidden.clear();
    m_stageHidden.clear();
}
const DesktopWindow *WindowModel::windowById(quintptr id) const {
    const auto found = std::find_if(m_windows.cbegin(), m_windows.cend(),
                                    [id](const auto &window) { return window.id == id; });
    return found == m_windows.cend() ? nullptr : &*found;
}

bool WindowModel::stageWindowMinimized(const DesktopWindow &window) const {
    return !m_stageHidden.contains(window.id)
        && (m_pendingMinimize.contains(window.id)
            || (window.minimized && !(m_stage && DesktopWindowMotion::stageNativeRestorePending(window.id))));
}

bool WindowModel::stageWindowAvailable(const DesktopWindow &window) const {
    return !m_hidden.contains(window.id) && !stageWindowMinimized(window);
}

bool WindowModel::stageFullscreen(const QString &display) const {
    const auto *window = windowById(stageSelection(display));
    return window && window->fullscreen && !stageDesktopVisible(display);
}

bool WindowModel::stageContentVisible(const QString &display) const {
    return stageDesktopVisible(display) || !stageSelection(display);
}

bool WindowModel::explicitStage(quintptr id) const {
    const auto &groups = stageWorkspace().groups;
    return std::any_of(groups.cbegin(), groups.cend(),
                       [id](const auto &group) { return group.contains(id); });
}

quintptr WindowModel::stageSelection(const QString &display) const {
    const auto valid = [this, &display](quintptr id) -> bool {
        const auto *window = windowById(id);
        return window && window->display == display && stageWindowAvailable(*window);
    };
    const auto saved = stageWorkspace().selections.value(display);
    if (valid(saved))
        return saved;
    if (valid(m_active))
        return m_active;
    const DesktopWindow *best = nullptr;
    const DesktopWindow *hidden = nullptr;
    for (const auto &window : m_windows) {
        if (window.display != display || !stageWindowAvailable(window))
            continue;
        auto *&candidate = m_stageHidden.contains(window.id) ? hidden : best;
        if (!candidate || window.activated > candidate->activated)
            candidate = &window;
    }
    if (best)
        return best->id;
    const auto *previous = windowById(saved);
    if (previous && previous->display == display && stageWindowMinimized(*previous))
        return 0;
    return hidden ? hidden->id : 0;
}

QSet<quintptr> WindowModel::stageGroup(quintptr selected) const {
    const auto *window = windowById(selected);
    if (!window || m_hidden.contains(selected))
        return {};
    if (window->fullscreen || stageWindowMinimized(*window))
        return {selected};
    for (const auto &group : stageWorkspace().groups) {
        if (!group.contains(selected))
            continue;
        QSet<quintptr> local;
        for (const auto &candidate : m_windows)
            if (candidate.display == window->display && group.contains(candidate.id)
                && stageWindowAvailable(candidate) && !candidate.fullscreen)
                local.insert(candidate.id);
        return local;
    }

    QSet<quintptr> group{selected};
    if (ShellPreferences::instance()->value("shell/stage/allWindows").toInt() == 0) {
        for (const auto &candidate : m_windows)
            if (candidate.display == window->display && sameStageApp(candidate, *window)
                && stageWindowAvailable(candidate) && !candidate.fullscreen && !explicitStage(candidate.id))
                group.insert(candidate.id);
    }
    return group;
}

QVector<quintptr> WindowModel::stageWindowCycle(quintptr id) const {
    const auto *window = windowById(id);
    if (!window || !stageWindowAvailable(*window) || window->fullscreen || explicitStage(id)
        || ShellPreferences::instance()->value("shell/stage/allWindows").toInt() != 1)
        return {};
    QVector<const DesktopWindow *> siblings;
    for (const auto &candidate : m_windows)
        if (candidate.display == window->display && sameStageApp(candidate, *window)
            && stageWindowAvailable(candidate) && !candidate.fullscreen && !explicitStage(candidate.id))
            siblings.append(&candidate);
    std::stable_sort(siblings.begin(), siblings.end(), [](const auto *a, const auto *b) {
        return a->activated > b->activated;
    });
    QVector<quintptr> cycle;
    for (const auto *sibling : siblings)
        cycle.append(sibling->id);
    return cycle;
}

QVector<QVector<DesktopWindow>> WindowModel::recentStageGroupsForDisplay(const QString &display,
                                                                       std::optional<quintptr> incoming) const {
    QVector<DesktopWindow> sorted;
    for (const auto &window : m_windows)
        if (window.display == display && !m_hidden.contains(window.id) && !window.fullscreen)
            sorted.append(window);
    std::stable_sort(sorted.begin(), sorted.end(), [this](const auto &a, const auto &b) {
        if (stageWindowMinimized(a) != stageWindowMinimized(b))
            return !stageWindowMinimized(a);
        return a.activated > b.activated;
    });
    if (!incoming) {
        const auto *pending = windowById(m_stageIncoming);
        if (pending && pending->display == display)
            incoming = pending->id;
        else if (m_stage && !stageDesktopVisible(display))
            incoming = stageSelection(display);
    }
    QSet<quintptr> used = stageGroup(incoming.value_or(0));
    QVector<QVector<DesktopWindow>> groups;
    for (const auto &w : sorted) {
        if (used.contains(w.id))
            continue;
        auto group = stageGroup(w.id);
        for (const auto id : stageWindowCycle(w.id))
            group.insert(id);
        group.subtract(used);
        QVector<DesktopWindow> pile;
        for (const auto &candidate : sorted)
            if (group.contains(candidate.id))
                pile.append(candidate);
        used.unite(group);
        if (!pile.isEmpty())
            groups.append(std::move(pile));
    }
    const auto order = stageWorkspace().stripOrder.value(display);
    if (!order.isEmpty()) {
        QHash<quintptr, qsizetype> positions;
        for (qsizetype i = 0; i < order.size(); ++i)
            positions.insert(order[i], i);
        const auto rank = [&positions, &order](const auto &group) {
            qsizetype position = order.size();
            for (const auto &member : group)
                position = qMin(position, positions.value(member.id, order.size()));
            return position;
        };
        std::stable_sort(groups.begin(), groups.end(), [this, &rank](const auto &a, const auto &b) {
            const bool aMinimized = stageWindowMinimized(a.first());
            const bool bMinimized = stageWindowMinimized(b.first());
            return aMinimized == bMinimized ? rank(a) < rank(b) : !aMinimized;
        });
    }
    return groups;
}

bool WindowModel::mergeStageRows(quintptr source, quintptr target) {
    const auto *from = windowById(source);
    const auto *into = windowById(target);
    if (!m_stage || !from || !into || source == target || from->display != into->display
        || !stageWorkspaceIsCurrent())
        return false;
    auto incoming = stageGroup(source);
    auto group = stageGroup(target);
    if (incoming.isEmpty() || group.isEmpty() || group.contains(source))
        return false;
    if (stageWindowMinimized(*from))
        m_stageHidden.insert(source);
    if (stageWindowMinimized(*into))
        m_stageHidden.insert(target);
    const auto rows = recentStageGroupsForDisplay(from->display);
    group.unite(incoming);
    auto &workspace = stageWorkspace();
    for (auto &other : workspace.groups)
        other.subtract(group);
    workspace.groups.removeIf([](const auto &other) { return other.isEmpty(); });
    workspace.groups.append(group);
    auto &order = workspace.stripOrder[from->display];
    order.clear();
    for (const auto &row : rows)
        for (const auto &member : row)
            if (!incoming.contains(member.id))
                order.append(member.id);
    emit changed();
    return true;
}

bool WindowModel::moveStageRow(quintptr source, quintptr target, bool after) {
    const auto *from = windowById(source);
    const auto *into = windowById(target);
    if (!m_stage || !from || !into || source == target || from->display != into->display
        || stageWindowMinimized(*from) != stageWindowMinimized(*into) || !stageWorkspaceIsCurrent())
        return false;
    auto groups = recentStageGroupsForDisplay(from->display);
    const auto contains = [](const auto &group, quintptr id) {
        return std::any_of(group.cbegin(), group.cend(), [id](const auto &member) { return member.id == id; });
    };
    const auto sourceRow = std::find_if(groups.cbegin(), groups.cend(), [&](const auto &group) {
        return contains(group, source);
    });
    if (sourceRow == groups.cend() || contains(*sourceRow, target))
        return false;
    const auto moving = groups.takeAt(sourceRow - groups.cbegin());
    const auto targetRow = std::find_if(groups.cbegin(), groups.cend(), [&](const auto &group) {
        return contains(group, target);
    });
    if (targetRow == groups.cend())
        return false;
    groups.insert(targetRow - groups.cbegin() + (after ? 1 : 0), moving);
    auto &order = stageWorkspace().stripOrder[from->display];
    order.clear();
    for (const auto &group : groups)
        for (const auto &member : group)
            order.append(member.id);
    emit changed();
    return true;
}

bool WindowModel::addToStageGroup(quintptr id, std::optional<QPoint> drop,
                                   const DesktopWindowMotion::StagePreviewSlices &preview) {
    const auto *window = windowById(id);
    if (!m_stage || !window || m_hidden.contains(id) || !stageWorkspaceIsCurrent())
        return false;
    const auto selected = stageSelection(window->display);
    const quint32 process = window->process;
    const bool userMinimized = stageWindowMinimized(*window);
#ifdef Q_OS_WIN
    if (drop && !preview.isEmpty() && IsIconic(reinterpret_cast<HWND>(id))) {
        const QRect destination = stageDropBounds(id, window->lastVisibleBounds, *drop);
        const auto workspace = m_stageWorkspaceId;
        const QPointer<WindowModel> self(this);
        if (!destination.isEmpty() && DesktopWindowMotion::restoreFromStage(id, destination, preview,
            [self, id, process, workspace, destination] {
                if (!self || !self->m_stage || self->m_stageWorkspaceId != workspace || !self->stageWorkspaceIsCurrent())
                    return;
                const auto *window = self->windowById(id);
                if (!window || window->process != process)
                    return;
                self->stageWorkspace().returnBounds.insert(id, destination);
                if (!self->addToStageGroup(id))
                    self->stageWorkspace().returnBounds.remove(id);
            }, ShellIcons::stageWindowIcon(window->executable, window->icon))) {
            emit changed();
            return true;
        }
    }
#else
    Q_UNUSED(preview);
#endif
    if (!selected || stageDesktopVisible(window->display)) {
        const bool activated = activate(id);
        if (activated && drop)
            positionStageDrop(id, process, *drop);
        return activated;
    }
    auto group = stageGroup(selected);
    const auto incoming = stageGroup(id);
    if (group.contains(id))
        return false;
    group.unite(incoming);
    if (userMinimized && !activate(id))
        return false;
    auto &groups = stageWorkspace().groups;
    for (auto &other : groups)
        other.subtract(group);
    groups.removeIf([](const auto &other) { return other.isEmpty(); });
    groups.append(std::move(group));
    if (!userMinimized)
        applyStage(selected);
    if (drop)
        positionStageDrop(id, process, *drop);
    emit changed();
    return true;
}

void WindowModel::positionStageDrop(quintptr id, quint32 process, QPoint drop, int attempts, quint64 sequence) {
#ifdef Q_OS_WIN
    if (!attempts) {
        sequence = ++m_stageDropSequence;
        m_pendingStageDrops.insert(id, sequence);
        if (auto previous = m_stageMoves.take(id))
            delete previous;
    } else if (m_pendingStageDrops.value(id) != sequence) {
        return;
    }

    const auto handle = reinterpret_cast<HWND>(id);
    DWORD current = 0;
    if (!m_stage || !GetWindowThreadProcessId(handle, &current) || current != process || IsZoomed(handle)) {
        m_pendingStageDrops.remove(id);
        return;
    }
    const bool restoring = DesktopWindowMotion::stageRestorePreviewVisible(id)
        || DesktopWindowMotion::stageNativeRestorePending(id);
    if (m_stageHidden.contains(id) && !restoring) {
        m_pendingStageDrops.remove(id);
        return;
    }
    if (IsIconic(handle) || m_stageHidden.contains(id)) {
        if (attempts < 40) {
            QTimer::singleShot(25, this, [this, id, process, drop, attempts, sequence] {
                positionStageDrop(id, process, drop, attempts + 1, sequence);
            });
        } else {
            m_pendingStageDrops.remove(id);
        }
        return;
    }
    m_pendingStageDrops.remove(id);
    RECT nativeBounds{};
    if (!GetWindowRect(handle, &nativeBounds))
        return;
    const QRect bounds(nativeBounds.left, nativeBounds.top,
                       nativeBounds.right - nativeBounds.left, nativeBounds.bottom - nativeBounds.top);
    const auto destination = stageDropBounds(id, bounds, drop);
    if (destination.isEmpty() || destination.topLeft() == bounds.topLeft())
        return;
    const auto move = [handle](const QPoint &point) {
        SetWindowPos(handle, nullptr, point.x(), point.y(), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    };
    const int duration = ShellMotion::duration("motion.windowOpenMs");
    if (!duration) {
        move(destination.topLeft());
        return;
    }
    auto *motion = new QVariantAnimation(this);
    m_stageMoves.insert(id, motion);
    motion->setStartValue(bounds.topLeft());
    motion->setEndValue(destination.topLeft());
    motion->setDuration(duration);
    motion->setEasingCurve(ShellMotion::curve("standard"));
    const auto workspace = m_stageWorkspaceId;
    connect(motion, &QVariantAnimation::valueChanged, this,
            [this, motion, id, process, handle, workspace, move](const QVariant &value) {
        DWORD owner = 0;
        const DWORD thread = GetWindowThreadProcessId(handle, &owner);
        GUITHREADINFO info{sizeof(info)};
        if (!m_stage || workspace != m_stageWorkspaceId || m_stageHidden.contains(id)
            || !thread || owner != process || IsIconic(handle) || IsZoomed(handle)
            || (GetGUIThreadInfo(thread, &info) && info.hwndMoveSize == handle)) {
            motion->stop();
            motion->deleteLater();
            return;
        }
        move(value.toPoint());
    });
    connect(motion, &QObject::destroyed, this, [this, id] {
        if (!m_stageMoves.value(id))
            m_stageMoves.remove(id);
    });
    motion->start(QAbstractAnimation::DeleteWhenStopped);
#else
    Q_UNUSED(id);
    Q_UNUSED(process);
    Q_UNUSED(drop);
    Q_UNUSED(attempts);
    Q_UNUSED(sequence);
#endif
}

QRect WindowModel::stageDropBounds(quintptr id, const QRect &bounds, QPoint drop) {
#ifdef Q_OS_WIN
    auto *screen = QGuiApplication::screenAt(drop);
    MONITORINFO monitor{sizeof(monitor)};
    const auto *native = screen ? screen->nativeInterface<QNativeInterface::QWindowsScreen>() : nullptr;
    const auto handle = reinterpret_cast<HWND>(id);
    if (bounds.isEmpty() || !native
        || native->handle() != MonitorFromWindow(handle, MONITOR_DEFAULTTONULL)
        || !GetMonitorInfoW(native->handle(), &monitor))
        return {};
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (GetWindowPlacement(handle, &placement) && (IsZoomed(handle) || (placement.flags & WPF_RESTORETOMAXIMIZED)))
        return bounds;
    const auto point = drop - screen->geometry().topLeft();
    const qreal scale = screen->devicePixelRatio();
    const LONG width = bounds.width();
    const LONG height = bounds.height();
    const LONG xmax = qMax(monitor.rcWork.left, monitor.rcWork.right - width);
    const LONG ymax = qMax(monitor.rcWork.top, monitor.rcWork.bottom - qRound(50 * scale));
    const LONG anchor = qRound(100 * scale);
    const LONG x = qBound(monitor.rcWork.left, monitor.rcMonitor.left + qRound(point.x() * scale)
                          - qMin(anchor, width / 2), xmax);
    const LONG y = qBound(monitor.rcWork.top, monitor.rcMonitor.top + qRound(point.y() * scale)
                          - qMin(anchor, height / 2), ymax);
    return QRect(QPoint(x, y), bounds.size());
#else
    Q_UNUSED(id);
    Q_UNUSED(bounds);
    Q_UNUSED(drop);
    return {};
#endif
}

const DesktopWindow *WindowModel::stageDropCandidate(quintptr id, const QString &display) const {
    const auto *window = windowById(id);
    if (!m_stage || !window || window->display != display || window->minimized || m_stageHidden.contains(id))
        return nullptr;
    return id == m_active || stageGroup(stageSelection(display)).contains(id) ? window : nullptr;
}

bool WindowModel::sendToStageStrip(quintptr id, const QString &display, const QRect &originalBounds) {
    const auto *window = stageDropCandidate(id, display);
    if (!window || !stageWorkspaceIsCurrent())
        return false;
    auto selected = stageSelection(display);
    auto group = stageGroup(selected);
    group.remove(id);

    const bool wasSelected = id == selected;
    if (wasSelected) {
        const DesktopWindow *next = nullptr;
        for (const auto &candidate : m_windows)
            if (group.contains(candidate.id) && stageWindowAvailable(candidate) && exists(candidate.id)
                && (!next || candidate.activated > next->activated))
                next = &candidate;
        selected = next ? next->id : 0;
    }
#ifdef Q_OS_WIN
    QRect returnBounds;
    const auto handle = reinterpret_cast<HWND>(id);
    // Save the restore position while the exit animation starts at the actual drop position.
    if (!originalBounds.isEmpty() && !IsZoomed(handle)) {
        const RECT original{originalBounds.left(), originalBounds.top(),
                            originalBounds.right() + 1, originalBounds.bottom() + 1};
        const auto monitor = MonitorFromWindow(handle, MONITOR_DEFAULTTONULL);
        POINT restore{original.left, original.top};
        if (MonitorFromRect(&original, MONITOR_DEFAULTTONULL) != monitor) {
            MONITORINFO target{sizeof(target)};
            RECT current{};
            if (monitor && GetMonitorInfoW(monitor, &target) && GetWindowRect(handle, &current)) {
                const auto &work = target.rcWork;
                restore.x = qBound(work.left, current.left, qMax(work.left, work.right - (current.right - current.left)));
                restore.y = qBound(work.top, current.top, qMax(work.top, work.bottom - (current.bottom - current.top)));
            }
        }
        returnBounds = QRect(QPoint(restore.x, restore.y), originalBounds.size());
    }
#endif
    auto &groups = stageWorkspace().groups;
    const auto previousGroups = groups;
    for (auto &other : groups) {
        other.remove(id);
        other.subtract(group);
    }
    groups.removeIf([](const auto &other) { return other.isEmpty(); });
    if (!group.isEmpty())
        groups.append(std::move(group));
    groups.append(QSet<quintptr>{id});

    QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> targets;
#ifdef Q_OS_WIN
    if (!returnBounds.isEmpty())
        stageWorkspace().returnBounds.insert(id, returnBounds);
    auto &order = stageWorkspace().stripOrder[display];
    order.removeAll(id);
    order.prepend(id);
    if (m_stageStripTarget)
        targets.insert(id, m_stageStripTarget(display, id, selected));
    // A window that could not be intercepted has already been minimized by Windows.
    if (IsIconic(handle)) {
        m_stageHidden.insert(id);
        DesktopWindowMotion::minimizeToStage(id, targets.value(id),
                                            ShellIcons::stageWindowIcon(window->executable, window->icon),
                                            window->lastVisibleBounds);
    }
#endif
    if (wasSelected && selected) {
        if (activateWindow(selected, targets))
            return true;
        m_stageHidden.remove(id);
        stageWorkspace().returnBounds.remove(id);
        groups = previousGroups;
        return false;
    }
    if (selected) {
        applyStage(selected, targets);
    } else {
        stageWorkspace().selections.insert(display, id);
        stageWorkspace().desktopDisplays.insert(display, StageDesktop::Parked);
        applyStagePlan(stagePlanForDisplay(display, 0), targets);
        emit stageDesktopChanged();
    }
    emit changed();
    return true;
}

bool WindowModel::removeFromStageGroup(quintptr id) {
    if (!stageWorkspaceIsCurrent())
        return false;
    auto &groups = stageWorkspace().groups;
    const auto group = std::find_if(groups.begin(), groups.end(), [id](const auto &entry) {
        return entry.size() > 1 && entry.contains(id);
    });
    if (group == groups.end())
        return false;
    group->remove(id);
    groups.append(QSet<quintptr>{id});
    if (m_stage)
        reconcileStages();
    emit changed();
    return true;
}

WindowModel::StagePlan WindowModel::stagePlan(quintptr selected) const {
    const auto *window = windowById(selected);
    return window ? stagePlanForDisplay(window->display, selected) : StagePlan{};
}

WindowModel::StagePlan WindowModel::stagePlanForDisplay(const QString &display, quintptr selected) const {
    StagePlan plan;
    const auto group = stageGroup(selected);
    for (const auto &window : m_windows) {
        if (window.display != display || m_hidden.contains(window.id))
            continue;
        const bool show = group.contains(window.id);
        if (show && m_stageHidden.contains(window.id))
            plan.restore.append(window.id);
        else if (!show && !stageWindowMinimized(window) && !m_stageHidden.contains(window.id)
                 && !m_pendingMinimize.contains(window.id))
            plan.minimize.append(window.id);
    }
    return plan;
}

void WindowModel::applyStagePlan(const StagePlan &plan,
                                const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets) {
#ifdef Q_OS_WIN
    for (const auto id : plan.restore)
        restoreStageMember(id);
    for (const auto id : plan.minimize)
        minimizeStageWindow(id, exitTargets.value(id), true);
#else
    Q_UNUSED(plan);
    Q_UNUSED(exitTargets);
#endif
}

void WindowModel::applyStage(quintptr selected,
                             const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets) {
    applyStagePlan(stagePlan(selected), exitTargets);
}

bool WindowModel::minimizeStageWindow(quintptr id, const DesktopWindowMotion::StagePreviewSlices &target,
                                      bool allowWithoutPreview) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    DWORD process = 0;
    const auto *source = windowById(id);
    const bool iconic = IsIconic(window);
    const bool restoreQueued = iconic && DesktopWindowMotion::stageNativeRestorePending(id);
    if (!source || !GetWindowThreadProcessId(window, &process) || source->process != process
        || (iconic && !restoreQueued) || m_stageHidden.contains(id) || m_pendingMinimize.contains(id))
        return false;

    DesktopWindowMotion::cancelMaximize(id);
    // The Dock's native hook must see stage ownership before the minimize is dispatched.
    m_stageHidden.insert(id);
    m_pendingMinimize.insert(id);
    // A restore already queued on the HWND must be followed by a minimize even
    // when enumeration still sees the window as iconic.
    const auto preview = target.isEmpty() && allowWithoutPreview
        ? stageMotionTarget(*source, stageDesktopVisible(source->display) ? 0 : stageSelection(source->display))
        : target;
    if ((!iconic && DesktopWindowMotion::minimizeToStage(id, preview,
                                                          ShellIcons::stageWindowIcon(source->executable, source->icon),
                                                          source->lastVisibleBounds))
        || ((restoreQueued || allowWithoutPreview) && DesktopWindowMotion::setStageWindowMinimized(id, true)))
        return true;
    m_stageHidden.remove(id);
    m_pendingMinimize.remove(id);
#else
    Q_UNUSED(id);
    Q_UNUSED(target);
    Q_UNUSED(allowWithoutPreview);
#endif
    return false;
}

DesktopWindowMotion::StagePreviewSlices WindowModel::stageMotionTarget(const DesktopWindow &window,
                                                                      quintptr selected, const QRect &dockAnchor) const {
    if (m_stageStripTarget) {
        auto target = m_stageStripTarget(window.display, window.id, selected);
        if (!target.isEmpty())
            return target;
    }
    if (!dockAnchor.isEmpty())
        return {{QRectF(), dockAnchor}};
    // Groups outside the strip's capacity still travel to its edge.
    for (const auto *screen : QGuiApplication::screens()) {
        if (stageDisplay(screen) != window.display)
            continue;
        const QRect area = screen->availableGeometry();
        const bool right = ShellPreferences::instance()->value("shell/dock/enabled").toBool()
            && ShellPreferences::instance()->value("shell/dock/position").toInt() == 1;
        const QSizeF size(qMin(120., area.width() * .12), qMin(80., area.height() * .12));
        const qreal x = right ? area.right() - size.width() - 14 : area.left() + 14;
        const qreal y = area.center().y() - size.height() / 2;
        return {{QRectF(), QRectF(QPointF(x, y), size)}};
    }
    return {};
}

void WindowModel::restoreStageMember(quintptr id, bool disabling) {
#ifdef Q_OS_WIN
    if (DesktopWindowMotion::stageRestorePreviewVisible(id))
        return;
    const auto *window = windowById(id);
    if (window && m_stageHidden.contains(id)) {
        const auto bounds = stageWorkspace().returnBounds.value(id, window->lastVisibleBounds);
        const auto preview = stageMotionTarget(*window, disabling ? stageSelection(window->display) : 0);
        const auto workspace = m_stageWorkspaceId;
        const QPointer<WindowModel> self(this);
        if (DesktopWindowMotion::restoreFromStage(id, bounds, preview, [self, id, workspace, disabling] {
                if (!self || !self->m_stageHidden.contains(id))
                    return;
                if (disabling) {
                    const QRect saved = self->m_stageWorkspaces[workspace].returnBounds.take(id);
                    DesktopWindowMotion::setStageWindowMinimized(id, false, saved);
                    self->m_pendingMinimize.remove(id);
                } else {
                    if (!self->m_stage || self->m_stageWorkspaceId != workspace)
                        return;
                    self->restoreManagedWindow(id);
                }
                self->m_stageHidden.remove(id);
                emit self->changed();
            }, ShellIcons::stageWindowIcon(window->executable, window->icon), disabling))
            return;
    }
    restoreManagedWindow(id);
    m_stageHidden.remove(id);
#else
    Q_UNUSED(id);
    Q_UNUSED(disabling);
#endif
}

void WindowModel::reconcileStages() {
    QSet<QString> displays;
    for (const auto &window : m_windows)
        displays.insert(window.display);
    const auto *incoming = windowById(m_stageIncoming);
    qint64 nextAdmission = 0;
    for (const auto &display : displays) {
        if (incoming && incoming->display == display)
            continue;
        const bool desktop = stageDesktopVisible(display);
        const auto selected = desktop ? 0 : stageSelection(display);
        if (!desktop && !selected)
            continue;
        if (selected)
            stageWorkspace().selections.insert(display, selected);
        auto plan = stagePlanForDisplay(display, selected);
        plan.minimize.removeIf([this, &nextAdmission](quintptr id) {
            const auto tracked = m_trackedWindows.constFind(id);
            const auto remaining = tracked == m_trackedWindows.cend() ? 0 : tracked->stageAdmission.remainingTime();
            if (remaining <= 0)
                return false;
            nextAdmission = nextAdmission ? qMin(nextAdmission, remaining) : remaining;
            return true;
        });
        applyStagePlan(plan);
    }
    if (nextAdmission)
        m_stageAdmission.start(int(nextAdmission));
    else
        m_stageAdmission.stop();
}

bool WindowModel::stageDesktopVisible() const {
    return !stageWorkspace().desktopDisplays.isEmpty();
}

bool WindowModel::stageDesktopVisible(const QString &display) const {
    return stageWorkspace().desktopDisplays.contains(display);
}

bool WindowModel::stageWallpaperVisible(const QString &display) const {
    return stageWorkspace().desktopDisplays.value(display, StageDesktop::Parked) == StageDesktop::Wallpaper;
}

void WindowModel::toggleStageDesktop(
    const QString &display, const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets) {
    if (!m_stage || !stageWorkspaceIsCurrent())
        return;
    auto &stage = stageWorkspace();
    if (stage.desktopDisplays.contains(display)) {
        const auto selected = stageSelection(display);
        if (selected && activate(selected))
            return;
        stage.desktopDisplays.remove(display);
    } else {
        if (const auto *incoming = windowById(m_stageIncoming); incoming && incoming->display == display) {
            m_stageIncoming = 0;
            DesktopWindowMotion::cancelStageRestores(0, true);
        }
        if (const auto selected = stageSelection(display))
            stage.selections.insert(display, selected);
        stage.desktopDisplays.insert(display, StageDesktop::Wallpaper);
        applyStagePlan(stagePlanForDisplay(display, 0), exitTargets);
    }
    emit stageDesktopChanged();
    emit changed();
}

void WindowModel::setStageEnabled(bool enabled) {
    if (m_stage == enabled)
        return;
    if (enabled)
        restoreWallpaperWindows();
    m_stage = enabled;
    m_pendingStageDrops.clear();
    const auto previousActive = m_active;
#ifdef Q_OS_WIN
    if (enabled)
        m_active = foldStageOwnedWindows(m_windows, m_active);
#endif
    if (m_nativeTakeover)
        updateNativeMinimizeWindows();
    m_stageIncoming = 0;
    DesktopWindowMotion::cancelStageRestores();
    if (enabled) {
        reconcileStages();
    } else {
        m_stageAdmission.stop();
        for (auto &tracked : m_trackedWindows)
            tracked.stageAdmission = {};
#ifdef Q_OS_WIN
        const auto hidden = m_stageHidden;
        for (const auto id : hidden)
            restoreStageMember(id, true);
#endif
        const bool desktopChanged = stageDesktopVisible();
        for (auto &saved : m_stageWorkspaces)
            saved.desktopDisplays.clear();
        if (desktopChanged)
            emit stageDesktopChanged();
    }
    if (previousActive != m_active)
        emit activeChanged(m_active);
    emit changed();
    if (!enabled && m_verify.isActive())
        refresh();
}
namespace {
#ifdef Q_OS_WIN
DesktopWindowMotion::StagePreviewSlices wallpaperTarget(const DesktopWindow& window, const QScreen* screen) {
    if (!screen)
        return {};
    const QRect work = screen->availableGeometry();
    MONITORINFO monitor{sizeof(monitor)};
    const HWND handle = reinterpret_cast<HWND>(window.id);
    if (!GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONULL), &monitor))
        return {};
    const qreal dpr = screen->devicePixelRatio();
    const auto bounds = window.lastVisibleBounds;
    const QPoint center = screen->geometry().topLeft() +
        QPoint(qRound((bounds.center().x() - monitor.rcMonitor.left) / dpr),
               qRound((bounds.center().y() - monitor.rcMonitor.top) / dpr));
    const bool left = center.x() < work.center().x();
    const qreal height = qBound(45., bounds.height() / dpr * .24, 130.);
    const qreal y = qBound(qreal(work.top()), center.y() - height / 2, qMax(qreal(work.top()), work.bottom() - height));
    return {{QRectF(), QRectF(left ? work.left() : work.right() - 1, y, 2, height)}};
}
#endif
}

void WindowModel::toggleWallpaper(QScreen* screen) {
#ifdef Q_OS_WIN
    if (!screen || m_stage)
        return;
    const QString display = stageDisplay(screen);
    if (m_wallpaperWindows.contains(display)) {
        restoreWallpaperWindows(display, true);
        return;
    }
    auto& hidden = m_wallpaperWindows[display];
    for (const auto& window : std::as_const(m_windows)) {
        if (window.display != display || window.minimized || m_hidden.contains(window.id)
            || m_pendingMinimize.contains(window.id) || DesktopWindowMotion::stageRestorePreviewVisible(window.id))
            continue;
        const auto handle = reinterpret_cast<HWND>(window.id);
        DWORD process = 0;
        if (!GetWindowThreadProcessId(handle, &process) || process != window.process
            || IsIconic(handle) || !IsWindowVisible(handle))
            continue;
        if (DesktopWindowMotion::minimizeToStage(window.id, wallpaperTarget(window, screen))
            || DesktopWindowMotion::setStageWindowMinimized(window.id, true))
            hidden.append(window);
    }
    if (hidden.isEmpty())
        m_wallpaperWindows.remove(display);
#else
    Q_UNUSED(screen);
#endif
}

void WindowModel::restoreWallpaperWindows(const QString& display, bool animate) {
#ifdef Q_OS_WIN
    const auto displays = display.isEmpty() ? m_wallpaperWindows.keys() : QStringList{display};
    for (const auto& name : displays) {
        const auto hidden = m_wallpaperWindows.take(name);
        const QScreen* screen = nullptr;
        for (const auto* candidate : QGuiApplication::screens())
            if (stageDisplay(candidate) == name)
                screen = candidate;
        for (const auto& window : hidden) {
            const HWND handle = reinterpret_cast<HWND>(window.id);
            DWORD process = 0;
            if (!GetWindowThreadProcessId(handle, &process) || process != window.process
                || (!IsIconic(handle) && !DesktopWindowMotion::stageNativeMinimizePending(window.id)))
                continue;
            const auto restore = [id = window.id, process] {
                DWORD owner = 0;
                if (GetWindowThreadProcessId(reinterpret_cast<HWND>(id), &owner) && owner == process)
                    DesktopWindowMotion::setStageWindowMinimized(id, false);
            };
            if (animate && DesktopWindowMotion::restoreFromStage(window.id, window.lastVisibleBounds,
                                                                 wallpaperTarget(window, screen), restore, {}, true))
                continue;
            DesktopWindowMotion::cancelStageExit(window.id);
            restore();
        }
    }
#else
    Q_UNUSED(display);
    Q_UNUSED(animate);
#endif
}

void WindowModel::showDesktop() {
#ifdef Q_OS_WIN
    const HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tray)
        PostMessageW(tray, WM_COMMAND, 419, 0);
#endif
}
bool WindowModel::desktopIconsVisible() {
#ifdef Q_OS_WIN
    const HWND list = desktopList();
    return list && IsWindowVisible(list);
#else
    return true;
#endif
}
void WindowModel::setDesktopIconsVisible(bool visible) {
#ifdef Q_OS_WIN
    const HWND list = desktopList();
    if (list)
        ShowWindowAsync(list, visible ? SW_SHOWNA : SW_HIDE);
#else
    Q_UNUSED(visible);
#endif
}

