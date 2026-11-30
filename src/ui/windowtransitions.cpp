#include "windowtransitions.h"
#include "settingsmotion.h"
#include "shell/shellmotion.h"
#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include "widgets/desktopwidget.h"
#include <QApplication>
#include <QEvent>
#include <QHash>
#include <QPainter>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>
#include "rendering/qtglassflowscene.h"

namespace {
class ClosingFrame final : public QWidget {
public:
    ClosingFrame(const QPixmap& frame, QWidget* source) : QWidget(nullptr), m_frame(frame) {
        setObjectName(QStringLiteral("windowClosingFrame"));
        setProperty("windowTransitionsExcluded", true);
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
            | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
            | (source->windowFlags() & Qt::WindowStaysOnTopHint));
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(QRect(source->mapToGlobal(QPoint()), source->size()));
        if (!source->mask().isEmpty()) setMask(source->mask());
        m_id = winId();
        NativeWindows::registerGlassWindow(m_id);
    }
    ~ClosingFrame() override { NativeWindows::unregisterGlassWindow(m_id); }
protected:
    void paintEvent(QPaintEvent*) override { QPainter p(this); p.drawPixmap(rect(), m_frame); }
private:
    QPixmap m_frame;
    WId m_id = 0;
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
private:
    struct State {
        QPointer<QPropertyAnimation> opening;
        QPointer<ClosingFrame> closing;
        qreal opacity = 1;
        bool waitingForPaint = false;
        bool holdingCover = false;
        QPixmap closingFrame;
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
            if (cover) { cover->hide(); cover->deleteLater(); }
            if (current->closing == cover) current->closing = nullptr;
            current->holdingCover = false;
            fade->start(QAbstractAnimation::DeleteWhenStopped);
        });
    }
    static bool motionDisabled() {
        return qApp->property("windowMotionDisabled").toBool()
            || qApp->property("desktopReduceMotion").toBool();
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
        state.closingFrame = {};
    }
    void settleAll() {
        QList<QPointer<QWidget>> windows;
        windows.reserve(m_states.size());
        for (auto* window : m_states.keys()) windows.append(window);
        for (const auto& window : windows) {
            if (!window) continue;
            auto state = m_states.find(window);
            if (state == m_states.end()) continue;
            settle(*state);
            // Keep hidden native windows untouched; the next Show restores opacity
            // before exposure, without a bright stale frame during hide teardown.
            if (window->isVisible()) window->setWindowOpacity(state->opacity);
        }
    }
    bool eventFilter(QObject* target, QEvent* event) override {
        if (m_shuttingDown) return false;
        if (target == qApp && event->type() == QEvent::DynamicPropertyChange) {
            const auto name = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
            if ((name == "windowMotionDisabled" || name == "desktopReduceMotion")
                && motionDisabled()) settleAll();
            return false;
        }
        if (event->type() != QEvent::Close && event->type() != QEvent::Paint && event->type() != QEvent::Show && event->type() != QEvent::Hide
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
        if (event->type() == QEvent::Paint) {
            beginOpening(w);
            return false;
        }
        if (event->type() == QEvent::Close) {
            auto found = m_states.find(w);
            if (found != m_states.end() && !motionDisabled()
                && SettingsAppearance::motion(w, qRound(ShellAppearance::number("motion.windowCloseMs"))) && w->isVisible() && !w->isMinimized())
                found->closingFrame = w->grab();
            return false;
        }
        const auto type = w->windowType();
        if (!w->isWindow() || (type != Qt::Window && type != Qt::Dialog && type != Qt::Tool
                && type != Qt::Popup && type != Qt::ToolTip)
            || w->property("windowTransitionsExcluded").toBool()
            || (type == Qt::Tool && w->testAttribute(Qt::WA_TransparentForMouseEvents)
                && !dynamic_cast<DesktopWidget*>(w))
            || w->objectName() == QStringLiteral("liquidGlassContextMenu")) return false;
        const int duration = motionDisabled() ? 0
            : SettingsAppearance::motion(w, qRound(ShellAppearance::number(event->type() == QEvent::Show ? "motion.windowOpenMs" : "motion.windowCloseMs")));
        if (!duration) {
            auto found = m_states.find(w);
            if (found != m_states.end()) {
                settle(*found);
                if (event->type() == QEvent::Show) w->setWindowOpacity(found->opacity);
            }
            return false;
        }
        if (!m_states.contains(w)) {
            connect(w, &QObject::destroyed, this, [this, w] {
                auto found = m_states.find(w);
                if (found != m_states.end() && found->holdingCover && found->closing)
                    delete found->closing;
                m_states.remove(w);
            });
        }
        auto& state = m_states[w];
        if (event->type() == QEvent::Show) {
            const qreal startOpacity = state.closing ? state.closing->windowOpacity() : 0.0;
            state.holdingCover = bool(state.closing);
            if (state.closing)
                for (auto* animation : state.closing->findChildren<QPropertyAnimation*>()) animation->stop();
            if (state.opening) { state.opening->stop(); delete state.opening; }
            if (state.opacity <= 0) state.opacity = 1;
            state.closingFrame = {};
            if (w->isMinimized()) {
                if (state.closing) { delete state.closing; state.closing = nullptr; }
                w->setWindowOpacity(state.opacity); return false;
            }
            auto* fade = new QPropertyAnimation(w, "windowOpacity", w);
            fade->setObjectName(QStringLiteral("windowOpeningFade"));
            state.opening = fade;
            w->setWindowOpacity(startOpacity);
            fade->setStartValue(startOpacity);
            fade->setEndValue(state.opacity);
            fade->setDuration(duration);
            fade->setEasingCurve(ShellMotion::curve("out"));
            state.waitingForPaint = true;
            QObject::disconnect(state.firstGlassFrame);
            // A full-window opaque GL child can eliminate the host's Paint event.
            // Start on its completed first frame as well, rather than leaving opacity at zero.
            if (auto* glass = w->findChild<QtGlassFlowScene*>()) {
                QPointer<QWidget> source = w;
                state.firstGlassFrame = connect(glass, &QtGlassFlowScene::frameRendered, this,
                    [this, source] { if (source) beginOpening(source); });
            }
            w->update();
        } else {
            state.waitingForPaint = false;
            QObject::disconnect(state.firstGlassFrame);
            state.firstGlassFrame = {};
            state.holdingCover = false;
            const qreal opacity = state.closing
                ? qMax(w->windowOpacity(), state.closing->windowOpacity()) : w->windowOpacity();
            if (state.opening) { state.opening->stop(); delete state.opening; state.opening = nullptr; }
            // Hide/close is immediate for input, modal loops and the caller. One raster
            // frame fades independently, then releases its image and native handle.
            if (duration && opacity > ShellAppearance::number("motion.opacityEpsilon") && !w->isMinimized() && !QApplication::closingDown()) {
                QPixmap frame = state.closingFrame;
                if (frame.isNull() && state.closing && w->windowOpacity() < ShellAppearance::number("motion.opacityEpsilon"))
                    frame = state.closing->grab();
                if (frame.isNull()) {
                    if (auto* glass = dynamic_cast<QtGlassFlowScene*>(w))
                        frame = QPixmap::fromImage(glass->surfaceSnapshot(true));
                    else frame = w->grab();
                }
                if (!frame.isNull()) {
                    if (state.closing) delete state.closing;
                    auto* ghost = new ClosingFrame(frame, w);
                    state.closing = ghost;
                    ghost->setWindowOpacity(opacity);
                    ghost->show();
                    ghost->repaint();
                    if (dynamic_cast<DesktopWidget*>(w)) NativeWindows::placeDesktop(ghost->winId());
                    auto* fade = new QPropertyAnimation(ghost, "windowOpacity", ghost);
                    fade->setStartValue(opacity);
                    fade->setEndValue(0.0);
                    fade->setDuration(duration);
                    fade->setEasingCurve(ShellMotion::curve("out"));
                    connect(fade, &QPropertyAnimation::finished, ghost, &QObject::deleteLater);
                    fade->start();
                }
            }
            // Never reset native opacity while hidden: Windows can present a
            // full-bright stale frame during the layered-window teardown.
            state.closingFrame = {};
        }
        return false;
    }
};
}
void WindowTransitions::install() {
    if (!qApp || qApp->property("windowTransitionsInstalled").toBool()) return;
    qApp->setProperty("windowTransitionsInstalled", true);
    qApp->installEventFilter(new Transitions(qApp));
}
