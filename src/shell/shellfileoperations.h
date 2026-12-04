#pragma once
#include <QImage>
#include <functional>
#include <QStringList>
#include <QtGui/qwindowdefs.h>
#include <optional>

class QMimeData;
class QDropEvent;
namespace ShellFileOperations {
enum class Naming { Standard, FinderDuplicate };
struct TransferResult {
    bool completed = false;
    bool cancelled = false;
    bool changed = false;
    QString error;
    QStringList publishedPaths;
    QStringList skippedPaths;
};
// Called on the GUI thread with the current source, final destination, and item percentage.
using TransferObserver = std::function<bool(const QString &source, const QString &destination, int percent)>;
// The caller receives the actual outcome before reporting the drop effect.
TransferResult transfer(const QStringList& paths, const QString& destination,
                        Qt::DropAction action, WId owner, Naming naming = Naming::Standard,
                        const TransferObserver &observer = {});
bool hasFinderTransferWindow();
bool showFinderTransferWindow();
std::optional<qint64> recycleBinCount();
bool validDropSources(const QMimeData* mime);
Qt::DropAction preferredTransferAction(const QStringList& paths,const QString& destination);
Qt::DropAction dropAction(const QDropEvent* event,const QString& destination);
// Worker thread only; each call owns its COM apartment and native image handles.
QImage fileImage(const QString& path, int pixels, bool thumbnail = true);
}
