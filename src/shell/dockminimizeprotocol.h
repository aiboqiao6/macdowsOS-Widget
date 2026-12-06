#pragma once

// Shared by the Dock and the native hook DLL.
namespace DockMinimizeHook {
enum class Result { PassThrough, AnimateInDock, MoveToStage };
inline constexpr wchar_t receiverProperty[] = L"macdowsOS.Dock.Minimize.Receiver.v1";
inline constexpr wchar_t requestMessage[] = L"macdowsOS.Dock.Minimize.Request.v1";
}
