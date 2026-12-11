#include "shell/settings/shellpreferences.h"
#include "windowtransitions.h"
#include "ui/settings/settingsmotion.h"
#include "ui/settings/settingsbackdrop.h"
#include "shell/shellmotion.h"
#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include <QApplication>
#include <QEvent>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QPointer>
#include <QPropertyAnimation>
#include <QSignalBlocker>
#include <QTimer>
#include <QWindow>
#include <QChronoTimer>
#include <algorithm>
#include <utility>
#include "rendering/qtglassflowscene.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

namespace {
class ClosingGlass final : public QtGlassFlowScene {
public:
    ClosingGlass(QtGlassFlowScene* source, QWidget* parent) : QtGlassFlowScene(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent, false);
        setGeometry(QRect(parent->mapFromGlobal(source->mapToGlobal(QPoint())), source->size()));
        copyTransitionMaterial(*source);
        setTransitionLayout(source->glassLayout(), QTransform());
        seedTransitionBackdrop(*source);
    }

    void startCapture() {
        const QPoint origin = mapToGlobal(QPoint());
        const int margin = backdropSamplingMargin();
        const QRect area = QRect(origin, size()).adjusted(-margin, -margin, margin, margin)
            .intersected(screen()->geometry());
        WindowTransitions::sampleBackdrop(this, area, devicePixelRatioF() * backdropRenderScale(),
            [this, sourceRect = area.translated(-origin)](const QImage& image) {
                setBackgroundImage(image, sourceRect);
            });
    }
};

class TransitionInk final : public QWidget {
public:
    TransitionInk(QImage image, QWidget* parent) : QWidget(parent), m_image(std::move(image)) {
        setGeometry(parent->rect());
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter(this).drawImage(QPoint(), m_image);
    }
private:
    QImage m_image;
};

class ClosingFrame final : public QWidget {
public:
    ClosingFrame(QWidget* source) : QWidget(nullptr) {
        setObjectName(QStringLiteral("windowClosingFrame"));
        setProperty("windowTransitionsExcluded", true);
        setProperty("windowTransitionRole", source->property("windowTransitionRole"));
        setProperty("settingsDark", source->property("settingsDark"));
        setProperty("settingsTheme", source->property("settingsTheme"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
            | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
            | (source->windowFlags() & Qt::WindowStaysOnTopHint));
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(QRect(source->mapToGlobal(QPoint()), source->size()));
        if (!source->mask().isEmpty())
            setMask(source->mask());
        winId();
        if (source->windowHandle())
            windowHandle()->setTransientParent(source->windowHandle()->transientParent());
        WindowTransitions::disableNativeMotion(this);
        m_id = internalWinId();
        NativeWindows::registerGlassWindow(m_id);

        const qreal dpr = source->devicePixelRatioF();
        QImage ink((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
        ink.setDevicePixelRatio(dpr);
        ink.fill(Qt::transparent);
        {
            QPainter painter(&ink);
            painter.setRenderHint(QPainter::Antialiasing);
            renderInk(source, painter, QPoint());
        }
        new TransitionInk(std::move(ink), this);
    }

    ~ClosingFrame() override { NativeWindows::unregisterGlassWindow(m_id); }

    void startCapture() {
        for (auto* scene : std::as_const(m_glass))
            scene->startCapture();
        if (m_sidebar && screen()) {
            const QRect area(m_sidebar->mapToGlobal(QPoint()), m_sidebar->size());
            const qreal scale = devicePixelRatioF() * SettingsAppearance::number(this, "sidebarRenderScale");
            const qreal radius = SettingsAppearance::px(this, "sidebarBlurRadius");
            WindowTransitions::sampleBackdrop(m_sidebar, area.intersected(screen()->geometry()), scale,
                [sidebar = m_sidebar, radius](const QImage& image) { sidebar->setBackdrop(image, radius); });
        }
    }

private:
    // Keep independent layers for the window's foreground and the live glass.
    // Excluding backdrop widgets here also excludes their last composited pixels.
    void renderInk(QWidget* source, QPainter& painter, const QPoint& offset) {
        if (auto* sidebar = dynamic_cast<SettingsBackdrop*>(source)) {
            m_sidebar = new SettingsBackdrop(this);
            m_sidebar->setGeometry(QRect(offset, source->size()));
            m_sidebar->setCornerRadius(sidebar->cornerRadius());
            m_sidebar->seedTransition(*sidebar);
            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Clear);
            QPainterPath outline;
            outline.setFillRule(Qt::WindingFill);
            const qreal corner = sidebar->cornerRadius();
            outline.addRoundedRect(QRectF(offset, source->size()), corner, corner);
            outline.addRect(QRectF(offset.x() + source->width() - corner, offset.y(), corner, source->height()));
            painter.fillPath(outline, Qt::transparent);
            painter.restore();
            return;
        }
        painter.save();
        painter.setClipRect(QRect(offset, source->size()), Qt::IntersectClip);
        if (!source->mask().isEmpty())
            painter.setClipRegion(source->mask().translated(offset), Qt::IntersectClip);
        if (auto* scene = qobject_cast<QtGlassFlowScene*>(source)) {
            m_glass.append(new ClosingGlass(scene, this));
            painter.drawImage(offset, scene->transitionInk());
        } else {
            const auto flags = source->isWindow() ? QWidget::RenderFlags(QWidget::DrawWindowBackground)
                                                  : QWidget::RenderFlags{};
            source->render(&painter, offset, {}, flags);
        }
        for (auto* object : source->children()) {
            auto* child = qobject_cast<QWidget*>(object);
            if (child && !child->isWindow() && !child->isHidden())
                renderInk(child, painter, offset + child->pos());
        }
        painter.restore();
    }

    WId m_id = 0;
    QVector<ClosingGlass*> m_glass;
    SettingsBackdrop* m_sidebar = nullptr;
};
class Transitions final : public QObject {
public:
    explicit Transitions(QObject* parent) : QObject(parent) {
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
            m_shuttingDown = true;
            for (auto& state : m_states)
                if (state.closing) delete state.closing;
        });
    }
    void cancelOpening(QWidget* window) {
        auto state = m_states.find(window);
        if (state != m_states.end())
            settle(*state);
    }

    void prepareHide(QWidget* window) {
        auto state = m_states.find(window);
        if (m_shuttingDown || state == m_states.end() || state->closingPrepared || !window->isVisible()
            || window->property("windowTransitionsExcluded").toBool())
            return;
        const int duration = closeDuration(window);
        if (duration <= 0)
            return;
        state->closingPrepared = true;
        beginClosing(window, *state, duration);
    }

private:
    struct State {
        QPointer<QPropertyAnimation> opening;
        QPointer<ClosingFrame> closing;
        qreal opacity = 1;
        bool waitingForPaint = false;
        bool rootGlass = false;
        bool holdingCover = false;
        bool closingPrepared = false;
        QMetaObject::Connection firstGlassFrame;
    };
    QHash<QWidget*, State> m_states;
    bool m_shuttingDown = false;
    void beginOpening(QWidget* w) {
        auto found = m_states.find(w);
        if (found == m_states.end() || !found->waitingForPaint || !found->opening)
            return;
        found->waitingForPaint = false;
        QObject::disconnect(found->firstGlassFrame);
        found->firstGlassFrame = {};
        QPointer<QPropertyAnimation> fade = found->opening;
        QPointer<ClosingFrame> cover = found->closing;
        QPointer<QWidget> source = w;
        QTimer::singleShot(0, this, [this, source, fade, cover] {
            if (!source || !fade || !source->isVisible()) return;
            auto current = m_states.find(source);
            if (current == m_states.end() || current->opening != fade) return;
            source->setWindowOpacity(fade->startValue().toReal());
            if (cover) { cover->hide(); cover->deleteLater(); }
            if (current->closing == cover) current->closing = nullptr;
            current->holdingCover = false;
            connect(fade, &QAbstractAnimation::finished, fade, &QObject::deleteLater);
            WindowTransitions::startOpacity(*fade, fade->startValue().toReal(), fade->endValue().toReal(),
                                            fade->duration(), fade->easingCurve());
        });
    }
    void settle(State& state) {
        state.waitingForPaint = false;
        state.holdingCover = false;
        QObject::disconnect(state.firstGlassFrame);
        state.firstGlassFrame = {};
        if (state.opening) {
            auto* fade = state.opening.data();
            state.opening = nullptr;
            fade->stop();
            delete fade;
        }
        if (state.closing) {
            auto* cover = state.closing.data();
            state.closing = nullptr;
            delete cover;
        }
    }
    static void animateClose(ClosingFrame* frame, qreal opacity, int duration) {
        for (auto* animation : frame->findChildren<QPropertyAnimation*>(QString(), Qt::FindDirectChildrenOnly))
            delete animation;
        auto* fade = new QPropertyAnimation(frame, "windowOpacity", frame);
        connect(fade, &QPropertyAnimation::finished, frame, [frame] {
            frame->hide();
            frame->deleteLater();
        });
        WindowTransitions::startOpacity(*fade, opacity, 0., duration, ShellMotion::curve("out"));
    }
    static int closeDuration(QWidget* window) {
        return SettingsAppearance::motion(window, qRound(ShellAppearance::number("motion.windowCloseMs")));
    }

    void beginClosing(QWidget* window, State& state, int duration) {
        state.waitingForPaint = false;
        QObject::disconnect(state.firstGlassFrame);
        state.firstGlassFrame = {};
        state.holdingCover = false;
        const qreal sourceOpacity = window->windowOpacity();
        const qreal opacity = state.closing ? qMax(sourceOpacity, state.closing->windowOpacity()) : sourceOpacity;
        if (state.opening) {
            state.opening->stop();
            delete state.opening;
        }
        const qreal epsilon = ShellAppearance::number("motion.opacityEpsilon");
        if (opacity <= epsilon || window->isMinimized() || QApplication::closingDown() || window->size().isEmpty())
            return;
        if (state.closing && sourceOpacity < epsilon) {
            animateClose(state.closing, opacity, duration);
            return;
        }

        delete state.closing.data();
        auto* closing = new ClosingFrame(window);
        state.closing = closing;
        closing->setWindowOpacity(opacity);
        closing->show();
        if (window->isVisible())
            closing->repaint();
        closing->startCapture();
        animateClose(closing, opacity, duration);
    }

    bool eventFilter(QObject* target, QEvent* event) override {
        if (m_shuttingDown) return false;
        if (event->type() == QEvent::WinIdChange) {
            if (auto* window = qobject_cast<QWidget*>(target); window && window->isWindow())
                WindowTransitions::disableNativeMotion(window);
            return false;
        }
        if (event->type() != QEvent::Paint && event->type() != QEvent::Show && event->type() != QEvent::Hide
            && event->type() != QEvent::Destroy) return false;
        auto* w = qobject_cast<QWidget*>(target);
        if (!w) return false;
        if (event->type() == QEvent::Destroy) {
            auto found = m_states.find(w);
            if (found != m_states.end() && found->holdingCover && found->closing)
                delete found->closing;
            m_states.remove(w);
            return false;
        }
        auto* rootGlass = qobject_cast<QtGlassFlowScene*>(w);
        auto existing = m_states.find(w);
        // QWidget's destructor can deliver Close and Hide after the derived
        // OpenGL widget has already destroyed its context.
        if (existing != m_states.end() && existing->rootGlass && !rootGlass) {
            settle(*existing);
            return false;
        }
        if (event->type() == QEvent::Paint) {
            if (!rootGlass && existing != m_states.end() && !existing->firstGlassFrame)
                beginOpening(w);
            return false;
        }
        const auto type = w->windowType();
        if (!w->isWindow() || (type != Qt::Window && type != Qt::Dialog && type != Qt::Tool
                && type != Qt::Popup && type != Qt::ToolTip)
            || w->property("windowTransitionsExcluded").toBool()
            || (type == Qt::Tool && w->testAttribute(Qt::WA_TransparentForMouseEvents))
            || w->objectName() == QStringLiteral("liquidGlassContextMenu")) return false;
        const int duration = event->type() == QEvent::Show
            ? SettingsAppearance::motion(w, qRound(ShellAppearance::number("motion.windowOpenMs")))
            : closeDuration(w);
        if (!m_states.contains(w)) {
            m_states[w].opacity = w->windowOpacity();
            connect(w, &QObject::destroyed, this, [this, w] {
                auto found = m_states.find(w);
                if (found != m_states.end() && found->holdingCover && found->closing)
                    delete found->closing;
                m_states.remove(w);
            });
        }
        auto& state = m_states[w];
        if (event->type() == QEvent::Hide && std::exchange(state.closingPrepared, false))
            return false;
        if (event->spontaneous() || duration <= 0) {
            // Native state changes and disabled motion have no application fade.
            settle(state);
            if (event->type() == QEvent::Show)
                w->setWindowOpacity(state.opacity);
            return false;
        }
        if (event->type() == QEvent::Show) {
            state.rootGlass = rootGlass != nullptr;
            WindowTransitions::disableNativeMotion(w);
            const QRect bounds(w->mapToGlobal(QPoint()), w->size());
            const auto role = w->property("windowTransitionRole");
            if (!state.closing && role.isValid() && w->windowHandle()) {
                for (auto* window : QApplication::topLevelWidgets()) {
                    auto* cover = dynamic_cast<ClosingFrame*>(window);
                    if (cover && cover->isVisible() && cover->geometry() == bounds
                        && cover->property("windowTransitionRole") == role
                        && cover->windowHandle()->transientParent() == w->windowHandle()->transientParent()) {
                        state.closing = cover;
                        break;
                    }
                }
            }
            if (state.closing && (!state.closing->isVisible() || state.closing->geometry() != bounds))
                delete state.closing.data();
            const qreal startOpacity = state.closing ? state.closing->windowOpacity() : 0.0;
            state.holdingCover = bool(state.closing);
            if (state.closing)
                for (auto* animation : state.closing->findChildren<QPropertyAnimation*>()) animation->stop();
            if (state.opening) { state.opening->stop(); delete state.opening; }
            if (state.opacity <= 0) state.opacity = 1;
            if (w->isMinimized()) {
                if (state.closing) { delete state.closing; state.closing = nullptr; }
                w->setWindowOpacity(state.opacity); return false;
            }
            auto* fade = new QPropertyAnimation(w, "windowOpacity", w);
            fade->setObjectName(QStringLiteral("windowOpeningFade"));
            state.opening = fade;
            w->setWindowOpacity(0.);
            fade->setStartValue(startOpacity);
            fade->setEndValue(state.opacity);
            fade->setDuration(duration);
            fade->setEasingCurve(ShellMotion::curve("out"));
            state.waitingForPaint = true;
            QObject::disconnect(state.firstGlassFrame);
            // Hidden pages cannot submit frames. Only wait for a surface that
            // participates in the window's first composition.
            auto* glass = rootGlass;
            if (!glass) {
                const auto scenes = w->findChildren<QtGlassFlowScene*>();
                const auto visible = std::find_if(scenes.cbegin(), scenes.cend(), [w](auto* scene) {
                    return scene->isVisibleTo(w);
                });
                if (visible != scenes.cend())
                    glass = *visible;
            }
            if (glass) {
                QPointer<QWidget> source = w;
                QPointer<QtGlassFlowScene> scene = glass;
                state.firstGlassFrame = connect(glass, &QOpenGLWidget::frameSwapped, this,
                    [this, source, scene] {
                        if (source && scene && scene->hasCompleteFrame()) beginOpening(source);
                    });
            }
            w->update();
        } else {
            beginClosing(w, state, duration);
        }
        return false;
    }
};

QPointer<Transitions> transitions;
}

void WindowTransitions::prepareHide(QWidget* window)
{
    if (transitions)
        transitions->prepareHide(window);
}

bool WindowTransitions::fadeOutInPlace(QWidget* window, QVariantAnimation& animation)
{
    if (!window->isVisible() || window->isMinimized() || QApplication::closingDown())
        return false;
    if (transitions)
        transitions->cancelOpening(window);
    const qreal opacity = window->windowOpacity();
    const int duration = SettingsAppearance::motion(window, qRound(ShellAppearance::number("motion.windowCloseMs")));
    const int remaining = qRound(opacity * duration);
    if (remaining <= 0)
        return false;
    startOpacity(animation, opacity, 0., remaining, ShellMotion::curve("out"));
    return true;
}

void WindowTransitions::install() {
    if (!qApp || qApp->property("windowTransitionsInstalled").toBool()) return;
    qApp->setProperty("windowTransitionsInstalled", true);
    QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
    QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
    transitions = new Transitions(qApp);
    qApp->installEventFilter(transitions);
}

void WindowTransitions::disableNativeMotion(QWidget* window)
{
#ifdef Q_OS_WIN
    if (const auto id = window->internalWinId()) {
        const BOOL disabled = TRUE;
        if (SUCCEEDED(DwmSetWindowAttribute(reinterpret_cast<HWND>(id), DWMWA_TRANSITIONS_FORCEDISABLED,
                                            &disabled, sizeof(disabled))))
            window->setProperty("nativeWindowMotionDisabled", true);
    }
#else
    Q_UNUSED(window);
#endif
}

WindowTransitions::FrameGate::~FrameGate()
{
    cancel();
}

void WindowTransitions::FrameGate::cancel()
{
    QObject::disconnect(m_connection);
    m_connection = {};
}

void WindowTransitions::FrameGate::wait(QtGlassFlowScene* scene, QObject* receiver,
                                        std::function<void()> ready)
{
    cancel();
    m_connection = QObject::connect(scene, &QOpenGLWidget::frameSwapped, receiver,
        [this, scene, ready = std::move(ready)] {
            if (!scene->isVisible() || !scene->hasCompleteFrame())
                return;
            // Copy the callback before disconnecting its owning connection.
            auto callback = ready;
            cancel();
            callback();
        });
    scene->update();
}

void WindowTransitions::startOpacity(QVariantAnimation& animation, qreal from, qreal to, int duration,
                                     const QEasingCurve& curve)
{
    animation.stop();
    {
        const QSignalBlocker blocker(&animation);
        animation.setDuration(qMax(1, duration));
        animation.setEasingCurve(curve);
        animation.setStartValue(from);
        animation.setEndValue(to);
        animation.setCurrentTime(0);
    }
    animation.start();
    if (duration <= 0)
        animation.setCurrentTime(animation.duration());
}

void WindowTransitions::OpacityFade::stop()
{
    m_firstFrame.cancel();
    QVariantAnimation::stop();
}

void WindowTransitions::OpacityFade::begin(QWidget* window, qreal target, int duration,
                                           const QEasingCurve& curve)
{
    stop();
    auto* scene = qobject_cast<QtGlassFlowScene*>(window);
    if (target > window->windowOpacity() && scene && !scene->hasCompleteFrame()) {
        m_firstFrame.wait(scene, this, [this, scene, target, duration, curve] {
            begin(scene, target, duration, curve);
        });
        return;
    }
    startOpacity(*this, window->windowOpacity(), target, duration, curve);
}

void WindowTransitions::sampleBackdrop(QWidget* receiver, const QRect& area, qreal scale,
                                       std::function<void(const QImage&)> present, bool forceRealtime)
{
    if (area.isEmpty() || scale <= 0)
        return;
    const bool realtime = forceRealtime || ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
    const auto interval = realtime ? QtGlassFlowScene::displayFrameInterval(receiver->screen())
                                   : std::chrono::milliseconds(250);
    auto* timer = new QChronoTimer(interval, receiver);
    timer->setTimerType(Qt::PreciseTimer);
    const WId window = receiver->window()->winId();
    struct Capture {
        DesktopCapture::Cache cache;
        QImage last;
        bool pending = false;
    };
    const auto capture = std::make_shared<Capture>();
    const auto refresh = [timer, receiver, area, scale, window, realtime, capture, present = std::move(present)] {
        if (!receiver->isVisible() || std::exchange(capture->pending, true))
            return;
        DesktopCapture::request(area, scale, window, timer, [capture, area, window, realtime, present](DesktopCapture::Frame frame) {
            capture->pending = false;
            const QImage backdrop = LiquidGlassWidget::mergeDesktopBackdrop(capture->cache, std::move(frame),
                                                                           area, window, realtime);
            if (realtime || (!backdrop.isNull() && backdrop != capture->last)) {
                capture->last = backdrop;
                present(backdrop);
            }
        }, 1, true, false, realtime);
    };
    QObject::connect(timer, &QChronoTimer::timeout, receiver, refresh);
    timer->start();
    QTimer::singleShot(0, timer, refresh);
}
