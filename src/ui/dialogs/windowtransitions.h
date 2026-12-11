#pragma once

#include <QImage>
#include <QRect>
#include <QVariantAnimation>
#include <functional>

class QWidget;
class QtGlassFlowScene;
namespace WindowTransitions {
void install();
void prepareHide(QWidget* window);
bool fadeOutInPlace(QWidget* window, QVariantAnimation& animation);
void disableNativeMotion(QWidget* window);

class FrameGate final {
public:
    FrameGate() = default;
    ~FrameGate();
    Q_DISABLE_COPY_MOVE(FrameGate)

    void wait(QtGlassFlowScene* scene, QObject* receiver, std::function<void()> ready);
    void cancel();

private:
    QMetaObject::Connection m_connection;
};
void startOpacity(QVariantAnimation& animation, qreal from, qreal to, int duration,
                  const QEasingCurve& curve);
class OpacityFade final : public QVariantAnimation {
public:
    void begin(QWidget* window, qreal target, int duration, const QEasingCurve& curve);
    void stop();

private:
    FrameGate m_firstFrame;
};

// The receiver and its window stay at fixed geometry during the fade.
void sampleBackdrop(QWidget* receiver, const QRect& area, qreal scale,
                    std::function<void(const QImage&)> present, bool forceRealtime = false);
}
