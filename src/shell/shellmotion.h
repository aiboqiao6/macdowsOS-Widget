#pragma once

#include "shellappearance.h"
#include "shellpreferences.h"
#include "platform/visualaccessibility.h"
#include <QApplication>
#include <QEasingCurve>
#include <QPointF>
#include <QtMath>

// All shell transitions share the same immutable theme snapshot and motion switch.
// Curves are monotonic cubic splines: control coordinates are validated in [0, 1].
namespace ShellMotion {
inline bool reduced() {
    return qApp && (qApp->property("desktopReduceMotion").toBool()
        || VisualAccessibility::instance()->state().reduceMotion);
}
inline bool enabled() {
    return ShellPreferences::instance()->motion() && !reduced();
}
inline int duration(const char* metric, qreal fraction = 1) {
    if (!enabled()) return 0;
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
