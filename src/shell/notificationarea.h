#pragma once

#include <QImage>
#include <QList>
#include <QPoint>
#include <QString>

struct NotificationAreaIcon {
    quintptr owner = 0;
    quint32 process = 0;
    quint32 id = 0;
    quint32 message = 0;
    quint32 version = 0;
    QString title;
    QImage image;
    bool templateLike = false;

    QString key() const;
    bool operator==(const NotificationAreaIcon &other) const;
};

namespace NotificationArea {
enum class Event { Press, Release, DoubleClick, ContextPress, ContextRelease, Keyboard };
QList<NotificationAreaIcon> icons();
void send(const NotificationAreaIcon &icon, Event event, const QPoint &physicalPosition);
}
