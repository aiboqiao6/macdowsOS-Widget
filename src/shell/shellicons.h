#pragma once
#include <QImage>
struct DesktopApplication;
struct DesktopNotification;
class ApplicationCatalog;
namespace ShellIcons {
QImage stageWindowIcon(const QString &executable, const QImage &icon);
QImage dockIcon(const DesktopApplication &app);
QImage notificationIcon(const DesktopNotification &notice, const ApplicationCatalog *catalog = nullptr);
QImage dockTrashIcon(bool full);
QImage styled(const QImage &original, bool folder = false);
void clear();
} // namespace ShellIcons
