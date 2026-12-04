#pragma once
#include <QList>
#include <QString>

namespace ApplicationMenu {
struct Item {
    QString title;
    bool enabled = false;
    int nativePosition = -1;
    QList<int> runtimeId;
    bool operator==(const Item &other) const {
        return title == other.title && enabled == other.enabled &&
               nativePosition == other.nativePosition && runtimeId == other.runtimeId;
    }
};

bool hasForeground(quintptr window, quint32 process);
QList<Item> readNative(quintptr window, quint32 process);
QList<Item> read(quintptr window, quint32 process);
void trigger(quintptr window, quint32 process, const Item &item);
}