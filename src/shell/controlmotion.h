#pragma once
#include <QtGlobal>
#include <QRectF>
#include <cmath>
namespace ControlMotion {
// ControlCenter 26B131, BentoBox spring getters 0x1000d9fe4 / 0x1000da010.
inline constexpr qreal response = .5;
inline constexpr qreal detailResponse = .38;
struct Sample { qreal position, velocity; };
inline Sample sample(qreal start, qreal velocity, qreal target, qreal seconds, qreal period = response) {
    const qreal omega = 6.283185307179586 / qMax(.001, period);
    const qreal displacement = start - target;
    const qreal coefficient = velocity + omega * displacement;
    const qreal decay = std::exp(-omega * qMax(0., seconds));
    const qreal residual = displacement + coefficient * qMax(0., seconds);
    return {target + residual * decay, (coefficient - omega * residual) * decay};
}
struct RectSample { QRectF position, velocity; };
inline RectSample sampleRect(const QRectF &start, const QRectF &velocity, const QRectF &target,
                             qreal seconds, qreal period = response) {
    const auto x = sample(start.x(), velocity.x(), target.x(), seconds, period);
    const auto y = sample(start.y(), velocity.y(), target.y(), seconds, period);
    const auto width = sample(start.width(), velocity.width(), target.width(), seconds, period);
    const auto height = sample(start.height(), velocity.height(), target.height(), seconds, period);
    return {{x.position, y.position, width.position, height.position},
            {x.velocity, y.velocity, width.velocity, height.velocity}};
}
inline qreal settlingSeconds(qreal start, qreal velocity, qreal target, qreal period = response) {
    const qreal omega = 6.283185307179586 / qMax(.001, period);
    const qreal scale = qMax(1., qMax(qAbs(start - target), qAbs(velocity) / omega));
    for (int tick = 1; tick <= 4000; ++tick) {
        const auto state = sample(start, velocity, target, tick / 1000., period);
        if (qAbs(state.position - target) <= .001 * scale && qAbs(state.velocity) <= .001 * scale * omega)
            return tick / 1000.;
    }
    return 4.;
}
inline qreal settlingSecondsRect(const QRectF &start, const QRectF &velocity, const QRectF &target) {
    return qMax(qMax(settlingSeconds(start.x(), velocity.x(), target.x()),
                     settlingSeconds(start.y(), velocity.y(), target.y())),
                qMax(settlingSeconds(start.width(), velocity.width(), target.width()),
                     settlingSeconds(start.height(), velocity.height(), target.height())));
}

}
