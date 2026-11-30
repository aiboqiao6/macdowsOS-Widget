#include "desktopinput.h"
#include "shellpreferences.h"
#include <QApplication>
#include <QCursor>
#include <QKeySequence>
#include <QPointer>
#include <QScreen>
#include <QtMath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <commctrl.h>
#include <windowsx.h>
#endif
namespace {
DesktopInput *current = nullptr;
#ifdef Q_OS_WIN
void CALLBACK moveHook(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (current && event == EVENT_SYSTEM_MOVESIZEEND && object == OBJID_WINDOW)
        current->movedWindow(reinterpret_cast<quintptr>(window));
}
LRESULT CALLBACK mouseHook(int code, WPARAM type, LPARAM data) {
    if (code == HC_ACTION && current) {
        const auto *info = reinterpret_cast<MSLLHOOKSTRUCT *>(data);
        if (type == WM_LBUTTONUP) {
            const auto *prefs = ShellPreferences::instance();
            const int policy = prefs->value("shell/desktop/clickWallpaper").toInt();
            if (policy == 1 || (policy == 2 && prefs->value("shell/stage/enabled").toBool())) {
                HWND window = WindowFromPoint(info->pt);
                wchar_t name[128]{};
                GetClassNameW(window, name, 128);
                const QString klass = QString::fromWCharArray(name);
                if (klass == "SysListView32" || klass == "WorkerW" || klass == "Progman") {
                    if (klass != "SysListView32")
                        current->invoke("showDesktop");
                    else {
                        QPointer<DesktopInput> guard(current);
                        QTimer::singleShot(35, current, [guard, window] {
                            if (!guard || !IsWindow(window))
                                return;
                            DWORD_PTR selected = 1;
                            if (SendMessageTimeoutW(window, LVM_GETSELECTEDCOUNT, 0, 0,
                                                    SMTO_ABORTIFHUNG, 10, &selected) &&
                                selected == 0)
                                guard->invoke("showDesktop");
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
                    key == "shell/overview/topEdge")
                    applyPreferences();
            });
    applyPreferences();
}
DesktopInput::~DesktopInput() {
    unregisterKeys();
    qApp->removeNativeEventFilter(this);
#ifdef Q_OS_WIN
    if (m_moveHook)
        UnhookWinEvent(reinterpret_cast<HWINEVENTHOOK>(m_moveHook));
    if (m_mouseHook)
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_mouseHook));
#endif
    if (current == this)
        current = nullptr;
}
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
                       prefs->value("shell/overview/topEdge").toBool();
    if (moves && !m_moveHook)
        m_moveHook = reinterpret_cast<quintptr>(
            SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, moveHook,
                            0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS));
    else if (!moves && m_moveHook) {
        UnhookWinEvent(reinterpret_cast<HWINEVENTHOOK>(m_moveHook));
        m_moveHook = 0;
    }
    const bool mouse = prefs->value("shell/desktop/clickWallpaper").toInt() != 0 ||
                       prefs->value("shell/windows/titleDoubleClick").toInt() != 0;
    if (mouse && !m_mouseHook)
        m_mouseHook = reinterpret_cast<quintptr>(
            SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0));
    else if (!mouse && m_mouseHook) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(m_mouseHook));
        m_mouseHook = 0;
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
void DesktopInput::movedWindow(quintptr id) {
#ifdef Q_OS_WIN
    auto *prefs = ShellPreferences::instance();
    POINT cursor{};
    if (!GetCursorPos(&cursor))
        return;
    HWND window = reinterpret_cast<HWND>(id);
    if (!IsWindow(window))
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
