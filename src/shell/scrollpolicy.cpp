#include "scrollpolicy.h"
#include "shellmotion.h"
#include "shell/settings/shellpreferences.h"
#include "ui/dialogs/windowtransitions.h"
#include <QApplication>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
namespace {
class ScrollVisibility final : public QObject {
  public:
    explicit ScrollVisibility(QScrollArea *area)
        : QObject(area->verticalScrollBar()), m_area(area), m_bar(area->verticalScrollBar()) {
        setObjectName("desktopScrollVisibility");
        m_effect = new QGraphicsOpacityEffect(m_bar);
        m_bar->setGraphicsEffect(m_effect);
        m_fade = new QPropertyAnimation(m_effect, "opacity", this);
        m_hide.setSingleShot(true);
        m_hide.setInterval(qRound(ShellAppearance::number("motion.scrollbarIdleMs")));
        connect(&m_hide, &QTimer::timeout, this, [this] { fade(0); });
        connect(m_bar, &QScrollBar::valueChanged, this, [this] { reveal(); });
        area->viewport()->installEventFilter(this);
        m_bar->installEventFilter(this);
        apply();
    }
    void apply() {
        const int policy = ShellPreferences::instance()->value("shell/scrollbars", 1).toInt();
        m_policy = policy;
        m_area->setVerticalScrollBarPolicy(policy == 2 ? Qt::ScrollBarAlwaysOn
                                                       : Qt::ScrollBarAsNeeded);
        m_bar->setProperty("desktopAbsoluteTrackClick",
                           ShellPreferences::instance()->value("shell/scrollClick").toInt() == 1);
        m_hide.stop();
        fade(policy == 2 ? 1 : 0);
    }

  protected:
    bool eventFilter(QObject *target, QEvent *event) override {
        if (event->type() == QEvent::Wheel || event->type() == QEvent::Scroll ||
            (target==m_bar && (event->type()==QEvent::MouseMove || event->type()==QEvent::Enter || event->type()==QEvent::MouseButtonPress)) ||
            (m_policy == 0 && (event->type() == QEvent::Enter || event->type()==QEvent::MouseMove)))
            reveal();
        return false;
    }

  private:
    void fade(qreal target) {
        if (!m_effect)
            return;
        if (m_fade->state() == QAbstractAnimation::Running && m_fade->endValue().toReal() == target)
            return;
        const qreal opacity = m_effect->opacity();
        WindowTransitions::startOpacity(*m_fade, opacity, target,
            ShellMotion::duration("motion.scrollbarFadeMs", qAbs(target - opacity)), ShellMotion::curve("out"));
    }
    void reveal() {
        if (m_policy == 2)
            return;
        fade(1);
        m_hide.start();
    }
    QPointer<QScrollArea> m_area;
    QPointer<QScrollBar> m_bar;
    QPointer<QGraphicsOpacityEffect> m_effect;
    QPropertyAnimation *m_fade;
    QTimer m_hide;
    int m_policy = 1;
};
} // namespace
void DesktopScrollPolicy::configure(QScrollArea *area) {
    if (!area || !area->verticalScrollBar())
        return;
    if (auto *existing = dynamic_cast<ScrollVisibility *>(
            area->verticalScrollBar()->findChild<QObject *>("desktopScrollVisibility")))
        existing->apply();
    else
        new ScrollVisibility(area);
}
