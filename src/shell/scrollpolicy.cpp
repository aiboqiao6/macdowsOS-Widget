#include "scrollpolicy.h"
#include "shellmotion.h"
#include "shellpreferences.h"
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
        m_fade->setEasingCurve(ShellMotion::curve("out"));
        connect(&m_hide, &QTimer::timeout, this, [this] { fade(0); });
        connect(m_bar, &QScrollBar::valueChanged, this, [this] { reveal(); });
        area->viewport()->installEventFilter(this);
        m_bar->installEventFilter(this);
        connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
                [this](const QString& key) {
                    if (key == "shell/motion" && !ShellMotion::enabled()) {
                        const qreal target = m_fade->state() == QAbstractAnimation::Running
                            ? m_fade->endValue().toReal() : m_effect->opacity();
                        m_fade->stop();
                        m_effect->setOpacity(target);
                    }
                });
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
        m_fade->stop();
        m_fade->setStartValue(m_effect->opacity());
        m_fade->setEndValue(target);
        m_fade->setDuration(ShellMotion::duration("motion.scrollbarFadeMs"));
        m_fade->start();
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
