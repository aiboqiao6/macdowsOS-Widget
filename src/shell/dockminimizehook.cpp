#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#include "dockminimizeprotocol.h"

extern "C" __declspec(dllexport) LRESULT CALLBACK DockMinimize(int code, WPARAM wParam, LPARAM lParam) {
    const LRESULT next = CallNextHookEx(nullptr, code, wParam, lParam);
    if (code != HCBT_MINMAX || next)
        return next;

    const UINT command = LOWORD(lParam);
    if (command != SW_MINIMIZE && command != SW_SHOWMINIMIZED &&
        command != SW_SHOWMINNOACTIVE)
        return next;

    // Replay the command in its original GUI thread. The nested CBT call must pass through.
    static thread_local bool replaying = false;
    const auto source = reinterpret_cast<HWND>(wParam);
    if (replaying || GetWindowThreadProcessId(source, nullptr) != GetCurrentThreadId() || IsIconic(source))
        return next;
    const auto receiver = static_cast<HWND>(GetPropW(source, DockMinimizeHook::receiverProperty));
    if (!receiver)
        return next;

    const UINT request = RegisterWindowMessageW(DockMinimizeHook::requestMessage);
    if (!request)
        return next;

    DWORD_PTR accepted = 0;
    if (!SendMessageTimeoutW(receiver, request, wParam, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                             100, &accepted) || !accepted)
        return next;

    if (accepted == static_cast<DWORD_PTR>(DockMinimizeHook::Result::MoveToStage))
        return 1;

    BOOL disabled = TRUE;
    if (FAILED(DwmSetWindowAttribute(source, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled))))
        return next;

    replaying = true;
    ShowWindow(source, command);
    replaying = false;

    disabled = FALSE;
    DwmSetWindowAttribute(source, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled));
    return IsIconic(source) ? 1 : next;
}
