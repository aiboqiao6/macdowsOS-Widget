#pragma once

#include <QImage>
#include <QRect>
#include <QVariantAnimation>
#include <functional>

class QWidget;
namespace WindowTransitions {
void install();
void startOpacity(QVariantAnimation& animation, qreal from, qreal to, int duration,
                  const QEasingCurve& curve);
class OpacityFade final : public QVariantAnimation {
public:
    void begin(QWidget* window, qreal target, int duration, const QEasingCurve& curve);
    void stop();

private:
    QMetaObject::Connection m_firstFrame;
};

// The receiver and its window stay at fixed geometry during the fade.
void sampleBackdrop(QWidget* receiver, const QRect& area, qreal scale,
                    std::function<void(const QImage&)> present);
}
