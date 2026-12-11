#include "notificationpanel.h"
#include "shell/search/applicationcatalog.h"
#include "shell/shellicons.h"
#include "app/appsettings.h"
#include "shell/menubar/menubarwindow.h"
#include "shell/shellappearance.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellmotion.h"
#include "shell/controls/systemcontrols.h"
#include "ui/menus/liquidglassmenu.h"
#include "widgets/desktop/desktopwidget.h"
#include "widgets/desktop/widgetgeometry.h"
#include "widgets/cards/systemresourcecard.h"
#include <QMouseEvent>
#include <QLineF>
#include <QSignalBlocker>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDateTime>
#include <QHideEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScopedValueRollback>
#include <QToolTip>
#include <QUuid>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace {
const QString groupingPreference = QStringLiteral("shell/notifications/grouping");
const QString clearButtonId = QStringLiteral("clearNotifications");
const QString clearButtonLabel = QStringLiteral("全部清除");
const QString clearFooterId = QStringLiteral("clearNotificationList");
const QString clearFooterLabel = QStringLiteral("清除");
const QString clearFooterExpandedLabel = QStringLiteral("清除所有通知");
enum class NotificationGrouping { Automatic, Source, Off };
qreal sideInset() { return ShellAppearance::number("notificationPanel.contentInset"); }
qreal preferredPanelWidth() {
    return ShellAppearance::number("notificationPanel.preferredWidth") *
           ShellPreferences::instance()->scale(ShellPreferences::notificationCenterScaleKey);
}
int presentationOffset(qreal progress) {
    // OpenSlideModifier uses ceil((1 - p) * 376) with the positive offset clamped at p >= 1.
    const qreal travel = preferredPanelWidth();
    return qCeil(qMax(0.0, 1 - progress) * travel);
}
int widgetGap() { return qRound(ShellAppearance::number("notificationPanel.widgetGap")); }

qreal sidebarWidgetRadius(const DesktopWidget& source, const QRectF& bounds) {
    return source.glassRadius() * bounds.width() / qMax(1, source.width());
}

NotificationGrouping groupingMode(const QVariantMap &preferences, const QString &appId) {
    const int mode = preferences.value(appId).toInt();
    if (mode == int(NotificationGrouping::Source))
        return NotificationGrouping::Source;
    if (mode == int(NotificationGrouping::Off))
        return NotificationGrouping::Off;
    return NotificationGrouping::Automatic;
}

QString notificationGroupKey(const DesktopNotification &notice, NotificationGrouping mode) {
    if (mode == NotificationGrouping::Off)
        return QString(QChar(QChar::Null)) + QLatin1Char('i') + notice.id;
    if (mode == NotificationGrouping::Automatic && !notice.threadId.isEmpty())
        return notice.appId + QChar(QChar::Null) + QLatin1Char('t') + notice.threadId;
    return notice.appId;
}

// NotificationCenter's queued group update constructs a spring with response
// 0.30 and bounce -0.20, giving damping ratio 1.25 and roots -omega/2 and -2*omega.
constexpr qreal groupSpringSlowRate = 3.141592653589793 / .30;
constexpr qreal groupSpringFastRate = 4 * groupSpringSlowRate;

int groupSpringDuration() {
    // The slow term bounds the residual when the fast term has decayed.
    static const int duration = qCeil(1000 * std::log(4.0 / (3 * .001)) / groupSpringSlowRate);
    return duration;
}

qreal listSpringProgress(qreal time) {
    if (time >= 1)
        return 1;
    const qreal seconds = time * groupSpringDuration() / 1000.0;
    return 1 - (4 * std::exp(-groupSpringSlowRate * seconds)
                   - std::exp(-groupSpringFastRate * seconds)) / 3;
}

// SwiftUI's default FluidSpringAnimation uses critical damping for this host.
qreal widgetGridSpringHorizon() {
    static const qreal horizon = [] {
        constexpr qreal settledDisplacement = .001;
        qreal z = -std::log(settledDisplacement);
        for (;;) {
            const qreal next = std::log((1 + z) / settledDisplacement);
            if (qAbs(next - z) <= settledDisplacement)
                return next;
            z = next;
        }
    }();
    return horizon;
}

qreal widgetGridSpringProgress(qreal time) {
    const qreal z = widgetGridSpringHorizon() * time;
    return time >= 1 ? 1 : 1 - (1 + z) * std::exp(-z);
}

// Response and damping fraction from the native close-overlay hover transaction.
qreal dismissHoverSpringProgress(qreal time) {
    if (time >= 1)
        return 1;
    const qreal response = ShellAppearance::number("notificationPanel.hoverResponseMs");
    const qreal damping = ShellAppearance::number("notificationPanel.hoverDampingFraction");
    const qreal omega = 2 * std::acos(-1.0) / response;
    const qreal dampedOmega = omega * std::sqrt(1 - damping * damping);
    const qreal decay = damping * omega;
    const qreal elapsed = time * ShellAppearance::number("notificationPanel.buttonFadeMs");
    const qreal phase = dampedOmega * elapsed;
    const qreal displacement = std::exp(-decay * elapsed)
        * (std::cos(phase) + decay / dampedOmega * std::sin(phase));
    return qBound(0.0, 1 - displacement, 1.0);
}

}

NotificationPanel::NotificationPanel(NotificationStore *store,
                                     std::function<void(const QString &)> action,
                                     MenuBarWindow *menuBar, const ApplicationCatalog *catalog)
    : ShellSurface("desktopNotificationCenter", true), m_store(store), m_catalog(catalog), m_menuBar(menuBar),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("通知中心"));
    const auto refreshIcons = [this] {
        m_noticeIcons.clear();
        if (isVisible())
            update();
    };
    if (catalog)
        connect(catalog, &ApplicationCatalog::changed, this, refreshIcons);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [refreshIcons](const QString &key) {
        if (key == "shell/iconStyle" || key == "shell/accent")
            refreshIcons();
    });
    enableShapeInput();
    setDismissOnOutside(true);
    setProperty("windowTransitionsExcluded", true);
    QEasingCurve listSpring;
    listSpring.setCustomType(listSpringProgress);
    m_detailMotion.setDuration(groupSpringDuration());
    m_detailMotion.setStartValue(0.);
    m_detailMotion.setEndValue(1.);
    m_detailMotion.setEasingCurve(listSpring);
    connect(&m_detailMotion, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal progress = value.toReal();
        for (auto it = m_detailFrom.cbegin(); it != m_detailFrom.cend(); ++it) {
            const qreal target = m_expandedNotices.contains(it.key()) ? 1 : 0;
            m_detailProgress[it.key()] = it.value() + (target - it.value()) * progress;
        }
        layoutRows();
    });
    connect(&m_detailMotion, &QVariantAnimation::finished, this, [this] {
        m_detailFrom.clear();
        m_detailProgress.clear();
    });
    m_removal.setEasingCurve(listSpring);
    QEasingCurve widgetGridSpring;
    widgetGridSpring.setCustomType(widgetGridSpringProgress);
    m_widgetGridMotion.setEasingCurve(widgetGridSpring);
    m_widgetGridMotion.setStartValue(0.);
    m_widgetGridMotion.setEndValue(1.);
    connect(&m_widgetGridMotion, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_widgetGridProgress = value.toReal();
        updateHitsAndGlass();
        update();
    });
    connect(&m_widgetGridMotion, &QVariantAnimation::finished, this, [this] {
        m_widgetGridFrom.clear();
    });
    QEasingCurve hoverSpring;
    hoverSpring.setCustomType(dismissHoverSpringProgress);
    m_buttonFade.setEasingCurve(hoverSpring);
    connect(&m_panelMotion, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal elapsed = value.toReal();
        if (!m_gesturePresentation.isEmpty()) {
            const int last = m_gesturePresentation.size() - 1;
            const qreal frame = qBound(0., elapsed * 60., qreal(last));
            const int i = qFloor(frame);
            const qreal step = m_gesturePresentation.at(qMin(i + 1, last)) - m_gesturePresentation.at(i);
            m_presentationVelocity = 60 * step;
            applyPresentation(m_gesturePresentation.at(i) + (frame - i) * step);
            return;
        }
        const qreal slow = m_presentationSlow * std::exp(-groupSpringSlowRate * elapsed);
        const qreal fast = m_presentationFast * std::exp(-groupSpringFastRate * elapsed);
        m_presentationVelocity = -groupSpringSlowRate * slow - groupSpringFastRate * fast;
        applyPresentation(m_presentationTarget + slow + fast);
    });
    connect(&m_panelMotion, &QVariantAnimation::finished, this, [this] {
        m_presentationVelocity = 0;
        m_gesturePresentation.clear();
        applyPresentation(m_presentationTarget);
        if (m_closing)
            hide();
    });
    connect(&m_buttonFade, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal progress = value.toReal();
        for (auto it = m_dismissStart.cbegin(); it != m_dismissStart.cend(); ++it)
            m_dismissOpacity[it.key()] = it.value() * (1 - progress) + (it.key() == m_dismissTarget ? progress : 0);
        updateGlass();
        update();
    });
    connect(&m_buttonFade, &QVariantAnimation::finished, this, [this] {
        m_dismissOpacity.clear();
        if (!m_dismissTarget.isEmpty())
            m_dismissOpacity.insert(m_dismissTarget, 1);
    });
    for (auto *button : {&m_headerClear, &m_footerClear}) {
        connect(&button->motion, &QVariantAnimation::valueChanged, this, [this, button](const QVariant &value) {
            button->progress = value.toReal();
            updateHitsAndGlass();
            update();
        });
    }
    m_insertion.setStartValue(0.);
    m_insertion.setEndValue(1.);
    connect(&m_insertion, &QVariantAnimation::valueChanged, this, [this] {
        updateHitsAndGlass();
        update();
    });
    connect(&m_insertion, &QVariantAnimation::finished, this, [this] { m_insertions.clear(); });
    connect(&m_removal, &QVariantAnimation::valueChanged, this, [this] {
        updateHitsAndGlass();
        update();
    });
    connect(&m_removal, &QVariantAnimation::finished, this, &NotificationPanel::finishRemoval);
    m_horizontalScrollEnd.setSingleShot(true);
    m_horizontalScrollEnd.setInterval(120);
    connect(&m_horizontalScrollEnd, &QTimer::timeout, this, [this] { finishHorizontalScroll(true); });
    m_noticeSwipeReturn.setStartValue(1.);
    m_noticeSwipeReturn.setEndValue(0.);
    connect(&m_noticeSwipeReturn, &QVariantAnimation::valueChanged, this, [this] {
        updateHitsAndGlass();
        update();
    });
    connect(&m_noticeSwipeReturn, &QVariantAnimation::finished, this, [this] {
        m_returningSwipe = {};
        updateHitsAndGlass();
        update();
    });
    setGlassObjectVisible(0, false);
    setNotificationCompositionEnabled(true);
    connect(store, &NotificationStore::changed, this, [this] { rebuild(true); });
    connect(store, &NotificationStore::previewVisibilityChanged, this, [this] { rebuild(); });
    m_groupAnimation.setDuration(groupSpringDuration());
    m_groupAnimation.setStartValue(0.0);
    m_groupAnimation.setEndValue(1.0);
    connect(&m_groupAnimation, &QVariantAnimation::valueChanged, this, [this] { layoutRows(); });
    connect(&m_groupAnimation, &QVariantAnimation::finished, this, [this] {
        m_groupTransitions.clear();
    });
    m_refresh.setInterval(1500);
    m_refresh.setTimerType(Qt::CoarseTimer);
    connect(&m_refresh, &QTimer::timeout, this, &NotificationPanel::refreshCards);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == ShellPreferences::notificationCenterScaleKey) {
                    if (isVisible() && m_targetScreen) {
                        m_openGeometry = panelGeometry(m_targetScreen, m_clockAnchor);
                        setFixedSize(m_openGeometry.size());
                        move(m_openGeometry.topLeft());
                    }
                } else if (key.startsWith("shell/sidebar/") && isVisible())
                    refreshCards();
                else if (key.startsWith("shell/notifications/") &&
                         key != NotificationStore::previewSetting)
                    rebuild();
            });
}
bool NotificationPanel::hasPopupFocus() const {
    return ShellSurface::hasPopupFocus() || DesktopWidget::sidebarLibraryIsOpen(this);
}

QRegion NotificationPanel::popupInkFootprint() const {
    QRegion footprint;
    const int left = presentationOffset(m_presentation);
    if (left < width() && glassRenderingEnabled())
        return QRegion(left, 0, width() - left, height());
    if (!m_notices.isEmpty()) {
        QFont titleFont = font();
        titleFont.setPixelSize(18);
        titleFont.setWeight(QFont::DemiBold);
        const int textWidth = QFontMetrics(titleFont).horizontalAdvance(QStringLiteral("通知中心"));
        footprint += QRectF(15 + presentationOffset(m_presentation), 8, textWidth + 4, 36).toAlignedRect();
    }
    QFont groupFont = font();
    groupFont.setPixelSize(16);
    groupFont.setWeight(QFont::DemiBold);
    const QFontMetrics metrics(groupFont);
    for (const auto &row : m_rows) {
        if (row.type != RowType::GroupHeader || transitionOpacity(row) <= 0)
            continue;
        const QRectF bounds = displayRect(row);
        QRectF text = bounds;
        text.setWidth(qMin(bounds.width(), metrics.horizontalAdvance(m_notices[row.index].app) + 4.));
        footprint += text.intersected(contentRect()).toAlignedRect();
        footprint += collapseButton(bounds).intersected(contentRect()).toAlignedRect();
    }
    return footprint;
}

bool NotificationPanel::isOutsidePressExempt(const QPoint &point) const {
    return (m_menuBar && m_menuBar->isItemAt("clock", point))
        || DesktopWidget::sidebarLibraryContains(this, point);
}

QRect NotificationPanel::panelGeometry(QScreen *target, const QRect &clockAnchor) const {
    const QRect area = target->availableGeometry();
    const int margin = qMin(qRound(ShellAppearance::number("notificationPanel.margin")),
                            (qMin(area.width(), area.height()) - 1) / 2);
    const QRect viewport = area.adjusted(margin, margin, -margin, -margin);
    const int width = qMin(qRound(preferredPanelWidth()),
                           viewport.width());
    const int gap = qRound(ShellAppearance::number("notificationPanel.anchorGap"));
    const int barBottom = clockAnchor.isEmpty()
        ? target->geometry().top() + MenuBarWindow::preferredHeight()
        : clockAnchor.bottom() + 1;
    const int top = qBound(viewport.top(), barBottom + gap, viewport.bottom());
    return QRect(area.right() + 1 - width, top, width, viewport.bottom() + 1 - top);
}

void NotificationPanel::open(QScreen *target, const QRect &clockAnchor) {
    if (!target)
        target = QGuiApplication::primaryScreen();
    if (!target)
        return;
    m_targetScreen = target;
    m_clockAnchor = clockAnchor;
    m_openGeometry = panelGeometry(target, clockAnchor);
    const bool wasVisible = isVisible();
    finishHorizontalScroll(false);
    m_presentationFrame.cancel();
    m_panelMotion.stop();
    m_closing = false;
    if (!wasVisible) {
        setWindowOpacity(0.);
        m_scroll = 0;
        m_showOlderNotifications = false;
        m_presentation = 0;
        m_presentationVelocity = 0;
    }
    ++m_openSequence;
    present(m_openGeometry);
    m_store->setVisible(true);
    if (wasVisible)
        refreshCards();
    m_refresh.start();
    animatePresentation(1);
}

void NotificationPanel::dismiss() {
    if (!isVisible() || m_closing)
        return;
    m_horizontalScrollEnd.stop();
    m_horizontalScroll = HorizontalScroll::None;
    const bool swipingNotice = m_noticeSwipe.active;
    m_noticeSwipe = {};
    if (swipingNotice) {
        updateHitsAndGlass();
        update();
    }
    m_closing = true;
    animatePresentation(0);
}

void NotificationPanel::animatePresentation(qreal target) {
    m_presentationFrame.cancel();
    m_panelMotion.stop();
    m_gesturePresentation.clear();
    const qreal displacement = m_presentation - target;
    if (qFuzzyIsNull(displacement)) {
        m_presentationVelocity = 0;
        applyPresentation(target);
        if (m_closing)
            hide();
        return;
    }
    m_presentationTarget = target;
    // Keep useful momentum toward the destination, including on a gesture
    // release. Reversing a toggle must not keep sliding toward the old target.
    const qreal direction = displacement < 0 ? 1. : -1.;
    m_presentationVelocity = direction * qBound(0., direction * m_presentationVelocity,
                                                 groupSpringFastRate * qAbs(displacement));
    m_presentationSlow = (m_presentationVelocity + groupSpringFastRate * displacement)
        / (groupSpringFastRate - groupSpringSlowRate);
    m_presentationFast = displacement - m_presentationSlow;
    startPresentationClock(groupSpringDuration() / 1000.);
}

void NotificationPanel::animateGesturePresentation(qreal target) {
    m_presentationFrame.cancel();
    m_panelMotion.stop();
    m_presentationTarget = target;
    m_gesturePresentation = {m_presentation};
    const bool opening = target == 1;
    qreal q = opening ? m_presentation : 1 - m_presentation;
    qreal velocity = opening ? m_presentationVelocity : -m_presentationVelocity;
    // NotificationCenter 26B131 FluidSpringAnimator release step (0x100211574).
    for (int frame = 0; frame < 240; ++frame) {
        const qreal nextVelocity = .695 * velocity + 2 * (1 - q);
        q += nextVelocity / 60;
        velocity = .85 * nextVelocity - .8 * (q - 1);
        if (q >= 1 || (qAbs(velocity) < .01 && qAbs(1 - q) < .001))
            break;
        m_gesturePresentation.append(qBound(0., opening ? q : 1 - q, 1.));
    }
    m_gesturePresentation.append(target);
    startPresentationClock((m_gesturePresentation.size() - 1) / 60.);
}

void NotificationPanel::startPresentationClock(qreal seconds) {
    {
        const QSignalBlocker configuring(&m_panelMotion);
        m_panelMotion.setDuration(qMax(1, qRound(seconds * 1000)));
        m_panelMotion.setStartValue(0.);
        m_panelMotion.setEndValue(seconds);
        m_panelMotion.setCurrentTime(0);
    }
    m_panelMotion.start();
    if (!hasCompleteFrame()) {
        m_panelMotion.pause();
        m_presentationFrame.wait(this, this, [this] {
            setWindowOpacity(1.);
            if (m_panelMotion.state() == QAbstractAnimation::Paused)
                m_panelMotion.resume();
        });
    } else {
        setWindowOpacity(1.);
    }
}

void NotificationPanel::applyPresentation(qreal progress) {
    const bool moved = presentationOffset(progress) != presentationOffset(m_presentation);
    m_presentation = progress;
    if (moved) {
        updateHitsAndGlass();
        update();
    }
}


int NotificationPanel::cardWidth(int columns) const {
    const int available = qMax(1, width() - 2 * qRound(sideInset()));
    return columns == 2 ? available : qMax(1, (available - widgetGap()) / 2);
}

void NotificationPanel::refreshCards() {
    const auto sources = DesktopWidget::desktopInstances();
    QStringList order = ShellPreferences::instance()->value("shell/sidebar/widgets").toStringList();
    const bool customized =
        ShellPreferences::instance()->value("shell/sidebar/customized", false).toBool();
    if (!customized)
        for (auto *source : sources)
            if (!order.contains(source->instanceId()))
                order.append(source->instanceId());
    m_cards.clear();
    const QStringList names = {"电池", "天气", "时钟", "词典", "音乐", "倒数日", "自定义组件", "系统监视"};
    const auto instances = ShellPreferences::instance()->value("shell/sidebar/instances").toMap();
    for (auto it = m_sidebarInstances.begin(); it != m_sidebarInstances.end();) {
        const auto spec = instances.value(it.key()).toMap();
        if (spec.isEmpty() || !order.contains(it.key())
            || it.value()->cardVariant() != spec.value("variant").toInt()) {
            it.value()->deleteLater();
            it = m_sidebarInstances.erase(it);
        } else {
            ++it;
        }
    }
    SystemResourceCard::Metrics metrics = 0;
    for (const QString &id : order) {
        DesktopWidget *source = nullptr;
        if (instances.contains(id)) {
            source = m_sidebarInstances.value(id);
            if (!source) {
                const auto spec = instances.value(id).toMap();
                const int kind = spec.value("kind", -1).toInt();
                if (kind < 0 || kind > int(DesktopWidget::CardKind::DiskMonitor))
                    continue;
                source = DesktopWidget::createSidebarWidget(this, DesktopWidget::CardKind(kind), id,
                    spec.value("variant").toInt(), spec.value("definition").toString());
                if (source) {
                    if (source->cardKind() == DesktopWidget::CardKind::SystemResources)
                        source->setResourceStyle(spec.value("resourceStyle").toInt(), false);
                    m_sidebarInstances.insert(id, source);
                }
            }
        } else {
            for (auto *desktopWidget : sources)
                if (desktopWidget->instanceId() == id) {
                    source = desktopWidget;
                    break;
                }
        }
        if (!source)
            continue;
        const int span = WidgetGeometry::gridColumnSpan(source->cardKind(), source->cardVariant());
        source->refreshSidebarContent();
        QString name = names.value(int(source->cardKind()));
        if (DesktopWidget::isSystemMonitor(source->cardKind())) {
            const auto metric = DesktopWidget::resourceMetric(source->cardKind());
            name = SystemResourceCard::metricName(metric);
            metrics |= SystemResourceCard::metricMask(metric);
        }
        m_cards.append({id, name, source, span});
    }
    setAnimationEnabled(std::any_of(m_cards.cbegin(), m_cards.cend(), [](const WidgetCard& card) {
        return card.source && card.source->animationEnabled();
    }));
    SystemResourceCard::watch(this, isVisible() ? metrics : 0);
    setProperty("sidebarWidgetCount", m_cards.size());
    rebuild();
}
bool NotificationPanel::saveSidebarWidgets(const QStringList &order, const QVariantMap &instances) {
    AppSettings settings;
    settings.setValue("shell/sidebar/widgets", order);
    settings.setValue("shell/sidebar/instances", instances);
    settings.setValue("shell/sidebar/customized", true);
    if (!settings.sync()) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("无法保存侧栏小组件"), this);
        return false;
    }
    ShellPreferences::instance()->reload();
    return true;
}

void NotificationPanel::addLibraryWidget(int encodedKind, const QString &definitionId, const QPoint &position) {
    const int kind = encodedKind / 100;
    if (encodedKind < 0 || kind > int(DesktopWidget::CardKind::DiskMonitor))
        return;
    const auto cardKind = DesktopWidget::CardKind(kind);
    const int variant = WidgetGeometry::normalizedVariant(cardKind, encodedKind % 100);
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *source = DesktopWidget::createSidebarWidget(this, cardKind, id, variant, definitionId);
    if (!source) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("此自定义组件已从组件库移除"), this);
        return;
    }
    m_sidebarInstances.insert(id, source);
    QStringList order;
    for (const auto &card : std::as_const(m_cards))
        order.append(card.id);
    const auto point = mapFromGlobal(position);
    const auto *row = position.isNull() ? nullptr : widgetRowAt(point, true);
    order.insert(row ? row->index : order.size(), id);
    auto instances = ShellPreferences::instance()->value("shell/sidebar/instances").toMap();
    instances.insert(id, QVariantMap{{"kind", kind}, {"variant", variant}, {"definition", definitionId}});
    const auto positions = widgetPositions(m_rows, true);
    if (!saveSidebarWidgets(order, instances)) {
        m_sidebarInstances.remove(id);
        source->deleteLater();
        return;
    }
    animateWidgetGrid(widgetOffsets(positions), {});
    updateHitsAndGlass();
    update();
}

void NotificationPanel::rebuild(bool animateIncoming) {
    if (!isVisible())
        return;
    const auto notices = m_store->notifications();
    m_privateMode = !m_store->showsPreviews();
    if (!m_removing.isEmpty()) {
        layoutRows();
        return;
    }
    if (!m_closing) {
        QSet<QString> remaining;
        for (const auto &notice : notices)
            remaining.insert(notice.id);
        for (const auto &row : std::as_const(m_rows)) {
            if (row.type == RowType::Notice) {
                const auto &id = m_notices.at(row.index).id;
                if (!remaining.contains(id) && !m_removing.contains(id)) {
                    const bool swipe = m_noticeSwipe.committing && m_noticeSwipe.ids.contains(id);
                    const qreal direction = swipe && layoutDirection() == Qt::RightToLeft ? -1 : 1;
                    const CardTransition target{direction, 1};
                    m_removing.insert(id, {currentNoticeTransition(id), target});
                    m_insertions.remove(id);
                }
            }
        }
        if (!m_removing.isEmpty()) {
            m_removalRemaining = std::move(remaining);
        }
    }
    if (!m_removing.isEmpty()) {
        m_clearingAll = notices.isEmpty();
        {
            const QSignalBlocker configuring(&m_removal);
            m_removal.setDuration(groupSpringDuration());
            m_removal.setStartValue(0.);
            m_removal.setEndValue(1.);
            m_removal.setCurrentTime(0);
        }
        updateRemovalLayout();
        m_removal.start();
        updateHitsAndGlass();
        update();
        return;
    }
    if (animateIncoming)
        beginInsertions(notices);
    m_notices = notices;
    layoutRows();
}

void NotificationPanel::beginInsertions(const QVector<DesktopNotification> &notices) {
    if (m_closing || m_presentation < 1)
        return;
    QSet<QString> previous;
    previous.reserve(m_notices.size());
    for (const auto &notice : std::as_const(m_notices))
        previous.insert(notice.id);

    const bool running = m_insertion.state() == QAbstractAnimation::Running;
    const int now = running ? m_insertion.currentTime() : 0;
    const int duration = groupSpringDuration();
    for (auto it = m_insertions.begin(); it != m_insertions.end();) {
        if (now - it->startTime >= duration)
            it = m_insertions.erase(it);
        else
            ++it;
    }

    bool inserted = false;
    for (const auto &notice : notices) {
        if (!previous.contains(notice.id)) {
            m_insertions.insert(notice.id, {now});
            inserted = true;
        }
    }
    if (!inserted)
        return;
    const QSignalBlocker configuring(&m_insertion);
    m_insertion.setDuration(now + duration);
    if (!running)
        m_insertion.start();
}

NotificationPanel::CardTransition NotificationPanel::insertionTransition(const QString &id) const {
    const auto insertion = m_insertions.constFind(id);
    if (insertion == m_insertions.cend())
        return {};
    const qreal elapsed = m_insertion.currentTime() - insertion->startTime;
    const qreal progress = listSpringProgress(elapsed / groupSpringDuration());
    return {1 - progress, 1};
}

void NotificationPanel::finishRemoval() {
    m_removal.stop();
    m_removing.clear();
    m_removalRemaining.clear();
    m_removalNoticeTargets.clear();
    m_removalFooterTarget = {};
    if (m_clearingAll) {
        m_headerClear.reset();
        m_footerClear.reset();
    }
    m_clearingAll = false;
    const auto notices = m_store->notifications();
    beginInsertions(notices);
    m_notices = notices;
    layoutRows();
}

bool NotificationPanel::isRemoving(const Row &row) const {
    return row.type == RowType::Notice && m_removing.contains(m_notices.at(row.index).id);
}

NotificationPanel::CardTransition NotificationPanel::noticeTransition(const Row &row) const {
    if (row.type != RowType::Notice)
        return {};
    const auto &id = m_notices.at(row.index).id;
    const auto outgoing = m_removing.constFind(id);
    if (outgoing == m_removing.cend())
        return currentNoticeTransition(id);

    const qreal progress = m_removal.currentValue().toReal();
    const auto &from = outgoing->from;
    const auto &target = outgoing->target;
    return {from.slide + (target.slide - from.slide) * progress,
            from.opacity + (target.opacity - from.opacity) * progress};
}

qreal NotificationPanel::transitionOpacity(const Row &row) const {
    if (m_clearingAll && (row.type == RowType::GroupHeader || row.type == RowType::Overflow
                         || row.type == RowType::ClearFooter))
        return 1 - m_removal.currentValue().toReal();
    return noticeTransition(row).opacity;
}

QRectF NotificationPanel::displayRect(const Row &row, bool useWidgetGrid) const {
    // BannerTransitionModifier uses the same configured travel as the sidebar content slide.
    const qreal slide = noticeTransition(row).slide;
    const qreal x = slide == 0 ? 0 : slide * preferredPanelWidth();
    const bool widget = row.type == RowType::Widget || row.type == RowType::EditWidgets;
    auto rect = row.rect;
    QRectF target;
    if (row.type == RowType::Notice)
        target = m_removalNoticeTargets.value(row.index);
    else if (row.type == RowType::ClearFooter)
        target = m_removalFooterTarget;
    if (!target.isEmpty()) {
        const qreal progress = removalLayoutProgress();
        const int targetScroll = qBound(0, m_scroll, qMax(0,
            m_removalContentHeight - qFloor(contentRect().bottom())));
        const QPointF end = target.topLeft() + QPointF(0, m_scroll - targetScroll);
        rect.moveTopLeft(rect.topLeft() + (end - rect.topLeft()) * progress);
        rect.setSize(rect.size() + (target.size() - rect.size()) * progress);
    }
    if (row.type == RowType::ClearFooter) {
        const qreal compact = clearLabelWidth(clearFooterLabel);
        const qreal expanded = clearLabelWidth(clearFooterExpandedLabel);
        const qreal buttonWidth = qMin(rect.width(), compact + (expanded - compact) * m_footerClear.progress);
        rect.adjust((rect.width() - buttonWidth) / 2, 0, -(rect.width() - buttonWidth) / 2, 0);
    }
    rect.translate(presentationOffset(m_presentation) + x,
                   -m_scroll + (widget ? widgetRemovalOffset() : 0));
    if (widget && useWidgetGrid && (!m_widgetGridFrom.isEmpty() || !m_widgetGridTo.isEmpty())) {
        const auto key = widgetGridKey(row);
        rect.translate(m_widgetGridFrom.value(key) * (1 - m_widgetGridProgress)
                       + m_widgetGridTo.value(key) * m_widgetGridProgress);
    }
    return rect;
}

void NotificationPanel::layoutRows() {
    if (!isVisible())
        return;
    if (m_notices.isEmpty())
        m_headerClear.reset();
    updateRows();
    if (m_draggingWidget)
        updateWidgetDragLayout();
    updateHitsAndGlass();
    update();
}

qreal NotificationPanel::groupExpansion(const QString &appId, qreal *velocity) const {
    if (velocity)
        *velocity = 0;
    const qreal target = m_expanded.contains(appId) ? 1 : 0;
    const auto transition = m_groupTransitions.constFind(appId);
    if (transition == m_groupTransitions.cend())
        return target;

    const int elapsed = m_groupAnimation.currentTime() - transition->startTime;
    if (elapsed >= groupSpringDuration())
        return target;
    const qreal seconds = qMax(0, elapsed) / 1000.0;
    const qreal slow = transition->slowAmplitude * std::exp(-groupSpringSlowRate * seconds);
    const qreal fast = transition->fastAmplitude * std::exp(-groupSpringFastRate * seconds);
    if (velocity)
        *velocity = -groupSpringSlowRate * slow - groupSpringFastRate * fast;
    return qBound(0.0, target + slow + fast, 1.0);
}

void NotificationPanel::setGroupExpanded(const QString &appId, bool expanded) {
    if (m_expanded.contains(appId) == expanded)
        return;
    qreal velocity = 0;
    const qreal from = groupExpansion(appId, &velocity);
    const int previousTime = m_groupAnimation.currentTime();
    if (expanded)
        m_expanded.insert(appId);
    else
        m_expanded.remove(appId);
    m_groupAnimation.stop();
    m_groupTransitions.remove(appId);
    // Rebase the shared frame clock without restarting the other groups' springs.
    for (auto &transition : m_groupTransitions)
        transition.startTime -= previousTime;
    const qreal displacement = from - qreal(expanded);
    if (displacement != 0 || velocity != 0) {
        // Solve the new response with the position and velocity of the previous response.
        const qreal slow = (velocity + groupSpringFastRate * displacement)
            / (groupSpringFastRate - groupSpringSlowRate);
        m_groupTransitions.insert(appId, {slow, displacement - slow, 0});
    }
    if (!m_groupTransitions.isEmpty())
        m_groupAnimation.start();
    layoutRows();
}

QRectF NotificationPanel::contentRect() const {
    return contentRect(!m_notices.isEmpty());
}

QRectF NotificationPanel::contentRect(bool hasNotifications) const {
    const qreal top = ShellAppearance::number(hasNotifications
        ? "notificationPanel.headerHeight" : "notificationPanel.widgetTop");
    return QRectF(0, top, width(), qMax(0., height() - top - sideInset()));
}

QRectF NotificationPanel::widgetContentRect() const {
    const auto viewport = contentRect();
    return m_clearingAll ? viewport.adjusted(0,
        (contentRect(false).top() - viewport.top()) * removalLayoutProgress(), 0, 0) : viewport;
}

QRectF NotificationPanel::editButton() const {
    QFont face = font();
    face.setPixelSize(13);
    const QFontMetricsF metrics(face);
    const qreal buttonWidth = qMin(qMax(0, width() - 32),
        qCeil(metrics.horizontalAdvance(QStringLiteral("编辑小组件"))) + 32);
    const qreal buttonHeight = ShellAppearance::number("notificationPanel.editHeight");
    return QRectF((width() - buttonWidth) / 2, 0, buttonWidth, buttonHeight);
}

QRectF NotificationPanel::collapseButton(const QRectF &header) const {
    QFont face = font();
    face.setPixelSize(13);
    const qreal width = QFontMetricsF(face).horizontalAdvance(QStringLiteral("更少内容")) + 24;
    return QRectF(header.right() - width, header.top(), width, header.height());
}

QRectF NotificationPanel::dismissButton(const QRectF &notice) const {
    const qreal extent = ShellAppearance::number("notificationPanel.dismissSize");
    const qreal offset = ShellAppearance::number("notificationPanel.dismissOffset");
    return QRectF(notice.left() - offset, notice.top() - offset, extent, extent);
}

void NotificationPanel::updateRows() {
    m_groupKeys.clear();
    m_groupMembers.clear();
    const auto preferences = ShellPreferences::instance()->value(groupingPreference).toMap();
    for (int i = 0; i < m_notices.size(); ++i) {
        const auto &notice = m_notices[i];
        const auto appId = notificationGroupKey(notice, groupingMode(preferences, notice.appId));
        m_groupKeys.append(appId);
        m_groupMembers[appId].insert(notice.id);
    }
    for (auto it = m_expanded.begin(); it != m_expanded.end();) {
        if (m_groupMembers.value(*it).size() < 2)
            it = m_expanded.erase(it);
        else
            ++it;
    }

    for (auto it = m_groupTransitions.begin(); it != m_groupTransitions.end();) {
        if (m_groupMembers.value(it.key()).size() < 2
            || m_groupAnimation.currentTime() - it->startTime >= groupSpringDuration())
            it = m_groupTransitions.erase(it);
        else
            ++it;
    }

    m_rows.clear();
    m_widgetTop = appendNotificationRows(m_rows, false);
    if (m_rows.isEmpty() || m_rows.constLast().type != RowType::ClearFooter)
        m_footerClear.reset();
    m_rows.append(widgetRows(m_widgetTop));
    m_contentHeight = qCeil(m_rows.constLast().rect.bottom());
    m_scroll = qBound(0, m_scroll, qMax(0, m_contentHeight - qFloor(contentRect().bottom())));
    if (!m_removing.isEmpty())
        updateRemovalLayout();
}

qreal NotificationPanel::noticeHeight(const DesktopNotification &notice, qreal bodyWidth, bool expanded) const {
    if (m_privateMode || notice.body.isEmpty())
        return 56;
    QFont bodyFont = font();
    bodyFont.setPixelSize(13);
    bodyFont.setWeight(QFont::Normal);
    if (m_noticeLayoutFont != bodyFont) {
        m_noticeHeights.clear();
        m_noticeLayoutFont = bodyFont;
    }
    const auto key = qMakePair(notice.body, qMax(1., bodyWidth));
    if (const auto *heights = m_noticeHeights.object(key))
        return expanded ? heights->second : heights->first;

    const QFontMetricsF metrics(bodyFont);
    const QRectF bounds(0, 0, key.second, 0);
    const int height = qCeil(metrics.boundingRect(bounds, Qt::TextWordWrap | Qt::TextWrapAnywhere,
                                                  notice.body).height());
    const auto cappedHeight = [height, &metrics](int lines) {
        return qMax(56, 40 + qMin(height, qCeil(lines * metrics.lineSpacing())));
    };
    const auto heights = qMakePair(cappedHeight(4), cappedHeight(20));
    m_noticeHeights.insert(key, new QPair<int, int>(heights));
    return expanded ? heights.second : heights.first;
}

QRectF NotificationPanel::noticeDetailsButton(const QRectF &card) const {
    return QRectF(card.right() - 25, card.top() + 6, 19, 22);
}

void NotificationPanel::toggleNoticeDetails(const QString &id) {
    m_detailMotion.stop();
    const qreal from = m_detailProgress.value(id, m_expandedNotices.contains(id) ? 1 : 0);
    if (!m_expandedNotices.remove(id))
        m_expandedNotices.insert(id);
    m_detailFrom = m_detailProgress;
    m_detailFrom[id] = from;
    m_detailMotion.start();
    layoutRows();
}

void NotificationPanel::openNoticeSource(const DesktopNotification &notice) {
    if (!notice.system) {
        dismiss();
        m_action("settings:Notifications");
        return;
    }
    const auto complete = [this, sequence = m_openSequence](bool success) {
        if (sequence != m_openSequence || !isVisible() || isClosing())
            return;
        if (success)
            dismiss();
        else
            QToolTip::showText(QCursor::pos(), QStringLiteral("此通知无法激活，可在 Windows 通知中心查看"), this);
    };
    if (!m_store->activate(notice, this, complete))
        complete(false);
}

qreal NotificationPanel::appendNotificationRows(QVector<Row> &rows, bool afterRemoval) const {
    QHash<QString, QVector<int>> groups;
    QStringList apps;
    for (int i = 0; i < m_notices.size(); ++i) {
        if (afterRemoval && !m_removalRemaining.contains(m_notices[i].id))
            continue;
        const auto &appId = m_groupKeys[i];
        if (!groups.contains(appId))
            apps.append(appId);
        groups[appId].append(i);
    }
    const bool hasNotifications = !apps.isEmpty();
    qreal y = contentRect(hasNotifications).top() + (hasNotifications ? 2 : 0);
    const int visibleLimit = qRound(ShellAppearance::number("notificationPanel.visibleGroups"));
    const int shown = m_showOlderNotifications ? int(apps.size()) : qMin(int(apps.size()), visibleLimit);
    for (int groupIndex = 0; groupIndex < shown; ++groupIndex) {
        const auto &appId = apps[groupIndex];
        const auto &group = groups[appId];
        const qreal expansion = group.size() > 1 ? groupExpansion(appId) : 0;
        if (expansion > 0)
            rows.append({RowType::GroupHeader, QRectF(20, y, width() - 40, 25),
                           group.first(), expansion});

        const auto rowHeightFor = [&](int index) {
            const auto &notice = m_notices.at(index);
            const qreal bodyWidth = width() - 32 - 73;
            const qreal compact = noticeHeight(notice, bodyWidth, false);
            const qreal progress = m_detailProgress.value(notice.id, m_expandedNotices.contains(notice.id) ? 1 : 0);
            return compact + (noticeHeight(notice, bodyWidth, true) - compact) * progress;
        };
        const qreal firstHeight = rowHeightFor(group.first());
        const qreal collapsedEnd = y + firstHeight + 22;
        qreal expandedY = y + 34;
        const qsizetype firstRow = rows.size();
        const qsizetype count = expansion == 0 ? qMin(qsizetype(3), group.size()) : group.size();
        for (qsizetype i = 0; i < count; ++i) {
            const qreal rowHeight = rowHeightFor(group[i]);
            const int stackInset = i == 0 ? 0 : i == 1 ? 3 : 7;
            const int stackOffset = i == 0 ? 0 : i == 1 ? 5 : 10;
            const QRectF stacked(16 + stackInset, y + stackOffset, width() - 32 - 2 * stackInset, firstHeight);
            const QRectF spread(16, expandedY, width() - 32, rowHeight);
            const QRectF rect(stacked.topLeft() + (spread.topLeft() - stacked.topLeft()) * expansion,
                             stacked.size() + (spread.size() - stacked.size()) * expansion);
            // Keep the fronts of overlapping cards above the cards emerging behind them.
            rows.append({RowType::Notice, rect, group[i], i == 0 ? 1 : expansion,
                           i == 0 || expansion == 1, i == 0 && group.size() > 1});
            expandedY += rowHeight + 10;
        }
        if (expansion < 1)
            std::reverse(rows.begin() + firstRow, rows.end());
        y = collapsedEnd + (expandedY - collapsedEnd) * expansion;
    }
    if (shown < apps.size()) {
        int hidden = 0;
        for (int i = shown; i < apps.size(); ++i)
            hidden += groups.value(apps[i]).size();
        const qreal pillHeight = ShellAppearance::number("notificationPanel.overflowHeight");
        const qreal gap = ShellAppearance::number("notificationPanel.overflowGap");
        QFont face = font();
        face.setPixelSize(11);
        face.setWeight(QFont::DemiBold);
        const qreal pillWidth = QFontMetricsF(face).horizontalAdvance(
            QStringLiteral("还有 %1 个通知").arg(hidden)) + pillHeight;
        rows.append({RowType::Overflow, QRectF((width() - pillWidth) / 2, y, pillWidth, pillHeight), hidden});
        y += pillHeight + gap;
    } else if (hasNotifications && !m_cards.isEmpty()) {
        const qreal height = ShellAppearance::number("notificationPanel.clearFooterHeight");
        y += ShellAppearance::number("notificationPanel.clearFooterTop");
        rows.append({RowType::ClearFooter, QRectF(sideInset(), y, cardWidth(2), height)});
        y += height + ShellAppearance::number("notificationPanel.clearFooterBottom");
    }
    return y;
}

void NotificationPanel::updateRemovalLayout() {
    QVector<Row> targetRows;
    m_removalWidgetTop = appendNotificationRows(targetRows, true);
    m_removalContentHeight = qCeil(widgetRows(m_removalWidgetTop).constLast().rect.bottom());
    m_removalNoticeTargets.clear();
    m_removalFooterTarget = {};
    for (const auto &row : targetRows) {
        if (row.type == RowType::Notice)
            m_removalNoticeTargets.insert(row.index, row.rect);
        else if (row.type == RowType::ClearFooter)
            m_removalFooterTarget = row.rect;
    }
}

qreal NotificationPanel::removalLayoutProgress() const {
    return m_removing.isEmpty() ? 0 : m_removal.currentValue().toReal();
}

qreal NotificationPanel::widgetRemovalOffset() const {
    if (m_removing.isEmpty())
        return 0;
    const int targetScroll = qBound(0, m_scroll, qMax(0,
        m_removalContentHeight - qFloor(contentRect(!m_clearingAll).bottom())));
    return (m_removalWidgetTop - m_widgetTop + m_scroll - targetScroll) * removalLayoutProgress();
}

QVector<NotificationPanel::Row> NotificationPanel::widgetRows(qreal y, qsizetype from, qsizetype to) const {
    QVector<Row> rows;
    rows.reserve(m_cards.size() + 1);
    QList<int> order(m_cards.size());
    std::iota(order.begin(), order.end(), 0);
    if (from >= 0 && to >= 0 && from != to)
        order.move(from, to);
    int column = 0;
    qreal rowHeight = 0;
    for (const int i : order) {
        const auto &card = m_cards[i];
        if (card.columns == 2 && column != 0) {
            y += rowHeight + widgetGap();
            rowHeight = 0;
            column = 0;
        }
        const int width = cardWidth(card.columns);
        const int rowSpan = card.source
            ? WidgetGeometry::gridRowSpan(card.source->cardKind(), card.source->cardVariant()) : 1;
        const qreal height = rowSpan == 2 ? cardWidth(2) : cardWidth(1);
        const qreal x = sideInset() + column * (cardWidth(1) + widgetGap());
        rows.append({RowType::Widget, QRectF(x, y, width, height), i});
        rowHeight = qMax(rowHeight, height);
        column += card.columns;
        if (column == 2) {
            y += rowHeight + widgetGap();
            rowHeight = 0;
            column = 0;
        }
    }
    if (column != 0)
        y += rowHeight + widgetGap();
    auto editor = editButton();
    editor.moveTop(y);
    rows.append({RowType::EditWidgets, editor});
    return rows;
}

void NotificationPanel::updateHitsAndGlass() {
    const QString focused = m_keyboard >= 0 && m_keyboard < m_hits.size()
        ? m_hits[m_keyboard].id : QString{};
    m_hits.clear();
    const QRectF clear = clearButton().intersected(QRectF(rect()));
    if (!m_notices.isEmpty() && m_removing.isEmpty() && !clear.isEmpty())
        addHit(clear, clearButtonId, clearButtonLabel, [this] { activateClearButton(m_headerClear); });

    const auto widgetViewport = widgetContentRect();
    const auto noticeViewport = contentRect();
    for (const auto &row : std::as_const(m_rows)) {
        const bool widget = row.type == RowType::Widget || row.type == RowType::EditWidgets;
        const auto &viewport = widget ? widgetViewport : noticeViewport;
        const QRectF r = displayRect(row);
        const QRectF hit = r.intersected(viewport);
        if (hit.isEmpty())
            continue;
        switch (row.type) {
        case RowType::GroupHeader: {
            if (m_clearingAll)
                break;
            const auto appId = m_groupKeys[row.index];
            addHit(collapseButton(r).intersected(viewport), "collapse:" + appId,
                   QStringLiteral("收起通知组"), [this, appId] {
                       setGroupExpanded(appId, false);
                   });
            break;
        }
        case RowType::Notice: {
            const auto &notice = m_notices[row.index];
            if (!row.interactive || isRemoving(row) || transitionOpacity(row) <= 0
                || (m_noticeSwipe.active && m_noticeSwipe.ids.contains(notice.id)))
                break;
            const auto groupKey = m_groupKeys[row.index];
            const bool collapsedGroup = row.groupFront && !m_expanded.contains(groupKey);
            const QRectF dismiss = dismissButton(r).intersected(viewport);
            if (collapsedGroup) {
                addHit(hit, "notice:" + notice.id, notice.app,
                       [this, groupKey] { setGroupExpanded(groupKey, true); });
                addHit(dismiss, "dismissGroup:" + groupKey, QStringLiteral("清除此通知组"),
                       [this, groupKey] {
                           const auto members = m_groupMembers.value(groupKey);
                           m_store->clearNotifications(members);
                       });
            } else {
                addHit(hit, "notice:" + notice.id, notice.app, [this, notice] {
                    openNoticeSource(notice);
                });
                if (noticeHeight(notice, r.width() - 73, true) > noticeHeight(notice, r.width() - 73, false)) {
                    const QString label = m_expandedNotices.contains(notice.id)
                        ? QStringLiteral("收起详情") : QStringLiteral("展开详情");
                    addHit(noticeDetailsButton(r).intersected(viewport), "noticeDetails:" + notice.id,
                           label, [this, id = notice.id] { toggleNoticeDetails(id); });
                }
                addHit(dismiss, "dismiss:" + notice.id, QStringLiteral("清除此通知"),
                       [this, groupKey, id = notice.id] {
                           if (m_activationModifiers.testFlag(Qt::AltModifier))
                               m_store->clearNotifications(m_groupMembers.value(groupKey));
                           else
                               m_store->clear(id);
                       });
            }
            break;
        }
        case RowType::Overflow:
            if (!m_clearingAll)
                addHit(hit, "olderNotifications", QStringLiteral("显示更多通知"), [this] {
                    m_showOlderNotifications = true;
                    layoutRows();
                });
            break;
        case RowType::ClearFooter:
            if (m_removing.isEmpty())
                addHit(hit, clearFooterId, clearFooterExpandedLabel, [this] { activateClearButton(m_footerClear); });
            break;
        case RowType::Widget: {
            const auto &card = m_cards[row.index];
            if (m_draggingWidget && card.id == m_dragWidget)
                break;
            addHit(hit, widgetGridKey(row), card.name, [source = card.source] {
                if (source && !source->isSidebarOnly()) {
                    source->show();
                    source->raise();
                }
            });
            if (m_widgetRemoveTarget == card.id) {
                addHit(dismissButton(r).intersected(viewport), "removeWidget:" + card.id,
                       QStringLiteral("从侧栏移除"), [this, id = card.id] { removeSidebarWidget(id); });
            }
            break;
        }
        case RowType::EditWidgets:
            addHit(hit, widgetGridKey(row), QStringLiteral("添加或编辑小组件"), [this] {
                DesktopWidget::openSidebarLibrary(this);
            });
            break;
        }
    }
    setHoveredHit(underMouse() ? hitAt(mapFromGlobal(QCursor::pos())) : -1);
    m_keyboard = -1;
    if (!focused.isEmpty()) {
        for (int i = 0; i < m_hits.size(); ++i) {
            if (m_hits[i].id == focused) {
                m_keyboard = i;
                break;
            }
        }
    }
    updateDismissButtons();
    updateGlass();
}

void NotificationPanel::updateGlass() {
    setNotificationBackdrop(presentationOffset(m_presentation));
    const auto noticeViewport = contentRect();
    const auto widgetViewport = widgetContentRect();
    const qreal fadeHeight = qMin(40., noticeViewport.height() * .2);
    const qreal remaining = (m_clearingAll ? m_removalContentHeight : m_contentHeight)
        - m_scroll - noticeViewport.bottom();
    setNotificationBottomFade(noticeViewport.bottom(), fadeHeight,
                              fadeHeight > 0 ? qBound(0., remaining / fadeHeight, 1.) : 0.);
    const QRectF headerViewport(0, 0, width(), m_notices.isEmpty() ? 0 : noticeViewport.top());
    setGlassClipRect(noticeViewport.united(widgetViewport).united(headerViewport));
    const Row *draggedWidget = draggedWidgetRow();
    int shapeCount = 0;
    const auto shape = [&](const QRectF &r, const QRectF &viewport, float radius, bool continuous = false,
                           float opacity = 1.f, float subdued = 0.f, bool card = false, bool compact = false, const DesktopWidget* widget = nullptr) {
        if (opacity <= 0 || !r.intersects(viewport))
            return;
        if (shapeCount == m_shapes.size())
            m_shapes.append(addGlassObject(r.topLeft(), r.size()));
        const int index = m_shapes[shapeCount++];
        setGlassObjectGeometry(index, r.topLeft(), r.size());
        setGlassObjectClipRect(index, viewport);
        setGlassObjectCornerRadius(index, radius);
        setGlassObjectContinuousCorners(index, continuous);
        setGlassObjectOpacity(index, opacity);
        setNotificationObjectMaterial(index, subdued, card, compact);
        setGlassObjectDesktopCardMaterial(index, widget);
        setGlassObjectVisible(index, true);
    };

    const auto widgetShape = [&](const Row& row, const QRectF& bounds) {
        if (const auto* source = m_cards[row.index].source.data()) {
            const qreal radius = sidebarWidgetRadius(*source, bounds);
            shape(bounds, widgetViewport, float(radius), false, 1, 0, false, false, source);
        }
    };

    for (const auto &row : std::as_const(m_rows)) {
        const QRectF r = displayRect(row);
        switch (row.type) {
        case RowType::GroupHeader:
            break;
        case RowType::Notice: {
            // 26B131 NotificationBackgroundModifier uses a 20-point continuous rectangle.
            const qreal subdued = ShellAppearance::number("notificationPanel.stackOpacity");
            shape(r, noticeViewport, ShellAppearance::number("notificationPanel.noticeRadius"), true,
                  (subdued + (1 - subdued) * row.contentOpacity)
                      * transitionOpacity(row),
                  1 - row.contentOpacity, true);
            break;
        }
        case RowType::Overflow:
            shape(r, noticeViewport, r.height() / 2, false, transitionOpacity(row), 1);
            break;
        case RowType::ClearFooter:
            shape(r, noticeViewport, r.height() / 2, false, transitionOpacity(row), 0, true, true);
            break;
        case RowType::Widget:
            if (&row != draggedWidget)
                widgetShape(row, r);
            break;
        case RowType::EditWidgets:
            shape(r, widgetViewport, r.height() / 2, false, 1, 1);
            break;
        }
    }
    for (const auto &row : std::as_const(m_rows)) {
        if (row.type != RowType::Notice || !row.interactive)
            continue;
        const qreal opacity = dismissButtonOpacity(row)
            * row.contentOpacity * transitionOpacity(row);
        const QRectF button = dismissButton(displayRect(row));
        // The native small close button requests the notification glass with forceSubdued.
        shape(button, noticeViewport, button.height() / 2, false, opacity, 1, true, true);
    }
    if (draggedWidget)
        widgetShape(*draggedWidget, draggedWidgetRect());
    else if (!m_widgetRemoveTarget.isEmpty()) {
        for (const auto &row : std::as_const(m_rows)) {
            if (row.type != RowType::Widget || m_cards[row.index].id != m_widgetRemoveTarget)
                continue;
            const QRectF button = dismissButton(displayRect(row));
            shape(button, widgetViewport, button.height() / 2, false, 1, 1, true, true);
            break;
        }
    }
    if (!headerViewport.isEmpty()) {
        // ExpandedHistoryHeaderView supplies Regular glass to its 20-point clear control.
        const QRectF clear = clearButton();
        const qreal opacity = m_clearingAll ? 1 - m_removal.currentValue().toReal() : 1;
        shape(clear, headerViewport, clear.height() / 2, false, opacity, 0, true, true);
    }
    for (int i = shapeCount; i < m_shapes.size(); ++i)
        setGlassObjectVisible(m_shapes[i], false);
}

qreal NotificationPanel::dismissButtonOpacity(const Row &row) const {
    if (!row.interactive)
        return 0;
    const auto &notice = m_notices.at(row.index);
    const QString noticeHit = "notice:" + notice.id;
    if (m_keyboard >= 0 && m_keyboard < m_hits.size()) {
        const auto &groupKey = m_groupKeys[row.index];
        const bool collapsedGroup = row.groupFront && !m_expanded.contains(groupKey);
        const QString dismissHit = collapsedGroup ? "dismissGroup:" + groupKey : "dismiss:" + notice.id;
        const auto &focused = m_hits[m_keyboard].id;
        if (focused == noticeHit || focused == dismissHit)
            return 1;
    }
    return m_dismissOpacity.value(noticeHit);
}

QRectF NotificationPanel::clearButton() const {
    const qreal extent = ShellAppearance::number("notificationPanel.clearSize");
    const qreal expandedWidth = qBound(extent, clearLabelWidth(clearButtonLabel), qMax(extent, qreal(cardWidth(2))));
    const qreal buttonWidth = extent + (expandedWidth - extent) * m_headerClear.progress;
    const QRectF button(width() - sideInset() - buttonWidth, (contentRect().top() - extent) / 2, buttonWidth, extent);
    return button.translated(presentationOffset(m_presentation), 0);
}

qreal NotificationPanel::clearLabelWidth(const QString &text) const {
    QFont face = font();
    face.setPixelSize(qRound(ShellAppearance::number("notificationPanel.clearLabelSize")));
    face.setWeight(QFont::Normal);
    const qreal padding = ShellAppearance::number("notificationPanel.clearLabelPadding");
    return QFontMetricsF(face).horizontalAdvance(text) + 2 * padding;
}

void NotificationPanel::updateClearButtonHover(const QString &hitId) {
    setClearButtonHovered(m_headerClear, hitId == clearButtonId);
    setClearButtonHovered(m_footerClear, hitId == clearFooterId);
}

void NotificationPanel::setClearButtonHovered(ClearButton &button, bool hovered) {
    if (m_notices.isEmpty() || !m_removing.isEmpty() || button.hovered == hovered)
        return;
    button.hovered = hovered;
    setClearButtonExpanded(button, hovered, true);
}

void NotificationPanel::setClearButtonExpanded(ClearButton &button, bool expanded, bool pointerTransition) {
    if (button.expanded == expanded)
        return;
    button.expanded = expanded;
    button.motion.stop();
    const qreal target = expanded ? 1 : 0;
    const int duration = ShellMotion::duration(pointerTransition
        ? "notificationPanel.clearHoverMs" : "notificationPanel.buttonFadeMs");
    if (duration == 0 || qFuzzyCompare(button.progress, target)) {
        button.progress = target;
        updateHitsAndGlass();
        update();
        return;
    }

    QEasingCurve curve;
    if (pointerTransition)
        curve = ShellMotion::curve("notificationClear");
    else
        curve.setCustomType(dismissHoverSpringProgress);
    {
        const QSignalBlocker configuring(&button.motion);
        button.motion.setDuration(duration);
        button.motion.setEasingCurve(curve);
        button.motion.setStartValue(button.progress);
        button.motion.setEndValue(target);
        button.motion.setCurrentTime(0);
    }
    button.motion.start();
}

void NotificationPanel::activateClearButton(ClearButton &button) {
    if (!button.expanded) {
        setClearButtonExpanded(button, true, false);
        return;
    }
    m_store->clearAll();
    setClearButtonExpanded(button, false, false);
}

void NotificationPanel::ClearButton::reset() {
    motion.stop();
    hovered = false;
    expanded = false;
    progress = 0;
}

void NotificationPanel::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    constexpr int iconSize = 32;
    const int iconPixels = qCeil(iconSize * devicePixelRatioF());
    if (iconPixels != m_noticeIconPixels) {
        m_noticeIcons.clear();
        m_noticeIconPixels = iconPixels;
    }
    if (!m_notices.isEmpty()) {
        p.save();
        const qreal opacity = m_clearingAll ? 1 - m_removal.currentValue().toReal() : 1;
        p.setOpacity(opacity);
        const QRectF clear = clearButton();
        QRectF title(16, 9, width() - 36, 34);
        title.translate(presentationOffset(m_presentation), 0);
        title.setRight(qMin(title.right(), clear.left() - sideInset()));
        label(p, title, QStringLiteral("通知中心"), 18, true);
        p.setClipRect(clear, Qt::IntersectClip);
        const qreal glyphSize = ShellAppearance::number("notificationPanel.dismissGlyphSize");
        const QPointF center = clear.center();
        const QRectF glyphFrame(center.x() - glyphSize / 2, center.y() - glyphSize / 2, glyphSize, glyphSize);
        p.setOpacity(opacity * (1 - m_headerClear.progress));
        glyph(p, glyphFrame, "close", mutedInk());
        p.setOpacity(opacity * m_headerClear.progress);
        label(p, clear, clearButtonLabel, qRound(ShellAppearance::number("notificationPanel.clearLabelSize")),
              false, mutedInk(), Qt::AlignCenter);
        p.restore();
    }
    const auto noticeViewport = contentRect();
    const auto widgetViewport = widgetContentRect();
    const Row *draggedWidget = draggedWidgetRow();
    const auto paintWidget = [&](const Row& row, const QRectF& bounds) {
        if (auto* source = m_cards[row.index].source.data()) {
            source->paintSidebar(p, bounds);
        }
    };
    for (const auto &row : std::as_const(m_rows)) {
        const bool widget = row.type == RowType::Widget || row.type == RowType::EditWidgets;
        const auto &viewport = widget ? widgetViewport : noticeViewport;
        const QRectF r = displayRect(row);
        if (&row == draggedWidget || !r.intersects(viewport))
            continue;
        p.save();
        p.setClipRect(viewport, Qt::IntersectClip);
        p.setOpacity(row.contentOpacity * transitionOpacity(row));
        switch (row.type) {
        case RowType::GroupHeader:
            label(p, r, m_notices[row.index].app, 16, true);
            button(p, collapseButton(r), QStringLiteral("更少内容"));
            break;
        case RowType::Notice: {
            const auto &notice = m_notices[row.index];
            const auto iconKey = qMakePair(notice.system ? notice.appId : QString{}, notice.icon.cacheKey());
            auto *icon = m_noticeIcons.object(iconKey);
            if (!icon) {
                const auto artwork = ShellIcons::notificationIcon(notice, m_catalog);
                icon = new QImage(artwork.scaled(iconPixels, iconPixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
                m_noticeIcons.insert(iconKey, icon);
            }
            p.drawImage(QRectF(r.x() + 13, r.center().y() - iconSize / 2., iconSize, iconSize), *icon);
            const QDate date = notice.time.toLocalTime().date();
            const QDate today = QDate::currentDate();
            const auto localTime = notice.time.toLocalTime();
            const qint64 minutes = localTime.secsTo(QDateTime::currentDateTime()) / 60;
            QString time;
            if (localTime.isValid()) {
                if (date == today && minutes >= 0 && minutes < 60)
                    time = minutes == 0 ? QStringLiteral("刚刚") : QStringLiteral("%1 分钟前").arg(minutes);
                else if (date == today)
                    time = localTime.toString("H:mm");
                else if (date == today.addDays(-1))
                    time = QStringLiteral("昨天 ") + localTime.toString("H:mm");
                else
                    time = localTime.toString(QStringLiteral("M月d日 H:mm"));
            }
            QFont timeFont = font();
            timeFont.setPixelSize(11);
            timeFont.setWeight(QFont::Normal);
            const bool showsDetails = (!row.groupFront || m_expanded.contains(m_groupKeys[row.index]))
                && noticeHeight(notice, r.width() - 73, true) > noticeHeight(notice, r.width() - 73, false);
            const qreal right = r.right() - (showsDetails ? 30 : 16);
            if (showsDetails) {
                auto chevron = noticeDetailsButton(r).center();
                const qreal direction = m_expandedNotices.contains(notice.id) ? -1 : 1;
                p.setPen(QPen(mutedInk(), 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolyline(QPolygonF{chevron + QPointF(-3, -direction),
                                         chevron + QPointF(0, 2 * direction),
                                         chevron + QPointF(3, -direction)});
            }
            const qreal timeWidth = QFontMetricsF(timeFont).horizontalAdvance(time);
            const qreal left = r.left() + 57;
            const QRectF titleRect(left, r.top() + 8, qMax(0., right - left - timeWidth - 8), 19);
            QFont titleFont = font();
            titleFont.setPixelSize(13);
            titleFont.setWeight(QFont::DemiBold);
            const QString title = m_privateMode || notice.title.isEmpty() ? notice.app : notice.title;
            label(p, titleRect, QFontMetrics(titleFont).elidedText(title, Qt::ElideRight, qFloor(titleRect.width())),
                  13, true);
            label(p, QRectF(right - timeWidth, titleRect.top(), timeWidth, titleRect.height()),
                  time, 11, false, mutedInk(), Qt::AlignRight | Qt::AlignVCenter);
            const QString text = m_privateMode ? QStringLiteral("通知内容已隐藏") : notice.body;
            const QRectF bodyRect(r.x() + 57, r.y() + 29, r.width() - 73, r.height() - 39);
            label(p, bodyRect, text, 13, false, {}, Qt::AlignLeft | Qt::AlignTop
                  | Qt::TextWordWrap | Qt::TextWrapAnywhere);
            const qreal opacity = dismissButtonOpacity(row);
            if (opacity > 0) {
                p.setOpacity(p.opacity() * opacity);
                const auto dismiss = dismissButton(r);
                const qreal size = ShellAppearance::number("notificationPanel.dismissGlyphSize");
                const QRectF symbol(dismiss.center() - QPointF(size / 2, size / 2), QSizeF(size, size));
                drawReferenceIcon(p, symbol, QStringLiteral("close"), ink());
            }
            break;
        }
        case RowType::Overflow:
            label(p, r, QStringLiteral("还有 %1 个通知").arg(row.index), 11, true,
                  mutedInk(), Qt::AlignCenter);
            break;
        case RowType::ClearFooter: {
            p.setClipRect(r, Qt::IntersectClip);
            const qreal opacity = p.opacity();
            const int fontSize = qRound(ShellAppearance::number("notificationPanel.clearLabelSize"));
            p.setOpacity(opacity * (1 - m_footerClear.progress));
            label(p, r, clearFooterLabel, fontSize, false, mutedInk(), Qt::AlignCenter);
            p.setOpacity(opacity * m_footerClear.progress);
            label(p, r, clearFooterExpandedLabel, fontSize, false, mutedInk(), Qt::AlignCenter);
            break;
        }
        case RowType::EditWidgets:
            label(p, r, QStringLiteral("编辑小组件"), 13, true, {}, Qt::AlignCenter);
            break;
        case RowType::Widget:
            paintWidget(row, r);
            if (m_widgetRemoveTarget == m_cards[row.index].id) {
                const QRectF close = dismissButton(r);
                glyph(p, close.adjusted(5, 5, -5, -5), "close");
            }
            break;
        }
        p.restore();
    }
    if (draggedWidget) {
        p.save();
        p.setClipRect(widgetViewport, Qt::IntersectClip);
        paintWidget(*draggedWidget, draggedWidgetRect());
        p.restore();
    }
}

void NotificationPanel::updateDismissButtons() {
    QString target;
    if (m_hover >= 0 && m_hover < m_hits.size()) {
        const auto &id = m_hits[m_hover].id;
        for (const auto &row : std::as_const(m_rows)) {
            if (row.type != RowType::Notice || !row.interactive || isRemoving(row))
                continue;
            const auto &notice = m_notices.at(row.index);
            const QString noticeHit = "notice:" + notice.id;
            const auto &group = m_groupKeys[row.index];
            const bool stack = row.groupFront && !m_expanded.contains(group);
            if (id == noticeHit || id == (stack ? "dismissGroup:" + group : "dismiss:" + notice.id)) {
                target = noticeHit;
                break;
            }
        }
    }
    if (target == m_dismissTarget)
        return;
    m_buttonFade.stop();
    m_dismissTarget = target;
    m_dismissStart = m_dismissOpacity;
    if (!target.isEmpty() && !m_dismissStart.contains(target))
        m_dismissStart.insert(target, 0);
    WindowTransitions::startOpacity(m_buttonFade, 0., 1.,
        ShellMotion::duration("notificationPanel.buttonFadeMs"), m_buttonFade.easingCurve());
    update();
}

QString NotificationPanel::widgetGridKey(const Row &row) const {
    if (row.type == RowType::Widget)
        return "widget:" + m_cards[row.index].id;
    return row.type == RowType::EditWidgets ? QStringLiteral("editSidebar") : QString{};
}

NotificationPanel::WidgetPositions
NotificationPanel::widgetPositions(const QVector<Row> &rows, bool displayed) const {
    WidgetPositions positions;
    for (const auto &row : rows) {
        const auto key = widgetGridKey(row);
        if (!key.isEmpty())
            positions.insert(key, displayRect(row, displayed).topLeft());
    }
    return positions;
}

NotificationPanel::WidgetPositions NotificationPanel::widgetOffsets(const WidgetPositions &positions) const {
    WidgetPositions offsets;
    for (const auto &row : m_rows) {
        const auto key = widgetGridKey(row);
        const auto position = positions.constFind(key);
        if (position == positions.cend())
            continue;
        const auto offset = position.value() - displayRect(row, false).topLeft();
        if (!offset.isNull())
            offsets.insert(key, offset);
    }
    return offsets;
}

void NotificationPanel::animateWidgetGrid(WidgetPositions from, WidgetPositions to) {
    m_widgetGridMotion.stop();
    m_widgetGridTo = std::move(to);
    if (from == m_widgetGridTo) {
        m_widgetGridFrom.clear();
        m_widgetGridProgress = 1;
        return;
    }
    m_widgetGridFrom = std::move(from);
    m_widgetGridProgress = 0;
    {
        const QSignalBlocker configuring(&m_widgetGridMotion);
        const qreal response = ShellAppearance::number("notificationPanel.widgetReorderResponseMs");
        const qreal frequency = 2 * std::acos(-1.0) / response;
        m_widgetGridMotion.setDuration(qCeil(widgetGridSpringHorizon() / frequency));
        m_widgetGridMotion.setCurrentTime(0);
    }
    m_widgetGridMotion.start();
}

void NotificationPanel::updateWidgetDragLayout() {
    const auto *source = draggedWidgetRow();
    const auto destination = widgetDropIndex(m_dragPointer);
    WidgetPositions target;
    if (source && destination >= 0 && source->index != destination)
        target = widgetOffsets(widgetPositions(widgetRows(m_widgetTop, source->index, destination), false));
    if (target != m_widgetGridTo)
        animateWidgetGrid(widgetOffsets(widgetPositions(m_rows, true)), std::move(target));
}

const NotificationPanel::Row *NotificationPanel::widgetRowAt(const QPointF &point, bool displayed) const {
    if (!widgetContentRect().contains(point))
        return nullptr;
    for (const auto &row : m_rows)
        if (row.type == RowType::Widget && displayRect(row, displayed).contains(point))
            return &row;
    return nullptr;
}

qsizetype NotificationPanel::widgetDropIndex(const QPointF &point) const {
    if (m_cards.isEmpty())
        return -1;
    const qreal left = sideInset() + presentationOffset(m_presentation);
    const QRectF grid(left, 0, cardWidth(2), contentRect().bottom());
    if (!grid.contains(point))
        return -1;

    const auto *targetRow = widgetRowAt(point, false);
    if (targetRow) {
        const qsizetype target = targetRow->index;
        // Remove the dragged widget before resolving the insertion index.
        const auto before = m_cards.cbegin() + target;
        const bool sourcePrecedesTarget = std::any_of(m_cards.cbegin(), before, [this](const auto &card) {
            return card.id == m_dragWidget;
        });
        return target - sourcePrecedesTarget;
    }

    const auto first = std::find_if(m_rows.cbegin(), m_rows.cend(), [](const Row &row) {
        return row.type == RowType::Widget;
    });
    if (first == m_rows.cend())
        return -1;
    if (point.y() < displayRect(*first, false).top())
        return 0;
    const auto last = first + m_cards.size() - 1;
    if (point.y() > displayRect(*last, false).bottom())
        return m_cards.size() - 1;
    return -1;
}

const NotificationPanel::Row *NotificationPanel::draggedWidgetRow() const {
    if (!m_draggingWidget)
        return nullptr;
    for (const auto &row : m_rows)
        if (row.type == RowType::Widget && m_cards.at(row.index).id == m_dragWidget)
            return &row;
    return nullptr;
}

QRectF NotificationPanel::draggedWidgetRect() const {
    return m_dragStartFrame.translated(m_dragPointer - m_dragOrigin);
}

void NotificationPanel::finishWidgetDrag(qsizetype destination) {
    const auto source = m_dragWidget;
    auto positions = widgetPositions(m_rows, true);
    positions.insert("widget:" + source, draggedWidgetRect().topLeft());
    resetWidgetDrag();
    moveWidget(source, destination);
    animateWidgetGrid(widgetOffsets(positions), {});
    updateHitsAndGlass();
    update();
}

void NotificationPanel::resetWidgetDrag() {
    m_widgetGridMotion.stop();
    m_widgetGridFrom.clear();
    m_widgetGridTo.clear();
    m_widgetGridProgress = 1;
    m_draggingWidget = false;
    m_dragWidget.clear();
    m_dragStartFrame = {};
}

void NotificationPanel::moveWidget(const QString &id, qsizetype destination) {
    QStringList order;
    for (const auto &card : m_cards)
        order.append(card.id);
    const qsizetype from = order.indexOf(id);
    if (from < 0 || destination < 0 || destination >= order.size() || from == destination)
        return;
    order.move(from, destination);
    auto *prefs = ShellPreferences::instance();
    prefs->setValue("shell/sidebar/widgets", order);
    prefs->setValue("shell/sidebar/customized", true);
}

void NotificationPanel::removeSidebarWidget(const QString &id) {
    QStringList order;
    for (const auto &card : std::as_const(m_cards))
        if (card.id != id)
            order.append(card.id);
    auto *prefs = ShellPreferences::instance();
    auto instances = prefs->value("shell/sidebar/instances").toMap();
    instances.remove(id);
    saveSidebarWidgets(order, instances);
    m_widgetRemoveTarget.clear();
    refreshCards();
}

void NotificationPanel::updateWidgetRemoveTarget(const QPointF &position, Qt::KeyboardModifiers modifiers) {
    QString target;
    if (modifiers.testFlag(Qt::AltModifier) && !m_draggingWidget) {
        // Keep the affordance active while moving from the widget to its offset button.
        for (const auto &row : std::as_const(m_rows)) {
            if (row.type != RowType::Widget)
                continue;
            const QRectF frame = displayRect(row);
            const QString &id = m_cards[row.index].id;
            if ((frame.contains(position) || (id == m_widgetRemoveTarget && dismissButton(frame).contains(position)))
                && widgetContentRect().contains(position)) {
                target = id;
                break;
            }
        }
    }
    if (m_widgetRemoveTarget == target)
        return;
    m_widgetRemoveTarget = target;
    updateHitsAndGlass();
    update();
}

void NotificationPanel::prepareNoticeSwipe(const QPointF &position, quint64 timestamp) {
    const int hit = hitAt(position);
    if (hit < 0 || !m_hits[hit].id.startsWith("notice:") || !m_removing.isEmpty())
        return;
    const auto id = m_hits[hit].id.mid(7);
    const auto row = std::find_if(m_rows.cbegin(), m_rows.cend(), [&](const auto &item) {
        return item.type == RowType::Notice && m_notices[item.index].id == id;
    });
    if (row == m_rows.cend())
        return;
    const auto &group = m_groupKeys[row->index];
    m_noticeSwipe.tracksGroup = row->groupFront && !m_expanded.contains(group);
    m_noticeSwipe.ids = m_noticeSwipe.tracksGroup ? m_groupMembers.value(group) : QSet<QString>{id};
    m_noticeSwipe.origin = position;
    m_noticeSwipe.timestamp = timestamp;
}

bool NotificationPanel::updateNoticeSwipe(const QPointF &position, quint64 timestamp) {
    if (m_noticeSwipe.ids.isEmpty())
        return false;
    const QPointF delta = position - m_noticeSwipe.origin;
    const qreal horizontal = qAbs(delta.x());
    const qreal vertical = qAbs(delta.y());
    const qreal threshold = ShellAppearance::number("notificationPanel.swipeDistance");
    if (!m_noticeSwipe.active && qMax(horizontal, vertical) < threshold)
        return false;
    cancelPressedHit();
    if (!m_noticeSwipe.active && vertical > horizontal) {
        m_noticeSwipe = {};
        return false;
    }
    m_noticeSwipe.active = true;
    const qreal translation = layoutDirection() == Qt::RightToLeft ? -delta.x() : delta.x();
    if (translation != m_noticeSwipe.translation && timestamp > m_noticeSwipe.timestamp)
        m_noticeSwipe.velocity = 1000 * (translation - m_noticeSwipe.translation)
                                / (timestamp - m_noticeSwipe.timestamp);
    m_noticeSwipe.translation = translation;
    m_noticeSwipe.timestamp = timestamp;
    updateHitsAndGlass();
    update();
    return true;
}

NotificationPanel::CardTransition NotificationPanel::noticeSwipeTransition(const QString &id) const {
    const bool dragging = m_noticeSwipe.active && m_noticeSwipe.ids.contains(id);
    const bool returning = !dragging && m_returningSwipe.ids.contains(id)
                           && m_noticeSwipeReturn.state() != QAbstractAnimation::Stopped;
    if (!dragging && !returning)
        return {};
    const auto &swipe = returning ? m_returningSwipe : m_noticeSwipe;
    const qreal backLimit = ShellAppearance::number("notificationPanel.swipeBackLimit");
    qreal offset = qMax(-backLimit, swipe.translation);
    if (returning) {
        const qreal seconds = m_noticeSwipeReturn.currentTime() / 1000.;
        const qreal stiffness = ShellAppearance::number("notificationPanel.swipeReturnStiffness");
        const qreal damping = ShellAppearance::number("notificationPanel.swipeReturnDamping");
        const qreal root = std::sqrt(damping * damping - 4 * stiffness);
        const qreal fast = (damping + root) / 2;
        const qreal slow = stiffness / fast;
        const qreal initialVelocity = swipe.velocity / stiffness;
        const qreal fastWeight = (initialVelocity - slow) / (fast - slow);
        offset *= (1 - fastWeight) * std::exp(-slow * seconds) + fastWeight * std::exp(-fast * seconds);
    }
    if (swipe.tracksGroup && offset < 0)
        offset *= ShellAppearance::number("notificationPanel.swipeGroupBackFraction");
    const qreal direction = layoutDirection() == Qt::RightToLeft ? -1 : 1;
    return {direction * offset / preferredPanelWidth(), 1};
}

NotificationPanel::CardTransition NotificationPanel::currentNoticeTransition(const QString &id) const {
    const auto insertion = insertionTransition(id);
    const auto swipe = noticeSwipeTransition(id);
    return {insertion.slide + swipe.slide, insertion.opacity * swipe.opacity};
}

void NotificationPanel::finishNoticeSwipe(bool commit) {
    if (commit) {
        m_noticeSwipe.committing = true;
        const auto ids = m_noticeSwipe.ids;
        m_store->clearNotifications(ids);
    }
    if (commit || m_noticeSwipe.translation == 0) {
        m_noticeSwipe = {};
        updateHitsAndGlass();
        update();
        return;
    }
    m_noticeSwipeReturn.stop();
    m_returningSwipe = std::exchange(m_noticeSwipe, {});
    const qreal stiffness = ShellAppearance::number("notificationPanel.swipeReturnStiffness");
    const qreal damping = ShellAppearance::number("notificationPanel.swipeReturnDamping");
    const qreal slow = 2 * stiffness / (damping + std::sqrt(damping * damping - 4 * stiffness));
    {
        const QSignalBlocker configuring(&m_noticeSwipeReturn);
        m_noticeSwipeReturn.setDuration(qCeil(-1000 * std::log(.001) / slow));
        m_noticeSwipeReturn.setCurrentTime(0);
    }
    m_noticeSwipeReturn.start();
    updateHitsAndGlass();
    update();
}

void NotificationPanel::mousePressEvent(QMouseEvent *event) {
    if (m_closing)
        return;
    if (event->button() == Qt::LeftButton) {
        updateWidgetRemoveTarget(event->position(), event->modifiers());
        const int hit = hitAt(event->position());
        updateClearButtonHover(hit >= 0 ? m_hits[hit].id : QString{});
        finishHorizontalScroll(false);
        m_noticeSwipe = {};
        prepareNoticeSwipe(event->position(), event->timestamp());
        m_dragOrigin = event->position();
        m_dragPointer = m_dragOrigin;
        const auto *row = hit >= 0 && m_hits.at(hit).id.startsWith("removeWidget:")
            ? nullptr : widgetRowAt(m_dragOrigin, true);
        m_dragWidget = row ? m_cards[row->index].id : QString{};
        m_dragStartFrame = row ? displayRect(*row) : QRectF{};
    }
    ShellSurface::mousePressEvent(event);
}

void NotificationPanel::mouseMoveEvent(QMouseEvent *event) {
    if (m_closing)
        return;
    updateWidgetRemoveTarget(event->position(), event->modifiers());
    if (event->buttons().testFlag(Qt::LeftButton) && updateNoticeSwipe(event->position(), event->timestamp())) {
        event->accept();
        return;
    }
    const bool canDrag = !m_dragWidget.isEmpty() && event->buttons().testFlag(Qt::LeftButton);
    const qreal dragDistance = ShellAppearance::number("notificationPanel.widgetDragDistance");
    if (canDrag && (m_draggingWidget || QLineF(m_dragOrigin, event->position()).length() >= dragDistance)) {
        m_draggingWidget = true;
        cancelPressedHit();
        m_dragPointer = event->position();
        updateWidgetDragLayout();
        updateHitsAndGlass();
        update();
    }
    const int hit = hitAt(event->position());
    updateClearButtonHover(hit >= 0 ? m_hits[hit].id : QString{});
    ShellSurface::mouseMoveEvent(event);
    updateDismissButtons();
}

void NotificationPanel::mouseReleaseEvent(QMouseEvent *event) {
    if (m_closing)
        return;
    if (event->button() == Qt::LeftButton && m_noticeSwipe.active) {
        updateNoticeSwipe(event->position(), event->timestamp());
        const bool commit = m_removing.isEmpty() && m_noticeSwipe.translation > 0 && m_noticeSwipe.velocity >= 0;
        finishNoticeSwipe(commit);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton)
        m_noticeSwipe = {};
    if (event->button() == Qt::LeftButton && m_draggingWidget) {
        m_dragPointer = event->position();
        finishWidgetDrag(widgetDropIndex(m_dragPointer));
        event->accept();
        return;
    }
    m_dragWidget.clear();
    const QScopedValueRollback modifiers(m_activationModifiers, event->modifiers());
    ShellSurface::mouseReleaseEvent(event);
}

void NotificationPanel::leaveEvent(QEvent *event) {
    updateClearButtonHover({});
    updateWidgetRemoveTarget({}, Qt::NoModifier);
    ShellSurface::leaveEvent(event);
    updateDismissButtons();
}

void NotificationPanel::keyPressEvent(QKeyEvent *event) {
    if (m_closing)
        return;
    if (event->key() == Qt::Key_Escape && m_horizontalScroll != HorizontalScroll::None) {
        finishHorizontalScroll(false);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && m_noticeSwipe.active) {
        finishNoticeSwipe(false);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && m_draggingWidget) {
        cancelPressedHit();
        finishWidgetDrag();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Alt)
        updateWidgetRemoveTarget(mapFromGlobal(QCursor::pos()), Qt::AltModifier);
    const int previousKeyboard = m_keyboard;
    const QScopedValueRollback modifiers(m_activationModifiers, event->modifiers());
    ShellSurface::keyPressEvent(event);
    if (isVisible() && m_keyboard != previousKeyboard)
        updateGlass();
}

void NotificationPanel::keyReleaseEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Alt)
        updateWidgetRemoveTarget({}, Qt::NoModifier);
    ShellSurface::keyReleaseEvent(event);
}

bool NotificationPanel::handleHorizontalScroll(const QWheelEvent &event) {
    if (event.phase() == Qt::ScrollEnd) {
        const bool active = m_horizontalScroll != HorizontalScroll::None;
        finishHorizontalScroll(true);
        return active;
    }
    if (event.phase() == Qt::ScrollMomentum || m_closing || m_draggingWidget || event.buttons())
        return m_horizontalScroll != HorizontalScroll::None;

    const QPoint delta = event.pixelDelta().isNull() ? event.angleDelta() / 2 : event.pixelDelta();
    if (m_horizontalScroll == HorizontalScroll::None) {
        if (delta.x() == 0 || qAbs(delta.x()) <= qAbs(delta.y())
            || m_panelMotion.state() != QAbstractAnimation::Stopped)
            return false;
        m_noticeSwipe = {};
        if (event.position().x() < width() - sideInset())
            prepareNoticeSwipe(event.position(), event.timestamp());
        m_horizontalScroll = m_noticeSwipe.ids.isEmpty() ? HorizontalScroll::Sidebar : HorizontalScroll::Card;
        m_horizontalOffset = 0;
        m_horizontalTime = event.timestamp();
    }
    if (m_horizontalScroll == HorizontalScroll::Card) {
        m_horizontalOffset += delta.x();
        updateNoticeSwipe(m_noticeSwipe.origin + QPointF(m_horizontalOffset, 0), event.timestamp());
    } else {
        const qreal width = preferredPanelWidth();
        const qreal previous = m_horizontalOffset;
        m_horizontalOffset = qBound(0., previous + delta.x(), width);
        if (event.timestamp() > m_horizontalTime)
            m_presentationVelocity = 1000 * (previous - m_horizontalOffset)
                / (width * (event.timestamp() - m_horizontalTime));
        m_horizontalTime = event.timestamp();
        applyPresentation(1 - m_horizontalOffset / width);
    }
    // Windows can deliver horizontal wheel deltas without scroll phases.
    m_horizontalScrollEnd.start();
    return true;
}

void NotificationPanel::finishHorizontalScroll(bool allowCommit) {
    m_horizontalScrollEnd.stop();
    const auto gesture = std::exchange(m_horizontalScroll, HorizontalScroll::None);
    if (gesture == HorizontalScroll::Card) {
        const bool commit = allowCommit && m_noticeSwipe.active && m_removing.isEmpty()
            && m_noticeSwipe.translation > 0 && m_noticeSwipe.velocity >= 0;
        finishNoticeSwipe(commit);
    } else if (gesture == HorizontalScroll::Sidebar) {
        const qreal width = preferredPanelWidth();
        m_closing = allowCommit && m_horizontalOffset >= width / 3;
        animateGesturePresentation(m_closing ? 0 : 1);
    }
}

void NotificationPanel::wheelEvent(QWheelEvent *e) {
    if (handleHorizontalScroll(*e) || m_closing) {
        e->accept();
        return;
    }
    const int delta = e->pixelDelta().isNull() ? e->angleDelta().y() / 2 : e->pixelDelta().y();
    m_scroll = qBound(0, m_scroll - delta,
                      qMax(0, m_contentHeight - qFloor(contentRect().bottom())));
    updateHitsAndGlass();
    update();
    e->accept();
}
void NotificationPanel::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    if (isVisible())
        refreshCards();
}
void NotificationPanel::showEvent(QShowEvent *e) {
    refreshCards();
    ShellSurface::showEvent(e);
}
void NotificationPanel::hideEvent(QHideEvent *e) {
    SystemResourceCard::watch(this, 0);
    DesktopWidget::closeSidebarLibrary(this);
    m_refresh.stop();
    m_horizontalScrollEnd.stop();
    m_horizontalScroll = HorizontalScroll::None;
    m_presentationFrame.cancel();
    m_panelMotion.stop();
    m_gesturePresentation.clear();
    m_presentationVelocity = 0;
    m_detailMotion.stop();
    m_detailFrom.clear();
    m_detailProgress.clear();
    m_expandedNotices.clear();
    m_widgetRemoveTarget.clear();
    m_buttonFade.stop();
    m_headerClear.reset();
    m_footerClear.reset();
    m_insertion.stop();
    m_insertions.clear();
    m_removal.stop();
    m_noticeSwipeReturn.stop();
    m_noticeSwipe = {};
    m_returningSwipe = {};
    m_removing.clear();
    m_removalRemaining.clear();
    m_removalNoticeTargets.clear();
    m_removalFooterTarget = {};
    m_clearingAll = false;
    m_notices.clear();
    m_noticeHeights.clear();
    m_noticeIcons.clear();
    m_rows.clear();
    m_dismissTarget.clear();
    m_dismissOpacity.clear();
    m_dismissStart.clear();
    resetWidgetDrag();
    m_closing = false;
    m_groupAnimation.stop();
    m_groupTransitions.clear();
    m_store->setVisible(false);
    ShellSurface::hideEvent(e);
}
void NotificationPanel::contextMenuEvent(QContextMenuEvent *e) {
    const int hit = hitAt(e->pos());
    const QString target = hit >= 0 ? m_hits[hit].id : QString{};
    auto *menu = LiquidGlassMenu::reusable(this, QStringLiteral("context"));
    if (!menu)
        return;
    auto add = [&](const QString &title, std::function<void()> call) {
        connect(menu->addAction(title), &QAction::triggered, menu, std::move(call));
    };
    if (target.startsWith("notice:")) {
        const QString id = target.mid(7);
        for (const auto &n : m_store->notifications())
            if (n.id == id) {
                if (n.system) {
                    add(QStringLiteral("打开通知"), [this, n] { openNoticeSource(n); });
                    add(QStringLiteral("打开来源应用"), [this, n] {
                        if (NotificationStore::openSource(n))
                            dismiss();
                        else
                            QToolTip::showText(QCursor::pos(), QStringLiteral("无法打开通知来源应用"), this);
                    });
                    add(QStringLiteral("在 Windows 通知中心操作…"), [this] {
                        dismiss();
                        SystemControls::openNotificationCenter();
                    });
                    add(QStringLiteral("Windows 通知设置…"), [] { SystemControls::openSettings("notifications"); });
                } else {
                    auto *preferences = ShellPreferences::instance();
                    if (NotificationStore::localAlertsMuted())
                        add(QStringLiteral("取消静音"), [preferences] {
                            preferences->setValue(NotificationStore::muteUntilSetting, qint64(0));
                        });
                    for (const int hours : {1, 24})
                        add(hours == 1 ? QStringLiteral("静音一小时") : QStringLiteral("静音一天"),
                            [preferences, hours] {
                                preferences->setValue(NotificationStore::muteUntilSetting,
                                    QDateTime::currentDateTime().addSecs(hours * 3600).toMSecsSinceEpoch());
                            });
                }
                add(QStringLiteral("清除此通知"), [this, id] { m_store->clear(id); });
                add(QStringLiteral("清除此应用的通知"),
                    [this, app = n.appId] { m_store->clearGroup(app); });
                auto *preferences = ShellPreferences::instance();
                const auto mode = groupingMode(preferences->value(groupingPreference).toMap(), n.appId);
                const QStringList groupingLabels{QStringLiteral("通知分组：自动"),
                    QStringLiteral("通知分组：按来源"), QStringLiteral("通知分组：关闭")};
                for (int i = 0; i < groupingLabels.size(); ++i) {
                    auto *action = menu->addAction(groupingLabels[i]);
                    action->setCheckable(true);
                    action->setChecked(i == int(mode));
                    connect(action, &QAction::triggered, menu, [preferences, app = n.appId, i] {
                        auto grouping = preferences->value(groupingPreference).toMap();
                        if (i == int(NotificationGrouping::Automatic))
                            grouping.remove(app);
                        else
                            grouping.insert(app, i);
                        preferences->setValue(groupingPreference, grouping);
                    });
                }
                break;
            }
    }
    if (target.startsWith("widget:")) {
        const QString id = target.mid(7);
        for (const auto &card : std::as_const(m_cards)) {
            if (card.id != id || !card.source)
                continue;
            const auto source = card.source;
            const auto sizes = source->cardSizeVariants();
            if (sizes.size() > 1) {
                const bool sidebarOnly = source->isSidebarOnly();
                menu->addAction(sidebarOnly ? QStringLiteral("侧栏尺寸")
                                            : QStringLiteral("桌面与侧栏尺寸"))->setEnabled(false);
                for (const int variant : sizes) {
                    auto *choice = menu->addAction(WidgetGeometry::sizeLabel(source->cardKind(), variant));
                    choice->setCheckable(true);
                    choice->setChecked(source->cardVariant() == variant);
                    connect(choice, &QAction::triggered, menu, [this, source, variant, sidebarOnly] {
                        if (!source)
                            return;
                        if (sidebarOnly) {
                            auto *prefs = ShellPreferences::instance();
                            auto instances = prefs->value("shell/sidebar/instances").toMap();
                            auto spec = instances.value(source->instanceId()).toMap();
                            if (!spec.isEmpty()) {
                                spec.insert("variant", variant);
                                instances.insert(source->instanceId(), spec);
                                prefs->setValue("shell/sidebar/instances", instances);
                            }
                            return;
                        }
                        if (source->setCardVariant(variant))
                            refreshCards();
                        else
                            QToolTip::showText(QCursor::pos(), QStringLiteral("桌面空位不足，已保留原尺寸"), this);
                    });
                }
                menu->addSeparator();
            }
            if (source->cardKind() == DesktopWidget::CardKind::SystemResources) {
                menu->addAction(QStringLiteral("显示样式"))->setEnabled(false);
                for (int style = 0; style < SystemResourceCard::styleCount; ++style) {
                    auto* choice = menu->addAction(SystemResourceCard::styleName(style));
                    choice->setCheckable(true);
                    choice->setChecked(source->resourceStyle() == style);
                    connect(choice, &QAction::triggered, menu, [this, source, style] {
                        if (!source)
                            return;
                        if (source->isSidebarOnly()) {
                            auto* prefs = ShellPreferences::instance();
                            auto instances = prefs->value("shell/sidebar/instances").toMap();
                            auto spec = instances.value(source->instanceId()).toMap();
                            if (spec.isEmpty())
                                return;
                            spec.insert("resourceStyle", style);
                            instances.insert(source->instanceId(), spec);
                            if (!prefs->setValue("shell/sidebar/instances", instances))
                                return;
                        }
                        const QPointer<NotificationPanel> host(this);
                        source->setResourceStyle(style, true, [host] {
                            if (host && host->isVisible())
                                host->update();
                        });
                        if (!source->isSidebarOnly())
                            source->saveConfiguration();
                    });
                }
                menu->addSeparator();
            }
            break;
        }
        for (int direction : {-1, 1})
            add(direction < 0 ? QStringLiteral("上移") : QStringLiteral("下移"),
                [this, id, direction] {
                    for (qsizetype index = 0; index < m_cards.size(); ++index) {
                        if (m_cards.at(index).id != id)
                            continue;
                        const auto next = index + direction;
                        if (next >= 0 && next < m_cards.size())
                            moveWidget(id, next);
                        break;
                    }
                });
        add(QStringLiteral("从侧栏移除"), [this, id] { removeSidebarWidget(id); });
    }
    add(QStringLiteral("显示全部桌面小组件"), [this] {
        ShellPreferences::instance()->setValue("shell/sidebar/customized", false);
        refreshCards();
    });
    if (!m_store->connected())
        add(QStringLiteral("连接系统通知…"), [this] { m_store->connectSystem(); });
    add(QStringLiteral("Windows 通知中心"), [] { SystemControls::openNotificationCenter(); });
    add(QStringLiteral("通知设置…"), [this] { m_action("settings:Notifications"); });
    menu->popupContext(e);
}
