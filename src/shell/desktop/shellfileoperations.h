#pragma once
#include <QImage>
#include <QStringList>
#include <QtGui/qwindowdefs.h>
#include <optional>

class QMimeData;
class QDropEvent;
namespace ShellFileOperations {
struct TransferResult {
    bool completed = false;
    bool skipped = false;
    QString error;
};
// The caller receives the actual outcome before reporting the drop effect.
TransferResult transfer(const QStringList& paths, const QString& destination,
                        Qt::DropAction action, WId owner);
bool openInExplorer(const QString& path = {}, bool select = false);
bool searchInExplorer(const QString& query, const QString& folder = {});
bool emptyRecycleBin(WId owner);
std::optional<qint64> recycleBinCount();
bool validDropSources(const QMimeData* mime);
Qt::DropAction dropAction(const QDropEvent* event,const QString& destination);
// Worker thread only; each call owns its COM apartment and native image handles.
QImage fileImage(const QString& path, int pixels, bool thumbnail = true);
QImage fallbackImage(bool directory);
}
