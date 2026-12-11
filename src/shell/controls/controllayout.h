#pragma once
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <limits>
namespace ControlLayout {
// 26B131 Bento small/medium/large families. Order is semantic, not area order.
inline QVector<QSize> supportedSizes(const QString &id) {
    if (id == "media") return {{1, 1}, {4, 1}, {2, 2}};
    if (id == "wifi" || id == "bluetooth" || id == "focus" || id == "mirror" || id == "stage")
        return {{1, 1}, {2, 1}, {2, 2}};
    if (id == "sound" || id == "display") return {{1, 1}, {2, 1}, {4, 1}};
    return {{1, 1}, {2, 1}};
}
inline QSize normalizedSize(const QString &id, const QSize &requested) {
    const auto sizes = supportedSizes(id);
    if (sizes.contains(requested)) return requested;
    if (requested.width() >= 4 || requested.height() >= 2) return sizes.back();
    return requested.width() >= 2 ? sizes[1] : sizes.front();
}
inline QSize closestSize(const QString &id, const QSizeF &requested) {
    QSize result(1, 1);
    qreal best = std::numeric_limits<qreal>::max();
    for (const auto &size : supportedSizes(id)) {
        const qreal x = size.width() - requested.width(), y = size.height() - requested.height();
        const qreal distance = x * x + y * y;
        if (distance <= best) { best = distance; result = size; }
    }
    return result;
}
inline QSize nextSize(const QString &id, const QSize &current) {
    const auto sizes = supportedSizes(id);
    return sizes[(sizes.indexOf(normalizedSize(id, current)) + 1) % sizes.size()];
}
inline QString sizeLabel(const QString &id, const QSize &size) {
    const int index = supportedSizes(id).indexOf(size);
    return index == 0 ? QStringLiteral("小") : index == 1 ? QStringLiteral("中") : QStringLiteral("大");
}
}
