#pragma once
#include <QImage>
struct DesktopApplication;
namespace ShellIcons {
QImage dockIcon(const DesktopApplication &app);
QImage styled(const QImage &original, bool folder = false);
void clear();
} // namespace ShellIcons
