#include "windowmodel.h"
#include "windowmotion.h"
#include "rendering/nativewindows.h"
#include "shellpreferences.h"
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
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shlobj.h>
#pragma comment(lib, "dwmapi.lib")
#endif
namespace {
bool sameApp(const QString &a, const QString &b) {
    const QString left = a == "builtin:settings" ? QCoreApplication::applicationFilePath() : a;
    const QString right = b == "builtin:settings" ? QCoreApplication::applicationFilePath() : b;
    return !left.isEmpty() && QDir::fromNativeSeparators(left).compare(
                                 QDir::fromNativeSeparators(right), Qt::CaseInsensitive) == 0;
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
HWND desktopList() {
    HWND found = nullptr;
    EnumWindows(
        [](HWND window, LPARAM output) -> BOOL {
            HWND view = FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr);
            if (view) {
                *reinterpret_cast<HWND *>(output) =
                    FindWindowExW(view, nullptr, L"SysListView32", nullptr);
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
    QVector<DesktopWindow> result;
#ifdef Q_OS_WIN
    struct Context {
        QVector<DesktopWindow> *out;
        HWND active;
        DWORD self;
        const QSet<quintptr> *owned;
    };
    Context context{&result, GetForegroundWindow(), GetCurrentProcessId(), &ownedWindows};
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
                CloseHandle(process);
            }
            RECT rect{};
            GetWindowRect(handle, &rect);
            w.bounds = QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
            w.minimized = IsIconic(handle);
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
#endif
    return result;
}
void WindowModel::resolveActiveWindow(QVector<DesktopWindow> &windows, quintptr foreground) {
    for (auto &window : windows) window.active = false;
#ifdef Q_OS_WIN
    // Resolve the nearest included native owner; dialogs do not become Dock entries.
    HWND focused = reinterpret_cast<HWND>(foreground);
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
    if (autoTrack) {
        m_verify.start();
        qApp->installEventFilter(this);
    }
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        auto snapshot = m_scan.result();
        bool shellForeground = false;
#ifdef Q_OS_WIN
        DWORD process = 0;
        const HWND foreground = GetForegroundWindow();
        GetWindowThreadProcessId(foreground, &process);
        resolveActiveWindow(snapshot, reinterpret_cast<quintptr>(foreground));
        shellForeground = process == GetCurrentProcessId();
#endif
        acceptSnapshot(std::move(snapshot), shellForeground);
        if (m_again) {
            m_again = false;
            QTimer::singleShot(50, this, &WindowModel::refresh);
        }
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == "shell/motion" && !ShellPreferences::instance()->motion())
                    DesktopWindowMotion::cancelAll(true);
                if (m_nativeTakeover && (key.isEmpty() || key == "shell/motion" || key == "shell/dock/enabled"
                    || key == "shell/dock/minimizeAnimation" || key == "shell/dock/nativeMinimize"))
                    updateNativeMinimizeWindows();
                if (key == "shell/stage/allWindows" && m_stage) {
                    applyStage(m_active);
                    emit changed();
                }
            });
    if (autoTrack)
        QTimer::singleShot(0, this, &WindowModel::refresh);
}
void WindowModel::acceptSnapshot(QVector<DesktopWindow> next, bool shellForeground) {
    quintptr active = 0;
    QHash<quintptr, const DesktopWindow *> previousWindows;
    for (const auto &window : m_windows)
        previousWindows.insert(window.id, &window);
    bool previousTargetValid = true;
    QSet<quintptr> live;
    for (auto &window : next) {
        if (window.process == QCoreApplication::applicationPid()) {
            for (auto *owned : QGuiApplication::topLevelWindows()) {
                if (owned->winId() == window.id && owned->property("desktopApplicationId").toString() == "builtin:finder") {
                    window.executable = QStringLiteral("builtin:finder");
                    window.icon = QImage(QStringLiteral(":/desktop/finder.png"));
                    break;
                }
            }
        }
        const auto *previous = previousWindows.value(window.id);
        if (previous && previous->process != window.process) {
            previousTargetValid &= m_active != window.id;
            m_recency.remove(window.id);
            m_restore.remove(window.id);
            m_tileRequests.remove(window.id);
            m_hidden.remove(window.id);
            m_stageHidden.remove(window.id);
            m_pendingMinimize.remove(window.id);
        }
        if (!window.minimized)
            window.lastVisibleBounds = window.bounds;
        else if (previous && previous->process == window.process)
            window.lastVisibleBounds = previous->lastVisibleBounds;
        live.insert(window.id);
        if (window.active) {
            active = window.id;
            if (active != m_active)
                m_recency[window.id] = QDateTime::currentMSecsSinceEpoch();
        }
        window.activated = m_recency.value(window.id);
    }
    for (auto it = m_recency.begin(); it != m_recency.end();)
        if (!live.contains(it.key()))
            it = m_recency.erase(it);
        else
            ++it;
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
    m_pendingMinimize.intersect(live);
    for (const auto &window : next)
        if (window.minimized)
            m_pendingMinimize.remove(window.id);
    m_hidden.intersect(live);
    m_stageHidden.intersect(live);
    // A shell menu temporarily takes foreground focus, so retain its target.
    // A desktop/other non-app foreground must clear that target instead.
    if (!active && shellForeground && previousTargetValid && live.contains(m_active))
        active = m_active;
    const bool activeChange = active != m_active || !previousTargetValid;
    m_windows = std::move(next);
    if (m_nativeTakeover)
        updateNativeMinimizeWindows();
    m_active = active;
    emit changed();
    if (activeChange) {
        emit activeChanged(active);
        if (m_stage && active)
            applyStage(active);
    }
}
WindowModel::~WindowModel() {
    setMinimizeTarget({});
    qApp->removeEventFilter(this);
    DesktopWindowMotion::cancelAll();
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
    m_scan.setFuture(QtConcurrent::run([owned] { return enumerate(owned); }));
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
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(id);
    if (!exists(id))
        return false;
    const bool restoredHidden = NativeWindows::restoreApplicationWindow(id);
    if (IsIconic(handle) || m_pendingMinimize.contains(id))
        ShowWindowAsync(handle, SW_RESTORE);
    else if (!restoredHidden && !IsWindowVisible(handle))
        ShowWindowAsync(handle, SW_SHOW);
    m_pendingMinimize.remove(id);
    if (m_stage)
        applyStage(id);
    SetForegroundWindow(handle);
    m_hidden.remove(id);
    m_recency[id] = QDateTime::currentMSecsSinceEpoch();
    refresh();
    return true;
#else
    return false;
#endif
}
bool WindowModel::activateFromDock(quintptr id, const QRect &dockItem, int dockPosition) {
    const auto *prefs = ShellPreferences::instance();
    if (!dockItem.isEmpty() &&
        prefs->value("shell/dock/minimizeAnimation").toInt() == DesktopWindowMotion::Genie) {
        const auto item = std::find_if(m_windows.cbegin(), m_windows.cend(),
                                       [id](const DesktopWindow &window) { return window.id == id; });
        const QRect lastBounds = item == m_windows.cend() ? QRect() : item->lastVisibleBounds;
        const QPointer<WindowModel> self(this);
        if (DesktopWindowMotion::restoreFromDock(id, lastBounds, dockItem, dockPosition, [self, id] {
                if (self)
                    self->activate(id);
            }))
            return true;
    }
    return activate(id);
}

void WindowModel::setMinimizeTarget(std::function<QRect(const QString &)> resolver, bool nativeTakeover) {
    m_minimizeTarget = std::move(resolver);
    if (!m_nativeTakeover && !nativeTakeover)
        return;
    m_nativeTakeover = nativeTakeover;
    updateNativeMinimizeWindows();
}

bool WindowModel::nativeMinimizeEnabled() const {
    const auto *prefs = ShellPreferences::instance();
    return m_nativeTakeover && m_minimizeTarget && prefs->motion()
        && prefs->value("shell/dock/enabled").toBool()
        && prefs->value("shell/dock/nativeMinimize").toBool()
        && prefs->value("shell/dock/minimizeAnimation").toInt() != 2;
}

void WindowModel::updateNativeMinimizeWindows() {
    if (!nativeMinimizeEnabled()) {
        DesktopWindowMotion::setNativeMinimizeWindows({});
        return;
    }
    QSet<WId> windows;
    for (const auto &window : m_windows)
        windows.insert(window.id);
    DesktopWindowMotion::setNativeMinimizeWindows(
        [this](WId id) { return nativeMinimizeStarted(id); }, windows);
}

bool WindowModel::nativeMinimizeStarted(quintptr id) {
    if (m_stageHidden.contains(id) || !nativeMinimizeEnabled())
        return false;
    const auto match = std::find_if(m_windows.cbegin(), m_windows.cend(),
                                   [id](const DesktopWindow &window) { return window.id == id; });
    if (match == m_windows.cend() || match->minimized)
        return false;
    const auto *prefs = ShellPreferences::instance();
    return DesktopWindowMotion::animateNativeMinimize(id, match->bounds, m_minimizeTarget(match->executable),
        prefs->value("shell/dock/minimizeAnimation").toInt(), prefs->value("shell/dock/position").toInt());
}

bool WindowModel::minimize(quintptr id) {
#ifdef Q_OS_WIN
    if (!exists(id))
        return false;
    auto *prefs = ShellPreferences::instance();
    const int style = prefs->value("shell/dock/minimizeAnimation").toInt();
    if (prefs->motion() && style != 2 &&
        (!nativeMinimizeEnabled() || !DesktopWindowMotion::isNativeMinimizeAttached(id))) {
        QString executable;
        for (const auto &w : m_windows)
            if (w.id == id) {
                executable = w.executable;
                break;
            }
        const QRect target = m_minimizeTarget ? m_minimizeTarget(executable) : QRect{};
        if (DesktopWindowMotion::minimize(id, target, style, prefs->value("shell/dock/position").toInt())) {
            m_pendingMinimize.insert(id);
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
        return ShowWindowAsync(handle, SW_MAXIMIZE);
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
#ifdef Q_OS_WIN
    if (exists(id) && (IsIconic(reinterpret_cast<HWND>(id)) || m_pendingMinimize.contains(id)))
        ShowWindowAsync(reinterpret_cast<HWND>(id), SW_RESTORE);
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
WindowModel::StagePlan WindowModel::stagePlan(quintptr selected) const {
    StagePlan plan;
    QString app;
    for (const auto &w : m_windows)
        if (w.id == selected) {
            app = w.executable;
            break;
        }
    if (app.isEmpty())
        return plan;
    const bool all = ShellPreferences::instance()->value("shell/stage/allWindows").toInt() == 0;
    for (const auto &w : m_windows) {
        const bool show = w.id == selected || (all && sameApp(w.executable, app));
        if (show && m_stageHidden.contains(w.id))
            plan.restore.append(w.id);
        else if (!show && !w.minimized && !m_stageHidden.contains(w.id))
            plan.minimize.append(w.id);
    }
    return plan;
}
void WindowModel::applyStage(quintptr selected) {
#ifdef Q_OS_WIN
    for (const auto id : m_pendingMinimize.values())
        if (exists(id) && IsIconic(reinterpret_cast<HWND>(id)))
            m_pendingMinimize.remove(id);
    const auto plan = stagePlan(selected);
    for (const auto id : plan.restore) {
        restoreManagedWindow(id);
        m_stageHidden.remove(id);
    }
    for (const auto id : plan.minimize) {
        if (exists(id) && !IsIconic(reinterpret_cast<HWND>(id))) {
            if (ShowWindowAsync(reinterpret_cast<HWND>(id), SW_MINIMIZE)) {
                m_stageHidden.insert(id);
                m_pendingMinimize.insert(id);
            }
        }
    }
#endif
}
void WindowModel::setStageEnabled(bool enabled) {
    if (m_stage == enabled)
        return;
    m_stage = enabled;
    if (enabled)
        applyStage(m_active);
    else {
#ifdef Q_OS_WIN
        for (const auto id : std::as_const(m_stageHidden))
            restoreManagedWindow(id);
#endif
        m_stageHidden.clear();
    }
    emit changed();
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
        ShowWindow(list, visible ? SW_SHOW : SW_HIDE);
#else
    Q_UNUSED(visible);
#endif
}

