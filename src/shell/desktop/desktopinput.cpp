#include "desktopinput.h"
#include "shell/notifications/notificationstore.h"
#include "shell/controls/systemcontrols.h"
#include "shell/settings/shellpreferences.h"
#include "shell/windows/windowmodel.h"
#include <QApplication>
#include <QCursor>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QWindow>
#include <QtMath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <algorithm>
#include <commctrl.h>
#include <iterator>
#include <windowsx.h>
#endif
namespace {
DesktopInput *current = nullptr;
#ifdef Q_OS_WIN
LRESULT CALLBACK dockRawMouseWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto *create = reinterpret_cast<const CREATESTRUCTW *>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (message == WM_INPUT) {
        const auto *handler = reinterpret_cast<const std::function<void(QPoint)> *>(
            GetWindowLongPtrW(window, GWLP_USERDATA));
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (handler && *handler
            && GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT,
                               &input, &size, sizeof(RAWINPUTHEADER)) == sizeof(RAWINPUT)
            && input.header.dwType == RIM_TYPEMOUSE
            && !(input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            const auto &mouse = input.data.mouse;
            if (mouse.lLastX || mouse.lLastY)
                (*handler)(QPoint(mouse.lLastX, mouse.lLastY));
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void CALLBACK moveHook(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (!current || object != OBJID_WINDOW)
        return;
    const auto id = reinterpret_cast<quintptr>(window);
    if (event == EVENT_SYSTEM_MOVESIZESTART)
        current->startWindowMove(id);
    else if (event == EVENT_SYSTEM_MOVESIZEEND)
        current->movedWindow(id);
}
LRESULT CALLBACK mouseHook(int code, WPARAM type, LPARAM data) {
    if (code == HC_ACTION && current) {
        const auto *info = reinterpret_cast<MSLLHOOKSTRUCT *>(data);
        static POINT press{};
        static HWND pressWindow = nullptr;
        if (type == WM_LBUTTONDOWN) {
            press = info->pt;
            // A popup owns this click even if USER32 reports Explorer behind it.
            pressWindow = QApplication::activePopupWidget() ? nullptr : WindowFromPoint(press);
        }
        if (type == WM_LBUTTONUP && pressWindow && std::exchange(pressWindow, nullptr) == WindowFromPoint(info->pt)
            && qAbs(press.x - info->pt.x) <= GetSystemMetrics(SM_CXDRAG)
            && qAbs(press.y - info->pt.y) <= GetSystemMetrics(SM_CYDRAG)) {
            const auto *prefs = ShellPreferences::instance();
            const int policy = prefs->value("shell/desktop/clickWallpaper").toInt();
            if (policy == 1 || (policy == 2 && prefs->value("shell/stage/enabled").toBool())) {
                HWND window = WindowFromPoint(info->pt);
                wchar_t name[128]{};
                GetClassNameW(window, name, 128);
                const QString klass = QString::fromWCharArray(name);
                const HWND root = GetAncestor(window, GA_ROOT);
                wchar_t rootName[32]{};
                GetClassNameW(root, rootName, 32);
                const QString host = QString::fromWCharArray(rootName);
                const bool desktop = root == GetShellWindow() || host == "WorkerW" || host == "Progman";
                if (desktop && (klass == "SysListView32" || klass == "SHELLDLL_DefView"
                                || klass == "WorkerW" || klass == "Progman")) {
                    const auto *screen = QGuiApplication::screenAt(QCursor::pos());
                    const QString action = QStringLiteral("wallpaper:") + WindowModel::stageDisplay(screen);
                    if (klass != "SysListView32")
                        current->invoke(action);
                    else {
                        QPointer<DesktopInput> guard(current);
                        QTimer::singleShot(35, current, [guard, window, action] {
                            if (!guard || !IsWindow(window))
                                return;
                            DWORD_PTR selected = 1;
                            if (SendMessageTimeoutW(window, LVM_GETSELECTEDCOUNT, 0, 0,
                                                    SMTO_ABORTIFHUNG, 10, &selected) &&
                                selected == 0)
                                guard->invoke(action);
                        });
                    }
                }
            }
        }
        if (type == WM_LBUTTONDOWN) {
            static HWND last = nullptr;
            static DWORD time = 0;
            static POINT point{};
            HWND window = WindowFromPoint(info->pt);
            DWORD pid = 0;
            GetWindowThreadProcessId(window, &pid);
            const int behavior =
                ShellPreferences::instance()->value("shell/windows/titleDoubleClick").toInt();
            if (behavior && pid != GetCurrentProcessId()) {
                const bool twice = window == last && info->time - time <= GetDoubleClickTime() &&
                                   qAbs(info->pt.x - point.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                                   qAbs(info->pt.y - point.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
                DWORD_PTR hit = 0;
                if (twice &&
                    SendMessageTimeoutW(window, WM_NCHITTEST, 0, MAKELPARAM(info->pt.x, info->pt.y),
                                        SMTO_ABORTIFHUNG, 10, &hit) &&
                    hit == HTCAPTION) {
                    time = 0;
                    if (behavior == 1)
                        current->invoke("minimizeId:" +
                                        QString::number(reinterpret_cast<quintptr>(window)));
                    return 1;
                }
            }
            last = window;
            time = info->time;
            point = info->pt;
        }
    }
    return CallNextHookEx(nullptr, code, type, data);
}
constexpr DWORD notificationModifierKeys[] = {
    VK_LWIN, VK_RWIN, VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU
};
constexpr unsigned notificationWindowsKeys = 0x03;
unsigned notificationModifiers = 0;
bool notificationKeyHeld = false;

void initializeNotificationModifiers() {
    notificationModifiers = 0;
    for (unsigned index = 0; index < std::size(notificationModifierKeys); ++index)
        if (GetAsyncKeyState(int(notificationModifierKeys[index])) & 0x8000)
            notificationModifiers |= 1u << index;
}

LRESULT CALLBACK notificationKeyHook(int code, WPARAM type, LPARAM data) {
    if (code == HC_ACTION && current) {
        const auto *key = reinterpret_cast<const KBDLLHOOKSTRUCT *>(data);
        // Low-level events arrive before Windows updates the asynchronous key state.
        const auto *begin = std::begin(notificationModifierKeys);
        const auto *end = std::end(notificationModifierKeys);
        const auto *modifier = std::find(begin, end, key->vkCode);
        if (modifier != end) {
            const unsigned mask = 1u << (modifier - begin);
            if (key->flags & LLKHF_UP)
                notificationModifiers &= ~mask;
            else
                notificationModifiers |= mask;
        }
        const bool nativeRequest = (key->flags & LLKHF_INJECTED) &&
                                   key->dwExtraInfo == SystemControls::nativeNotificationShortcutTag;
        if (key->vkCode == 'N' && !nativeRequest) {
            if (type == WM_KEYUP || type == WM_SYSKEYUP) {
                if (std::exchange(notificationKeyHeld, false))
                    return 1;
            } else if (type == WM_KEYDOWN || type == WM_SYSKEYDOWN) {
                if (notificationKeyHeld)
                    return 1;
                if (notificationModifiers && !(notificationModifiers & ~notificationWindowsKeys)) {
                    notificationKeyHeld = true;
                    // Prevent Win key release from opening Start after consuming the chord.
                    INPUT release{};
                    release.type = INPUT_KEYBOARD;
                    release.ki.wVk = 0xff;
                    release.ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(1, &release, sizeof(release));
                    current->invoke(QStringLiteral("notifications"));
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, type, data);
}
int nativeKey(int key) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return 'A' + key - Qt::Key_A;
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return '0' + key - Qt::Key_0;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        return VK_F1 + key - Qt::Key_F1;
    switch (key) {
    case Qt::Key_Space:
        return VK_SPACE;
    case Qt::Key_Up:
        return VK_UP;
    case Qt::Key_Down:
        return VK_DOWN;
    case Qt::Key_Left:
        return VK_LEFT;
    case Qt::Key_Right:
        return VK_RIGHT;
    case Qt::Key_Tab:
        return VK_TAB;
    case Qt::Key_Escape:
        return VK_ESCAPE;
    default:
        return 0;
    }
}
#endif
} // namespace

bool DesktopInput::isPromotedTouch() {
#ifdef Q_OS_WIN
    // The native extra info marks mouse messages promoted from a touchscreen.
    return (quintptr(GetMessageExtraInfo()) & 0xffffff80u) == 0xff515780u;
#else
    return false;
#endif
}

bool DesktopInput::isDirectTouch(const QMouseEvent *event) {
    return event->pointingDevice()->type() == QInputDevice::DeviceType::TouchScreen
        || (event->source() == Qt::MouseEventSynthesizedBySystem && isPromotedTouch());
}

DesktopInput::DesktopInput(std::function<void(const QString &)> action,
                           std::function<void(const QString &)> error, QObject *parent)
    : QObject(parent), m_action(std::move(action)), m_error(std::move(error)) {
    current = this;
    qApp->installNativeEventFilter(this);
    m_corners.setInterval(80);
    m_corners.setTimerType(Qt::CoarseTimer);
    connect(&m_corners, &QTimer::timeout, this, &DesktopInput::checkCorners);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("shell/shortcuts/") || key.startsWith("shell/corners/") ||
                    key.startsWith("shell/windows/") || key.startsWith("shell/desktop/") ||
                    key == "shell/overview/topEdge" || key == "shell/stage/enabled" ||
                    key == NotificationStore::takeOverSetting)
                    applyPreferences();
            });
#ifdef Q_OS_WIN
    connect(qApp, &QGuiApplication::screenAdded, this, &DesktopInput::updateRawMouseRegistration);
    connect(qApp, &QGuiApplication::screenRemoved, this, &DesktopInput::updateRawMouseRegistration);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == "shell/dock/enabled" || key == "shell/display")
                    updateRawMouseRegistration();
            });
#endif
    m_stageDragTimer.setTimerType(Qt::PreciseTimer);
    m_stageDragTimer.setInterval(16);
    connect(&m_stageDragTimer, &QTimer::timeout, this, [this] {
#ifdef Q_OS_WIN
        if (!IsWindow(reinterpret_cast<HWND>(m_movingWindow))) {
            m_movingWindow = 0;
            clearStageDrag();
            return;
        }
#endif
        if (!m_stageDrag) {
            m_stageDragTimer.stop();
            return;
        }
        if (!movingStageBounds().isEmpty())
            m_stageDrag(m_movingWindow, QCursor::pos());
        else
            m_stageDrag(0, {});
    });
    applyPreferences();
}
DesktopInput::~DesktopInput() {
    unregisterKeys();
    qApp->removeNativeEventFilter(this);
#ifdef Q_OS_WIN
    stopRawMouse();
    if (m_moveHook)
        UnhookWinEvent(reinterpret_cast<HWINEVENTHOOK>(m_moveHook));
    if (m_mouseHook)
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_mouseHook));
    if (m_notificationKeyHook) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_notificationKeyHook));
        notificationKeyHeld = false;
    }
#endif
    if (current == this)
        current = nullptr;
}
void DesktopInput::setDockPointerMotionHandler(std::function<void(QPoint)> handler) {
    m_dockPointerMotion = std::move(handler);
#ifdef Q_OS_WIN
    updateRawMouseRegistration();
#endif
}

#ifdef Q_OS_WIN
void DesktopInput::updateRawMouseRegistration() {
    const auto *prefs = ShellPreferences::instance();
    const bool needed = m_dockPointerMotion && QGuiApplication::screens().size() > 1
        && prefs->value("shell/dock/enabled", true).toBool()
        && prefs->value("shell/display").toString().isEmpty();
    if (!needed) {
        stopRawMouse();
        return;
    }
    if (m_rawMouseReceiver)
        return;
    WNDCLASSW type{};
    type.lpfnWndProc = dockRawMouseWindow;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"macdowsOS.Dock.RawMouse";
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    const HWND receiver = CreateWindowExW(0, type.lpszClassName, nullptr, 0, 0, 0, 0, 0,
                                         HWND_MESSAGE, nullptr, type.hInstance, &m_dockPointerMotion);
    if (!receiver)
        return;
    RAWINPUTDEVICE mouse{0x01, 0x02, RIDEV_INPUTSINK, receiver};
    if (RegisterRawInputDevices(&mouse, 1, sizeof(mouse)))
        m_rawMouseReceiver = reinterpret_cast<quintptr>(receiver);
    else
        DestroyWindow(receiver);
}

void DesktopInput::stopRawMouse() {
    if (!m_rawMouseReceiver)
        return;
    RAWINPUTDEVICE mouse{0x01, 0x02, RIDEV_REMOVE, nullptr};
    RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
    DestroyWindow(reinterpret_cast<HWND>(std::exchange(m_rawMouseReceiver, 0)));
}
#endif

void DesktopInput::unregisterKeys() {
#ifdef Q_OS_WIN
    for (auto it = m_keys.cbegin(); it != m_keys.cend(); ++it)
        UnregisterHotKey(nullptr, it.key());
#endif
    m_keys.clear();
}
void DesktopInput::applyPreferences() {
    auto *prefs = ShellPreferences::instance();
    QStringList shortcuts;
    for (const auto &action : QStringList{"search", "control", "overview", "notifications"})
        shortcuts.append(prefs->value("shell/shortcuts/" + action).toString());
    const bool keysChanged = !m_keysInitialized || shortcuts != m_shortcuts;
    QStringList errors = m_shortcutErrors;
#ifdef Q_OS_WIN
    if (keysChanged) {
        unregisterKeys();
        m_shortcuts = shortcuts;
        m_keysInitialized = true;
        errors.clear();
        int index = 0;
        for (const auto &pair :
             QList<QPair<QString, QString>>{{"search", "search"},
                                            {"control", "panel:control"},
                                            {"overview", "overview"},
                                            {"notifications", "notifications"}}) {
            const QString text = prefs->value("shell/shortcuts/" + pair.first).toString();
            if (text.isEmpty()) {
                ++index;
                continue;
            }
            const QKeySequence sequence(text);
            if (sequence.count() != 1) {
                ++index;
                errors << QStringLiteral("无效快捷键：%1").arg(text);
                continue;
            }
            const auto combination = sequence[0];
            const auto mods = combination.keyboardModifiers();
            const int key = nativeKey(combination.key());
            UINT modifiers = MOD_NOREPEAT;
            if (mods.testFlag(Qt::ControlModifier))
                modifiers |= MOD_CONTROL;
            if (mods.testFlag(Qt::AltModifier))
                modifiers |= MOD_ALT;
            if (mods.testFlag(Qt::ShiftModifier))
                modifiers |= MOD_SHIFT;
            if (mods.testFlag(Qt::MetaModifier))
                modifiers |= MOD_WIN;
            const int id = 0x6200 + index++;
            if (key && modifiers != MOD_NOREPEAT && RegisterHotKey(nullptr, id, modifiers, key))
                m_keys.insert(id, pair.second);
            else
                errors << QStringLiteral("快捷键 %1 被占用或不受支持").arg(text);
        }
        m_shortcutErrors = errors;
    }
    const bool moves = prefs->value("shell/windows/tileEdges").toBool() ||
                       prefs->value("shell/windows/tileTop").toBool() ||
                       prefs->value("shell/windows/tileModifier").toBool() ||
                       prefs->value("shell/overview/topEdge").toBool() ||
                       prefs->value("shell/stage/enabled").toBool();
    if (moves && !m_moveHook)
        m_moveHook = reinterpret_cast<quintptr>(
            SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, moveHook,
                            0, 0, WINEVENT_OUTOFCONTEXT));
    else if (!moves && m_moveHook) {
        UnhookWinEvent(reinterpret_cast<HWINEVENTHOOK>(m_moveHook));
        m_moveHook = 0;
        m_movingWindow = 0;
    }
    if (!prefs->value("shell/stage/enabled").toBool())
        clearStageDrag();
    // Windows waits for low-level hook callbacks on the installing thread.
    // A breakpoint suspends that thread along with the rest of this process.
    const bool allowLowLevelHooks = !IsDebuggerPresent();
    const int wallpaper = prefs->value("shell/desktop/clickWallpaper").toInt();
    const bool wallpaperClick = wallpaper == 1
        || (wallpaper == 2 && prefs->value("shell/stage/enabled").toBool());
    const bool mouse = allowLowLevelHooks
        && (wallpaperClick || prefs->value("shell/windows/titleDoubleClick").toInt() != 0);
    if (mouse && !m_mouseHook)
        m_mouseHook = reinterpret_cast<quintptr>(
            SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0));
    else if (!mouse && m_mouseHook) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_mouseHook));
        m_mouseHook = 0;
    }
    const bool takeOver = prefs->value(NotificationStore::takeOverSetting, true).toBool();
    const bool notificationShortcut = allowLowLevelHooks && takeOver;
    if (notificationShortcut && !m_notificationKeyHook) {
        initializeNotificationModifiers();
        m_notificationKeyHook = reinterpret_cast<quintptr>(
            SetWindowsHookExW(WH_KEYBOARD_LL, notificationKeyHook, GetModuleHandleW(nullptr), 0));
        if (!m_notificationKeyHook)
            qWarning("Could not register the notification center shortcut (Win32 error %lu)", GetLastError());
    } else if (!notificationShortcut && m_notificationKeyHook) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_notificationKeyHook));
        m_notificationKeyHook = 0;
        notificationKeyHeld = false;
    }
#endif
    bool corners = false;
    for (int i = 0; i < 4; ++i)
        corners |= prefs->value(QString("shell/corners/%1").arg(i)).toInt() != 0;
    if (corners)
        m_corners.start();
    else
        m_corners.stop();
    qApp->setProperty("desktopShortcutErrors", errors.join('\n'));
    if (keysChanged && !errors.isEmpty() && m_error)
        m_error(errors.join('\n'));
}
void DesktopInput::invoke(const QString &action) {
    QTimer::singleShot(0, this, [this, action] { m_action(action); });
}
void DesktopInput::startWindowMove(quintptr id) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    DWORD process = 0;
    if (!GetWindowThreadProcessId(window, &process))
        return;
    if (process == GetCurrentProcessId()) {
        if (!ShellPreferences::instance()->value("shell/stage/enabled").toBool())
            return;
        const auto own = QGuiApplication::topLevelWindows();
        if (std::none_of(own.cbegin(), own.cend(), [id](QWindow *candidate) {
                return candidate->property("desktopApplicationWindow").toBool() &&
                       candidate->isVisible() && candidate->winId() == id;
            }))
            return;
    }
    RECT bounds{};
    clearStageDrag();
    m_movingWindow = 0;
    if (GetWindowRect(window, &bounds)) {
        m_movingWindow = id;
        m_moveStart = QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
        if (m_stageDrag && ShellPreferences::instance()->value("shell/stage/enabled").toBool())
            m_stageDragTimer.start();
    }
#endif
}

QRect DesktopInput::movingStageBounds() const {
#ifdef Q_OS_WIN
    RECT native{};
    if (m_movingWindow && GetWindowRect(reinterpret_cast<HWND>(m_movingWindow), &native)) {
        const QRect bounds(native.left, native.top, native.right - native.left, native.bottom - native.top);
        if (bounds.size() == m_moveStart.size() && bounds.topLeft() != m_moveStart.topLeft())
            return bounds;
    }
#endif
    return {};
}

void DesktopInput::clearStageDrag() {
    if (!m_stageDragTimer.isActive())
        return;
    m_stageDragTimer.stop();
    if (m_stageDrag)
        m_stageDrag(0, {});
}

void DesktopInput::movedWindow(quintptr id) {
#ifdef Q_OS_WIN
    auto *prefs = ShellPreferences::instance();
    const bool tracked = m_movingWindow == id;
    if (tracked) {
        const auto end = movingStageBounds();
        m_movingWindow = 0;
        const bool accepted = !end.isEmpty() && m_stageDrop
            && m_stageDrop(id, QCursor::pos(), m_moveStart, end.x() - m_moveStart.x());
        clearStageDrag();
        if (accepted)
            return;
    }
    POINT cursor{};
    if (!GetCursorPos(&cursor))
        return;
    HWND window = reinterpret_cast<HWND>(id);
    if (!IsWindow(window))
        return;
    DWORD process = 0;
    if (!GetWindowThreadProcessId(window, &process) || process == GetCurrentProcessId())
        return;
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST),
                         reinterpret_cast<LPMONITORINFO>(&info)))
        return;
    qreal scale = GetDpiForWindow(window) / 96.;
    const QString device = QString::fromWCharArray(info.szDevice);
    for (const auto *screen : QGuiApplication::screens()) {
        if (screen->name().compare(device, Qt::CaseInsensitive) == 0) {
            scale = screen->devicePixelRatio();
            break;
        }
    }
    const bool alt =
        prefs->value("shell/windows/tileModifier").toBool() && (GetAsyncKeyState(VK_MENU) & 0x8000);
    const QRect bounds(info.rcMonitor.left, info.rcMonitor.top,
                       info.rcMonitor.right - info.rcMonitor.left,
                       info.rcMonitor.bottom - info.rcMonitor.top);
    const EdgePolicy policy{prefs->value("shell/windows/tileEdges").toBool(),
                            prefs->value("shell/windows/tileTop").toBool(), alt,
                            prefs->value("shell/overview/topEdge").toBool()};
    const auto gesture = edgeGesture(QPoint(cursor.x, cursor.y), bounds, scale, policy);
    if (gesture == EdgeGesture::Overview)
        invoke("overview");
    else if (gesture != EdgeGesture::None)
        invoke("tileId:" + QString::number(id) + ":" + QString::number(int(gesture)));
#endif
}
DesktopInput::EdgeGesture DesktopInput::edgeGesture(QPoint cursor, QRect bounds, qreal scale,
                                                    EdgePolicy policy) {
    if (bounds.isEmpty() || !bounds.contains(cursor))
        return EdgeGesture::None;
    if (!qIsFinite(scale) || scale <= 0)
        scale = 1;
    const int limit = qMin(bounds.width(), bounds.height());
    const int threshold = qMax(1, qRound(qMin(qreal(limit), 14 * scale)));
    if (cursor.y() < bounds.top() + threshold) {
        if (policy.overview)
            return EdgeGesture::Overview;
        if (policy.alt || policy.top)
            return EdgeGesture::Maximize;
    }
    if (policy.alt || policy.sides) {
        if (cursor.x() < bounds.left() + threshold)
            return EdgeGesture::Left;
        if (cursor.x() > bounds.right() - threshold)
            return EdgeGesture::Right;
    }
    return EdgeGesture::None;
}

int DesktopInput::cornerAt(QPoint cursor, const QVector<QRect> &screens) {
    for (const auto &rect : screens) {
        if (!rect.contains(cursor))
            continue;
        const bool left = cursor.x() <= rect.left() + 2;
        const bool right = cursor.x() >= rect.right() - 2;
        const bool top = cursor.y() <= rect.top() + 2;
        const bool bottom = cursor.y() >= rect.bottom() - 2;
        if (left && top)
            return 0;
        if (right && top)
            return 1;
        if (left && bottom)
            return 2;
        if (right && bottom)
            return 3;
    }
    return -1;
}
void DesktopInput::checkCorners() {
    QVector<QRect> screens;
    for (auto *screen : QGuiApplication::screens())
        screens.append(screen->geometry());
    trackCorner(cornerAt(QCursor::pos(), screens));
}
void DesktopInput::trackCorner(int corner) {
    if (corner != m_corner) {
        m_corner = corner;
        m_dwell.restart();
        return;
    }
    if (corner < 0 || !m_dwell.isValid() || m_dwell.elapsed() < 350 ||
        (m_cooldown.isValid() && m_cooldown.elapsed() < 1400))
        return;
    const int choice =
        ShellPreferences::instance()->value(QString("shell/corners/%1").arg(corner)).toInt();
    const QStringList actions = {
        "", "search", "panel:control", "notifications", "showDesktop", "overview", "power:lock"};
    if (choice > 0 && choice < actions.size()) {
        invoke(actions[choice]);
        m_cooldown.restart();
        m_dwell.invalidate();
    }
}
bool DesktopInput::nativeEventFilter(const QByteArray &, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    auto *event = static_cast<MSG *>(message);
    if (event->message == WM_HOTKEY && m_keys.contains(int(event->wParam))) {
        invoke(m_keys.value(int(event->wParam)));
       *result = 0;
        return true;
    }
#else
    Q_UNUSED(message);
    Q_UNUSED(result);
#endif
    return false;
}
