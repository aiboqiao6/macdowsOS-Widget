#pragma once
#include <QImage>
struct DesktopApplication;
struct DesktopNotification;
class ApplicationCatalog;
namespace ShellIcons {
QImage dockIcon(const DesktopApplication &app);
QImage notificationIcon(const DesktopNotification &notice, const ApplicationCatalog *catalog = nullptr);
QImage dockTrashIcon(bool full);
QImage styled(const QImage &original, bool folder = false);
void clear();
} // namespace ShellIcons
