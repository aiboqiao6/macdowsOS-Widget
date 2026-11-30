#include "WindowsIntegration.h"
#include "FileLocations.h"
#include "NativeShell.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMap>
#include <QScopedValueRollback>
#include <QSet>
#include <QUrl>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <Windows.h>
#include <shlobj.h>
#include <exdisp.h>
#include <servprov.h>
#include <wrl/client.h>
#include <iterator>
#include <optional>
#include <utility>

namespace {
const QString verb = QStringLiteral("macdowsOSFiles");
const QStringList classes = {QStringLiteral("Directory"), QStringLiteral("Drive")};

using Microsoft::WRL::ComPtr;

bool explorerWindow(HWND hwnd)
{
    wchar_t name[64]{};
    return IsWindowVisible(hwnd) && IsWindowEnabled(hwnd) && !GetWindow(hwnd, GW_OWNER)
        && GetClassNameW(hwnd, name, int(std::size(name)))
        && (wcscmp(name, L"CabinetWClass") == 0 || wcscmp(name, L"ExploreWClass") == 0);
}

ExplorerWindowState::Presentation explorerPresentation(HWND hwnd)
{
    if (IsIconic(hwnd))
        return ExplorerWindowState::Presentation::Minimized;
    if (IsZoomed(hwnd))
        return ExplorerWindowState::Presentation::Maximized;
    return ExplorerWindowState::Presentation::Normal;
}

BOOL CALLBACK collectTabHosts(HWND child, LPARAM parameter)
{
    wchar_t name[64]{};
    if (GetClassNameW(child, name, int(std::size(name))) && wcscmp(name, L"ShellTabWindowClass") == 0)
        reinterpret_cast<QSet<HWND> *>(parameter)->insert(child);
    return TRUE;
}

QSet<HWND> tabHosts(HWND frame)
{
    QSet<HWND> tabs;
    EnumChildWindows(frame, collectTabHosts, reinterpret_cast<LPARAM>(&tabs));
    return tabs;
}

ComPtr<IShellBrowser> shellBrowser(IWebBrowser2 *browser)
{
    ComPtr<IServiceProvider> provider;
    ComPtr<IShellBrowser> shell;
    if (SUCCEEDED(browser->QueryInterface(IID_PPV_ARGS(&provider))))
        provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&shell));
    return shell;
}

// An engaged empty path represents Explorer Home or Quick Access.
std::optional<QString> explorerLocation(IWebBrowser2 *browser, IShellView *view)
{
    ComPtr<IFolderView> folderView;
    ComPtr<IPersistFolder2> folder;
    PIDLIST_ABSOLUTE id = nullptr;
    // The active view owns the selection. Use its folder identity during navigation,
    // when IWebBrowser2 can still advertise the previous location.
    if (!view)
        return std::nullopt;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&folderView)))
        || FAILED(folderView->GetFolder(IID_PPV_ARGS(&folder))) || FAILED(folder->GetCurFolder(&id)) || !id) {
        BSTR location = nullptr;
        const HRESULT locationResult = browser->get_LocationURL(&location);
        const QString url = location ? QString::fromWCharArray(location, int(SysStringLen(location))) : QString{};
        SysFreeString(location);
        if (SUCCEEDED(locationResult)) {
            const QUrl parsed(url);
            const QString path = parsed.isLocalFile() ? parsed.toLocalFile() : QDir::fromNativeSeparators(url);
            if (QDir::isAbsolutePath(path) && QFileInfo(path).isDir())
                return path;
        }
        return std::nullopt;
    }
    PWSTR path = nullptr;
    const HRESULT filesystem = SHGetNameFromIDList(id, SIGDN_FILESYSPATH, &path);
    const QString local = SUCCEEDED(filesystem) ? QString::fromWCharArray(path) : QString{};
    CoTaskMemFree(path);
    if (!local.isEmpty()) {
        CoTaskMemFree(id);
        return QFileInfo(local).isDir() ? std::optional<QString>(local) : std::nullopt;
    }
    path = nullptr;
    SHGetNameFromIDList(id, SIGDN_DESKTOPABSOLUTEPARSING, &path);
    const QString parsingName = path ? QString::fromWCharArray(path).toLower() : QString{};
    CoTaskMemFree(path);
    CoTaskMemFree(id);
    if (parsingName == QStringLiteral("::{20d04fe0-3aea-1069-a2d8-08002b30309d}"))
        return FileLocations::computerUrl();
    if (parsingName == QStringLiteral("::{645ff040-5081-101b-9f08-00aa002f954e}"))
        return FileLocations::trashUrl();
    if (parsingName == QStringLiteral("::{679f85cb-0220-4080-b29b-5540cc05aab6}")
        || parsingName == QStringLiteral("::{f874310e-b6b7-47dc-bc84-b9e6b38f5903}"))
        return QString{};
    return std::nullopt;
}

std::optional<QStringList> selectedFileUrls(IShellView *view, bool recycleBin)
{
    if (!view)
        return std::nullopt;

    ComPtr<IFolderView2> folder;
    ComPtr<IShellItemArray> selection;
    const HRESULT folderResult = view->QueryInterface(IID_PPV_ARGS(&folder));
    const HRESULT selectionResult = SUCCEEDED(folderResult) ? folder->GetSelection(FALSE, &selection) : folderResult;
    if (selectionResult == S_FALSE)
        return QStringList{};

    DWORD count = 0;
    if (FAILED(selectionResult) || !selection || FAILED(selection->GetCount(&count))) {
        // Some Explorer views expose an empty selection only through ItemCount.
        ComPtr<IFolderView> folderView;
        int selectedCount = 0;
        if (SUCCEEDED(view->QueryInterface(IID_PPV_ARGS(&folderView)))
            && folderView->ItemCount(SVGIO_SELECTION, &selectedCount) == S_OK && selectedCount == 0)
            return QStringList{};
        return std::nullopt;
    }

    QStringList urls;
    for (DWORD index = 0; index < count; ++index) {
        ComPtr<IShellItem> item;
        if (FAILED(selection->GetItemAt(index, &item)) || !item)
            return std::nullopt;

        if (recycleBin) {
            const QString key = NativeShell::trashItemKey(item.Get());
            if (key.isEmpty())
                return std::nullopt;
            urls.append(key);
            continue;
        }
        PWSTR path = nullptr;
        const HRESULT pathResult = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
        const QString localPath = SUCCEEDED(pathResult) && path ? QString::fromWCharArray(path) : QString{};
        CoTaskMemFree(path);
        // Closing the source would discard any selected item Finder cannot represent.
        if (localPath.isEmpty())
            return std::nullopt;
        urls.append(QUrl::fromLocalFile(localPath).toString());
    }
    return urls;
}

struct ExplorerFrame {
    QSet<HWND> hosts;
    QSet<HWND> represented;
    ExplorerWindowState state;
    std::optional<qsizetype> focusedTab;
    HWND focus = nullptr;
    bool complete = true;

    bool ready() const {
        const bool single = state.tabs.size() == 1 && hosts.size() <= 1;
        return complete && !state.tabs.isEmpty() &&
            (single || (represented == hosts && state.tabs.size() == hosts.size()));
    }
};

struct ExplorerScan {
    QMap<quintptr, ExplorerFrame> frames;
    QSet<quintptr> live;
    bool complete = false;
};

ExplorerScan scanExplorerWindows()
{
    ExplorerScan result;
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment))
        return result;
    {
        ComPtr<IShellWindows> windows;
        long count = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows)))
            && SUCCEEDED(windows->get_Count(&count))) {
            result.complete = true;
            for (long index = 0; index < count; ++index) {
                VARIANT entry{};
                entry.vt = VT_I4;
                entry.lVal = index;
                ComPtr<IDispatch> dispatch;
                ComPtr<IWebBrowser2> browser;
                SHANDLE_PTR handle = 0;
                if (windows->Item(entry, &dispatch) != S_OK || !dispatch || FAILED(dispatch.As(&browser))
                    || FAILED(browser->get_HWND(&handle)))
                    continue;
                const HWND hwnd = reinterpret_cast<HWND>(handle);
                if (!hwnd)
                    continue;
                const auto id = quintptr(hwnd);
                if (!IsWindowVisible(hwnd))
                    continue;
                result.live.insert(id);
                if (!explorerWindow(hwnd))
                    continue;
                auto &frame = result.frames[id];
                if (!frame.state.sourceWindow) {
                    frame.state.sourceWindow = id;
                    frame.state.presentation = explorerPresentation(hwnd);
                    frame.hosts = tabHosts(hwnd);
                    GUITHREADINFO gui{sizeof(GUITHREADINFO)};
                    if (GetGUIThreadInfo(GetWindowThreadProcessId(hwnd, nullptr), &gui))
                        frame.focus = gui.hwndFocus;
                }
                VARIANT_BOOL busy = VARIANT_FALSE;
                if (SUCCEEDED(browser->get_Busy(&busy)) && busy == VARIANT_TRUE) {
                    frame.complete = false;
                    continue;
                }
                const auto shell = shellBrowser(browser.Get());
                ComPtr<IShellView> view;
                HWND host = nullptr;
                if (shell) {
                    shell->GetWindow(&host);
                    shell->QueryActiveShellView(&view);
                }
                if (!frame.hosts.contains(host) && view) {
                    HWND viewWindow = nullptr;
                    if (SUCCEEDED(view->GetWindow(&viewWindow))) {
                        for (HWND parent = viewWindow; parent && parent != hwnd; parent = GetParent(parent)) {
                            if (!frame.hosts.contains(parent)) continue;
                            host = parent;
                            break;
                        }
                    }
                }
                const auto path = explorerLocation(browser.Get(), view.Get());
                if (!path || (frame.hosts.size() > 1 && (!frame.hosts.contains(host) || frame.represented.contains(host)))) {
                    frame.complete = false;
                    continue;
                }
                const auto selection = selectedFileUrls(view.Get(), *path == FileLocations::trashUrl());
                if (!selection) {
                    frame.complete = false;
                    continue;
                }
                if (host && IsWindowVisible(host))
                    frame.state.activeTab = frame.state.tabs.size();
                if (host && frame.focus && (frame.focus == host || IsChild(host, frame.focus)))
                    frame.focusedTab = frame.state.tabs.size();
                frame.represented.insert(host);
                frame.state.tabs.append({*path, *selection});
            }
        }
    }
    CoUninitialize();
    return result;
}

struct Value {
    bool exists = false;
    DWORD type = REG_SZ;
    QByteArray data;
};

LSTATUS readDefault(const QString &path, Value &value)
{
    HKEY key = nullptr;
    LSTATUS status = RegOpenKeyExW(HKEY_CURRENT_USER, path.toStdWString().c_str(), 0, KEY_QUERY_VALUE, &key);
    if (status == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (status != ERROR_SUCCESS) return status;
    DWORD size = 0;
    status = RegQueryValueExW(key, nullptr, nullptr, &value.type, nullptr, &size);
    if (status == ERROR_SUCCESS) {
        value.data.resize(size);
        status = RegQueryValueExW(key, nullptr, nullptr, &value.type,
                                 reinterpret_cast<BYTE *>(value.data.data()), &size);
        value.exists = status == ERROR_SUCCESS;
        value.data.resize(size);
    }
    RegCloseKey(key);
    return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
}

QString asString(const Value &value)
{
    if (!value.exists || value.type != REG_SZ || value.data.size() % sizeof(wchar_t)) return {};
    QString result = QString::fromWCharArray(reinterpret_cast<const wchar_t *>(value.data.constData()),
                                           value.data.size() / sizeof(wchar_t));
    while (result.endsWith(QChar(0))) result.chop(1);
    return result;
}

LSTATUS writeDefault(const QString &path, const Value &value)
{
    HKEY key = nullptr;
    LSTATUS status = value.exists
        ? RegCreateKeyExW(HKEY_CURRENT_USER, path.toStdWString().c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr)
        : RegOpenKeyExW(HKEY_CURRENT_USER, path.toStdWString().c_str(), 0, KEY_SET_VALUE, &key);
    if (!value.exists && status == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (status != ERROR_SUCCESS) return status;
    status = value.exists
        ? RegSetValueExW(key, nullptr, 0, value.type, reinterpret_cast<const BYTE *>(value.data.constData()), value.data.size())
        : RegDeleteValueW(key, nullptr);
    RegCloseKey(key);
    return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
}

struct FolderMenuTarget {
    QString shellClass;
    QString argument;
    bool revealFile = false;
};

const FolderMenuTarget folderMenuTargets[] = {
    {QStringLiteral("Directory"), QStringLiteral("%1")},
    {QStringLiteral("Directory\\Background"), QStringLiteral("%V")},
    {QStringLiteral("Drive"), QStringLiteral("%V")},
    {QStringLiteral("*"), QStringLiteral("%1"), true},
};
const auto folderMenuSuffix = QStringLiteral("\\shell\\macdowsOS.Desktop.OpenInFinder");
const auto commandSuffix = QStringLiteral("\\command");

QString folderMenuPath(const QString &root, const FolderMenuTarget &target)
{
    return root + QLatin1Char('\\') + target.shellClass + folderMenuSuffix;
}

QString folderMenuCommand(const FolderMenuTarget &target)
{
    const auto executable = QLatin1Char('"') + QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    if (target.revealFile)
        return executable + QStringLiteral("\" --reveal \"") + target.argument + QLatin1Char('"');
    // The final dot prevents a trailing path separator from escaping the closing quote.
    return executable + QStringLiteral("\" --open \"") + target.argument + QStringLiteral("\\.\"");
}

LSTATUS writeRegistryString(HKEY key, const wchar_t *name, const QString &value)
{
    const auto wide = value.toStdWString();
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(wide.c_str()),
                          DWORD((wide.size() + 1) * sizeof(wchar_t)));
}

LSTATUS registerFolderMenu(const QString &path, const QString &expected, const QString &label,
                           bool &created)
{
    HKEY key = nullptr;
    DWORD disposition = 0;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, path.toStdWString().c_str(), 0, nullptr, 0,
                                    KEY_SET_VALUE | KEY_CREATE_SUB_KEY, nullptr, &key, &disposition);
    if (status != ERROR_SUCCESS)
        return status;
    created = disposition == REG_CREATED_NEW_KEY;
    if (created) {
        status = writeRegistryString(key, nullptr, label);
        if (status == ERROR_SUCCESS)
            status = writeRegistryString(key, L"MultiSelectModel", QStringLiteral("Single"));
        if (status == ERROR_SUCCESS) {
            HKEY command = nullptr;
            status = RegCreateKeyExW(key, L"command", 0, nullptr, 0, KEY_SET_VALUE,
                                     nullptr, &command, nullptr);
            if (status == ERROR_SUCCESS) {
                status = writeRegistryString(command, nullptr, expected);
                RegCloseKey(command);
            }
        }
    } else {
        Value command;
        status = readDefault(path + commandSuffix, command);
        if (status == ERROR_SUCCESS && asString(command) != expected)
            status = ERROR_ALREADY_EXISTS;
    }
    RegCloseKey(key);
    return status;
}
}

WindowsIntegration::WindowsIntegration(QObject *parent)
    : WindowsIntegration(QStringLiteral("Software\\Classes"),
          QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/windows-integration.ini"), parent) {}

WindowsIntegration::WindowsIntegration(const QString &classesRoot, const QString &backupFile, QObject *parent)
    : QObject(parent), m_classesRoot(classesRoot), m_backupFile(backupFile) {}

WindowsIntegration *WindowsIntegration::instance()
{
    static auto *integration = new WindowsIntegration(QCoreApplication::instance());
    return integration;
}

void WindowsIntegration::startExplorerRouting(std::function<ExplorerWindowActivation(const ExplorerWindowState &)> prepareWindow)
{
    ++m_routingGeneration;
    m_observedWindows.clear();
    m_routedWindows.clear();
    m_prepareWindow = std::move(prepareWindow);
    m_explorerTimer.setInterval(350);
    m_explorerTimer.setTimerType(Qt::CoarseTimer);
    connect(&m_explorerTimer, &QTimer::timeout, this, &WindowsIntegration::routeExplorerWindows,
            Qt::UniqueConnection);
    if (m_prepareWindow && m_enabled)
        m_explorerTimer.start();
    else
        m_explorerTimer.stop();
}

bool WindowsIntegration::matchesExplorerFrame(const ExplorerWindowState &state)
{
    const auto hwnd = reinterpret_cast<HWND>(state.sourceWindow);
    if (!explorerWindow(hwnd) || explorerPresentation(hwnd) != state.presentation)
        return false;
    QSet<quintptr> hosts;
    for (const auto host : tabHosts(hwnd))
        hosts.insert(quintptr(host));
    return hosts == state.nativeTabs;
}

void WindowsIntegration::finishExplorerHandoffs()
{
    QList<ExplorerWindowActivation> completed;
    bool waiting = false;
    for (auto it = m_routedWindows.begin(); it != m_routedWindows.end();) {
        if (!it->closeQueued || !it->activate) {
            ++it;
            continue;
        }
        if (!IsWindowVisible(reinterpret_cast<HWND>(it.key()))) {
            completed.append(std::move(it->activate));
            it = m_routedWindows.erase(it);
            continue;
        }
        if (it->closeDeadline.hasExpired())
            it->activate = {};
        else
            waiting = true;
        ++it;
    }
    if (!enabled() && !waiting) {
        m_routedWindows.clear();
        m_explorerTimer.stop();
    }
    for (const auto &activate : completed)
        activate();
}

void WindowsIntegration::routeExplorerWindows()
{
    if (m_routing)
        return;
    {
        QScopedValueRollback routing(m_routing, true);
        finishExplorerHandoffs();
    }
    if (m_scanPending || !m_prepareWindow || !enabled())
        return;
    const auto generation = m_routingGeneration;
    m_scanPending = true;
    auto *watcher = new QFutureWatcher<ExplorerScan>(this);
    connect(watcher, &QFutureWatcher<ExplorerScan>::finished, this, [this, watcher, generation] {
        const auto scan = watcher->result();
        watcher->deleteLater();
        m_scanPending = false;
        if (!scan.complete || generation != m_routingGeneration || !m_prepareWindow || !enabled())
            return;
        const auto prepareWindow = m_prepareWindow;
        QScopedValueRollback routing(m_routing, true);
        m_routedWindows.removeIf([&scan](auto it) {
            // Closing windows can disappear from IShellWindows before their HWND is hidden.
            return !(it->closeQueued && it->activate) && !scan.live.contains(it.key());
        });
        const auto previous = std::exchange(m_observedWindows, {});
        for (auto it = scan.frames.cbegin(); it != scan.frames.cend(); ++it) {
            const HWND hwnd = reinterpret_cast<HWND>(it.key());
            if (generation != m_routingGeneration)
                break;
            if (!it->ready() || !explorerWindow(hwnd) || tabHosts(hwnd) != it->hosts
                || explorerPresentation(hwnd) != it->state.presentation)
                continue;
            auto state = it->state;
            if (it->focusedTab)
                state.activeTab = *it->focusedTab;
            // The Shell can publish a new folder before applying a requested selection.
            // Wait for the next scan to confirm the directory, selection, and active tab.
            for (const auto host : it->hosts)
                state.nativeTabs.insert(quintptr(host));
            const auto observed = previous.constFind(it.key());
            const bool stable = observed != previous.cend() && *observed == state;
            m_observedWindows.insert(it.key(), state);
            auto routed = m_routedWindows.find(it.key());
            if (routed != m_routedWindows.end()) {
                if (routed->closeQueued && routed->activate)
                    continue;
                if (!(routed->state == state)) {
                    m_routedWindows.erase(routed);
                    routed = m_routedWindows.end();
                }
            }
            if (!stable)
                continue;
            if (routed == m_routedWindows.end()) {
                auto activate = prepareWindow(state);
                if (generation != m_routingGeneration)
                    break;
                if (activate)
                    m_routedWindows.insert(it.key(), {state, std::move(activate)});
                // Keep the prepared Finder hidden until a newer snapshot
                // confirms the source tabs, folder, selection and window state.
                continue;
            }
            if (routed->closeQueued || !matchesExplorerFrame(state)
                || !PostMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0))
                continue;
            routed->closeQueued = true;
            routed->closeDeadline = QDeadlineTimer(5000);
        }
    });
    watcher->setFuture(QtConcurrent::run(scanExplorerWindows));
}

bool WindowsIntegration::applyStartupDefault()
{
    const QSettings settings(m_backupFile, QSettings::IniFormat);
    if (!setEnabled(settings.value(QStringLiteral("autoTakeover"), true).toBool()))
        return false;
    return !folderMenuEnabled() || setFolderMenuEnabled(true);
}

bool WindowsIntegration::folderMenuEnabled() const
{
    for (const auto &target : folderMenuTargets) {
        Value command;
        const QString path = folderMenuPath(m_classesRoot, target);
        if (readDefault(path + commandSuffix, command) == ERROR_SUCCESS
            && asString(command) == folderMenuCommand(target))
            return true;
    }
    return false;
}

bool WindowsIntegration::setFolderMenuEnabled(bool enabled)
{
    m_lastError.clear();
    QStringList createdPaths;
    bool changed = false;
    LSTATUS status = ERROR_SUCCESS;
    for (const auto &target : folderMenuTargets) {
        const QString path = folderMenuPath(m_classesRoot, target);
        const QString expected = folderMenuCommand(target);
        Value command;
        LSTATUS result = readDefault(path + commandSuffix, command);
        if (result == ERROR_SUCCESS) {
            const bool owned = asString(command) == expected;
            if (enabled && !owned) {
                bool created = false;
                const QString label = target.revealFile ? tr("在访达中显示") : tr("在访达中打开");
                result = registerFolderMenu(path, expected, label, created);
                if (created) {
                    createdPaths.append(path);
                    changed = true;
                }
            } else if (!enabled && owned) {
                result = RegDeleteTreeW(HKEY_CURRENT_USER, path.toStdWString().c_str());
                changed |= result == ERROR_SUCCESS;
                if (result == ERROR_FILE_NOT_FOUND)
                    result = ERROR_SUCCESS;
            }
        }
        if (result != ERROR_SUCCESS && status == ERROR_SUCCESS)
            status = result;
        if (enabled && status != ERROR_SUCCESS)
            break;
    }
    if (status != ERROR_SUCCESS) {
        for (const auto &path : createdPaths)
            RegDeleteTreeW(HKEY_CURRENT_USER, path.toStdWString().c_str());
    }
    if (changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (status == ERROR_ALREADY_EXISTS)
        m_lastError = tr("文件夹菜单已由其他安装登记。请使用该安装关闭入口后重试。");
    else if (status != ERROR_SUCCESS)
        m_lastError = tr("无法更新 Windows 文件右键菜单。");
    emit stateChanged();
    return status == ERROR_SUCCESS;
}

bool WindowsIntegration::canRestore() const
{
    const QSettings settings(m_backupFile, QSettings::IniFormat);
    return settings.value(QStringLiteral("active"), false).toBool();
}

bool WindowsIntegration::setEnabled(bool enable)
{
    m_lastError.clear();
    const bool hadLegacyAssociations = canRestore();
    if (hadLegacyAssociations && !restoreLegacyAssociations()) {
        emit stateChanged();
        return false;
    }
    if (hadLegacyAssociations)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);

    if (enable && !QCoreApplication::instance()->property("finderActivationReady").toBool()) {
        m_lastError = tr("Desktop 的文件夹打开服务不可用，请重启后重试。");
        emit stateChanged();
        return false;
    }

    QSettings settings(m_backupFile, QSettings::IniFormat);
    if (settings.value(QStringLiteral("autoTakeover"), true).toBool() != enable) {
        settings.setValue(QStringLiteral("autoTakeover"), enable);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            m_lastError = tr("无法保存文件资源管理器接管设置。");
            emit stateChanged();
            return false;
        }
    }
    if (m_enabled != enable)
        ++m_routingGeneration;
    m_enabled = enable;
    if (!enable) {
        m_observedWindows.clear();
        // A close already posted to Explorer cannot be withdrawn.
        m_routedWindows.removeIf([](auto it) { return !it->closeQueued || !it->activate; });
        if (m_routedWindows.isEmpty())
            m_explorerTimer.stop();
    } else if (m_prepareWindow && !m_explorerTimer.isActive()) {
        m_explorerTimer.start();
    }
    emit stateChanged();
    return true;
}

bool WindowsIntegration::restoreLegacyAssociations()
{
    QSettings backup(m_backupFile, QSettings::IniFormat);
    if (!canRestore()) return true;
    const QString savedCommand = backup.value(QStringLiteral("command")).toString();
    for (const QString &name : classes) {
        const QString shell = m_classesRoot + QLatin1Char('\\') + name + QStringLiteral("\\shell");
        const QString handler = shell + QLatin1Char('\\') + verb;
        Value current, currentCommand;
        if (readDefault(shell, current) != ERROR_SUCCESS
            || readDefault(handler + QStringLiteral("\\command"), currentCommand) != ERROR_SUCCESS) {
            m_lastError = tr("无法读取 Windows 打开方式，请稍后重试恢复。");
            return false;
        }
        const bool ownsHandler = !currentCommand.exists
            || (!savedCommand.isEmpty() && asString(currentCommand) == savedCommand);
        // Preserve changes made to the association after Desktop registered its verb.
        if (ownsHandler && asString(current) == verb) {
            const Value previous = {backup.value(name + QStringLiteral("/exists")).toBool(),
                backup.value(name + QStringLiteral("/type")).toUInt(),
                backup.value(name + QStringLiteral("/data")).toByteArray()};
            if (writeDefault(shell, previous) != ERROR_SUCCESS) {
                m_lastError = tr("无法恢复 Windows 打开方式，请重试。");
                return false;
            }
        }
        if (ownsHandler) {
            const LSTATUS status = RegDeleteTreeW(HKEY_CURRENT_USER, handler.toStdWString().c_str());
            if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
                m_lastError = tr("无法移除接管菜单，请重试恢复。");
                return false;
            }
        }
    }
    for (const QString &name : classes)
        backup.remove(name);
    backup.remove(QStringLiteral("command"));
    backup.remove(QStringLiteral("active"));
    backup.sync();
    if (backup.status() != QSettings::NoError) {
        m_lastError = tr("原有打开方式已恢复，但无法清理备份，请重试。");
        return false;
    }
    return true;
}


