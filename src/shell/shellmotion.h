#pragma once

#include "shellappearance.h"
#include <QEasingCurve>
#include <QPointF>
#include <QtMath>

// All shell transitions share the same immutable theme snapshot.
// Curves are monotonic cubic splines: control coordinates are validated in [0, 1].
namespace ShellMotion {
inline int duration(const char* metric, qreal fraction = 1) {
    const qreal value = ShellAppearance::number(metric);
    return value <= 0 || fraction <= 0 ? 0 : qMax(1, qRound(value * qBound(qreal(0), fraction, qreal(1))));
}
inline QEasingCurve curve(const char* family) {
    const QByteArray prefix = QByteArray("motion.curve.") + family;
    const auto value = [&prefix](const char* suffix) {
        return ShellAppearance::number((prefix + suffix).constData());
    };
    QEasingCurve result(QEasingCurve::BezierSpline);
    result.addCubicBezierSegment(QPointF(value(".x1"), value(".y1")),
                                QPointF(value(".x2"), value(".y2")), QPointF(1, 1));
    return result;
}
} // namespace ShellMotion
