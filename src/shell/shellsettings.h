#pragma once
class SettingsDialog;
namespace DesktopSettings {
void populate(SettingsDialog &dialog);
void flushPending(SettingsDialog &dialog);
} // namespace DesktopSettings
