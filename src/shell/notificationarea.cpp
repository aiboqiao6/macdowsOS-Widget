#include "notificationarea.h"

#include <QFileInfo>
#include <QSet>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <memory>
#include <string_view>

namespace {
// Explorer's Win32 notification toolbars expose their full button inventory,
// including hidden buttons. Only query toolbars owned by the shell process.
struct ExplorerTrayItem {
    HWND owner;
    UINT id;
    UINT message;
    DWORD state;
    UINT version;
    HICON icon;
};

struct HandleCloser {
    void operator()(void *handle) const { CloseHandle(handle); }
};
using Process = std::unique_ptr<void, HandleCloser>;

bool queryToolbar(HWND toolbar, UINT message, WPARAM wParam, LPARAM lParam, DWORD_PTR &result)
{
    // This runs on the scanner thread. A synchronous call keeps Explorer from
    // writing into the remote buffer after its lifetime ends.
    SetLastError(ERROR_SUCCESS);
    result = SendMessageW(toolbar, message, wParam, lParam);
    return result || GetLastError() == ERROR_SUCCESS;
}

QString processLabel(DWORD process)
{
    Process owner(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    wchar_t path[MAX_PATH];
    DWORD length = MAX_PATH;
    if (owner && QueryFullProcessImageNameW(owner.get(), 0, path, &length))
        return QFileInfo(QString::fromWCharArray(path, length)).completeBaseName();
    return QStringLiteral("通知区域图标");
}

bool looksLikeTemplate(const QImage &source)
{
    // Explorer provides an HICON without template metadata. Keep original artwork
    // when the image has color or multiple opaque shades.
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    int darkest = 255;
    int brightest = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = pixels[x];
            if (qAlpha(pixel) < 32)
                continue;
            const auto [low, high] = std::minmax({qRed(pixel), qGreen(pixel), qBlue(pixel)});
            if (high - low > 16)
                return false;
            if (qAlpha(pixel) >= 192) {
                darkest = qMin(darkest, qGray(pixel));
                brightest = qMax(brightest, qGray(pixel));
            }
        }
    }
    return brightest >= darkest && brightest - darkest <= 24;
}

void readToolbar(HWND toolbar, HANDLE process, QSet<QString> &seen, QList<NotificationAreaIcon> &icons)
{
    DWORD_PTR count = 0;
    if (!queryToolbar(toolbar, TB_BUTTONCOUNT, 0, 0, count) || !count || count > 4096)
        return;
    constexpr int textCapacity = 1024;
    const SIZE_T bufferSize = sizeof(TBBUTTONINFOW) + textCapacity * sizeof(wchar_t);
    void *buffer = VirtualAllocEx(process, nullptr, bufferSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buffer)
        return;
    const auto freeBuffer = [process](void *address) { VirtualFreeEx(process, address, 0, MEM_RELEASE); };
    const std::unique_ptr<void, decltype(freeBuffer)> memory(buffer, freeBuffer);
    for (DWORD_PTR index = 0; index < count; ++index) {
        DWORD_PTR result = 0;
        TBBUTTON button{};
        ExplorerTrayItem item{};
        if (!queryToolbar(toolbar, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(buffer), result))
            break;
        if (!result || !ReadProcessMemory(process, buffer, &button, sizeof(button), nullptr)
            || (button.fsStyle & BTNS_SEP) || !button.dwData
            || !ReadProcessMemory(process, reinterpret_cast<void *>(button.dwData), &item, sizeof(item), nullptr)
            || !item.owner || !item.icon || item.message < WM_USER || item.message > 0xffff
            || item.version > NOTIFYICON_VERSION_4)
            continue;

        DWORD ownerProcess = 0;
        GetWindowThreadProcessId(item.owner, &ownerProcess);
        if (!ownerProcess)
            continue;
        NotificationAreaIcon icon;
        icon.owner = reinterpret_cast<quintptr>(item.owner);
        icon.process = ownerProcess;
        icon.id = item.id;
        icon.message = item.message;
        icon.version = item.version;
        const QString key = icon.key();
        if (seen.contains(key))
            continue;

        const HICON copy = CopyIcon(item.icon);
        if (!copy)
            continue;
        icon.image = QImage::fromHICON(copy);
        DestroyIcon(copy);
        if (icon.image.isNull())
            continue;
        icon.templateLike = looksLikeTemplate(icon.image);

        TBBUTTONINFOW info{sizeof(info)};
        info.dwMask = TBIF_TEXT | TBIF_BYINDEX;
        info.pszText = reinterpret_cast<wchar_t *>(static_cast<char *>(buffer) + sizeof(info));
        info.cchText = textCapacity;
        if (WriteProcessMemory(process, buffer, &info, sizeof(info), nullptr)
            && queryToolbar(toolbar, TB_GETBUTTONINFOW, index, reinterpret_cast<LPARAM>(buffer), result)
            && result != DWORD_PTR(-1)) {
            wchar_t title[textCapacity]{};
            if (ReadProcessMemory(process, info.pszText, title, sizeof(title), nullptr)) {
                title[textCapacity - 1] = 0;
                icon.title = QString::fromWCharArray(title).trimmed();
            }
        }
        if (icon.title.isEmpty())
            icon.title = processLabel(ownerProcess);

        seen.insert(key);
        icons.append(std::move(icon));
    }
}

struct ExplorerToolbars {
    DWORD processId = 0;
    HANDLE process = nullptr;
    QSet<QString> seen;
    QList<NotificationAreaIcon> icons;
};

BOOL CALLBACK findToolbar(HWND window, LPARAM context)
{
    auto &shell = *reinterpret_cast<ExplorerToolbars *>(context);
    wchar_t name[64]{};
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner == shell.processId && GetClassNameW(window, name, 64)
        && std::wstring_view(name) == L"ToolbarWindow32")
        readToolbar(window, shell.process, shell.seen, shell.icons);
    return TRUE;
}

BOOL CALLBACK findTrayRoot(HWND window, LPARAM context)
{
    const auto &shell = *reinterpret_cast<ExplorerToolbars *>(context);
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    wchar_t name[64]{};
    if (owner != shell.processId || !GetClassNameW(window, name, 64))
        return TRUE;
    const std::wstring_view kind(name);
    if (kind == L"Shell_TrayWnd") {
        if (const HWND tray = FindWindowExW(window, nullptr, L"TrayNotifyWnd", nullptr))
            EnumChildWindows(tray, findToolbar, context);
    } else if (kind == L"NotifyIconOverflowWindow") {
        EnumChildWindows(window, findToolbar, context);
    }
    return TRUE;
}
}
#endif

QString NotificationAreaIcon::key() const
{
    return QStringLiteral("tray:%1:%2:%3").arg(process).arg(owner).arg(id);
}

bool NotificationAreaIcon::operator==(const NotificationAreaIcon &other) const
{
    return owner == other.owner && process == other.process && id == other.id
        && message == other.message && version == other.version
        && title == other.title && image == other.image && templateLike == other.templateLike;
}

QList<NotificationAreaIcon> NotificationArea::icons()
{
#ifdef Q_OS_WIN
    DWORD processId = 0;
    GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), &processId);
    if (!processId)
        return {};
    Process explorer(OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, processId));
    if (!explorer)
        return {};
    ExplorerToolbars shell{processId, explorer.get()};
    EnumWindows(findTrayRoot, reinterpret_cast<LPARAM>(&shell));
    return shell.icons;
#else
    return {};
#endif
}

void NotificationArea::send(const NotificationAreaIcon &icon, Event event, const QPoint &physicalPosition)
{
#ifdef Q_OS_WIN
    const auto owner = reinterpret_cast<HWND>(icon.owner);
    DWORD process = 0;
    GetWindowThreadProcessId(owner, &process);
    if (!process || process != icon.process || icon.message < WM_USER || icon.message > 0xffff)
        return;

    AllowSetForegroundWindow(process);
    const bool coordinates = icon.version == NOTIFYICON_VERSION_4;
    const auto notify = [&](UINT message) {
        const WPARAM wParam = coordinates
            ? MAKEWPARAM(physicalPosition.x(), physicalPosition.y()) : WPARAM(icon.id);
        const LPARAM lParam = coordinates ? MAKELPARAM(message, icon.id) : LPARAM(message);
        PostMessageW(owner, icon.message, wParam, lParam);
    };
    switch (event) {
    case Event::Press:
        notify(WM_LBUTTONDOWN);
        break;
    case Event::Release:
        notify(WM_LBUTTONUP);
        if (coordinates) notify(NIN_SELECT);
        break;
    case Event::DoubleClick:
        notify(WM_LBUTTONDBLCLK);
        break;
    case Event::ContextPress:
        notify(WM_RBUTTONDOWN);
        break;
    case Event::ContextRelease:
        notify(WM_RBUTTONUP);
        if (coordinates) notify(WM_CONTEXTMENU);
        break;
    case Event::Keyboard:
        if (coordinates) notify(NIN_KEYSELECT);
        else {
            notify(WM_LBUTTONDOWN);
            notify(WM_LBUTTONUP);
        }
        break;
    }
#else
    Q_UNUSED(icon);
    Q_UNUSED(event);
    Q_UNUSED(physicalPosition);
#endif
}
