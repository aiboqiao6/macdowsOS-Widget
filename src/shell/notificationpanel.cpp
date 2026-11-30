#include "notificationpanel.h"
#include "menubarwindow.h"
#include "shellappearance.h"
#include "shellpreferences.h"
#include "shellmotion.h"
#include "systemcontrols.h"
#include "ui/liquidglassmenu.h"
#include "widgets/desktopwidget.h"
#include <QContextMenuEvent>
#include <QCursor>
#include <QDateTime>
#include <QHideEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
const QString groupingPreference = QStringLiteral("shell/notifications/grouping");
enum class NotificationGrouping { Automatic, Source, Off };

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

}

NotificationPanel::NotificationPanel(NotificationStore *store,
                                     std::function<void(const QString &)> action,
                                     MenuBarWindow *menuBar)
    : ShellSurface("desktopNotificationCenter", true), m_store(store), m_menuBar(menuBar),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("通知中心"));
    setDismissOnOutside(true);
    setGlassObjectVisible(0, false);
    connect(store, &NotificationStore::changed, this, &NotificationPanel::rebuild);
    connect(store, &NotificationStore::previewVisibilityChanged, this, &NotificationPanel::rebuild);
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
                if (key.startsWith("shell/sidebar/") && isVisible())
                    refreshCards();
                else if (key.startsWith("shell/notifications/") &&
                         key != NotificationStore::previewSetting)
                    rebuild();
                else if ((key == "shell/motion" || key.isEmpty()) && !ShellMotion::enabled()) {
                    m_groupAnimation.stop();
                    m_groupTransitions.clear();
                    layoutRows();
                }
            });
}
bool NotificationPanel::isOutsidePressExempt(const QPoint &point) const {
    return m_menuBar && m_menuBar->isItemAt("clock", point);
}

void NotificationPanel::open(QScreen *target, const QRect &clockAnchor) {
    if (!target)
        target = QGuiApplication::primaryScreen();
    if (!target)
        return;
    const QRect area = target->availableGeometry();
    const int margin = qMin(qRound(ShellAppearance::number("notificationPanel.margin")),
                            (qMin(area.width(), area.height()) - 1) / 2);
    const QRect viewport = area.adjusted(margin, margin, -margin, -margin);
    const int width = qMin(qRound(ShellAppearance::number("notificationPanel.preferredWidth")),
                           viewport.width());
    const int gap = qRound(ShellAppearance::number("notificationPanel.anchorGap"));
    const int barBottom = clockAnchor.isEmpty()
        ? target->geometry().top() + qRound(ShellAppearance::number("bar.height"))
        : clockAnchor.bottom() + 1;
    const int top = qBound(viewport.top(), barBottom + gap, viewport.bottom());
    m_scroll = 0;
    const bool wasVisible = isVisible();
    present(QRect(viewport.right() + 1 - width, top, width, viewport.bottom() + 1 - top));
    m_store->setVisible(true);
    if (wasVisible)
        refreshCards();
    m_refresh.start();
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
    const QStringList names = {"电池", "天气", "时钟", "词典", "音乐", "倒数日", "自定义组件"};
    for (const QString &id : order)
        for (auto *source : sources)
            if (source->instanceId() == id) {
                m_cards.append({id, names.value(int(source->cardKind())),
                                source->renderSidebar(width() - 32, devicePixelRatioF()), source});
                break;
            }
    setProperty("sidebarWidgetCount", m_cards.size());
    rebuild();
}
void NotificationPanel::rebuild() {
    if (!isVisible())
        return;
    m_notices = m_store->notifications();
    m_privateMode = !m_store->showsPreviews();
    m_status = m_store->systemStatus();
    layoutRows();
}

void NotificationPanel::layoutRows() {
    if (!isVisible())
        return;
    updateRows();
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
    if (!ShellMotion::enabled()) {
        m_groupTransitions.clear();
    } else {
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
    }
    if (!m_groupTransitions.isEmpty())
        m_groupAnimation.start();
    layoutRows();
}

QRectF NotificationPanel::contentRect() const {
    return QRectF(0, 46, width(), qMax(0, height() - 98));
}

QRectF NotificationPanel::editButton() const {
    QFont face = font();
    face.setPixelSize(13);
    const QFontMetricsF metrics(face);
    const qreal buttonWidth = qMin(qMax(0, width() - 32),
        qCeil(metrics.horizontalAdvance(QStringLiteral("编辑小组件"))) + 32);
    return QRectF((width() - buttonWidth) / 2, height() - 42, buttonWidth, 29);
}

QRectF NotificationPanel::collapseButton(const QRectF &header) const {
    QFont face = font();
    face.setPixelSize(13);
    const qreal width = QFontMetricsF(face).horizontalAdvance(QStringLiteral("更少内容")) + 24;
    return QRectF(header.right() - width, header.top(), width, header.height());
}

QRectF NotificationPanel::dismissButton(const QRectF &notice) const {
    return QRectF(notice.left() - 5, notice.top() - 5, 19, 19);
}

void NotificationPanel::updateRows() {
    QHash<QString, QVector<int>> groups;
    QStringList apps;
    m_groupKeys.clear();
    m_groupMembers.clear();
    const auto preferences = ShellPreferences::instance()->value(groupingPreference).toMap();
    for (int i = 0; i < m_notices.size(); ++i) {
        const auto &notice = m_notices[i];
        const auto appId = notificationGroupKey(notice, groupingMode(preferences, notice.appId));
        m_groupKeys.append(appId);
        m_groupMembers[appId].insert(notice.id);
        if (!groups.contains(appId))
            apps.append(appId);
        groups[appId].append(i);
    }
    for (auto it = m_expanded.begin(); it != m_expanded.end();) {
        if (groups.value(*it).size() < 2)
            it = m_expanded.erase(it);
        else
            ++it;
    }

    for (auto it = m_groupTransitions.begin(); it != m_groupTransitions.end();) {
        if (groups.value(it.key()).size() < 2
            || m_groupAnimation.currentTime() - it->startTime >= groupSpringDuration())
            it = m_groupTransitions.erase(it);
        else
            ++it;
    }

    m_rows.clear();
    qreal y = 48;
    if (m_notices.isEmpty()) {
        m_rows.append({RowType::Empty, QRectF(16, y, width() - 32, 86)});
        y += 100;
    }
    for (const auto &appId : apps) {
        const auto &group = groups[appId];
        const qreal expansion = groupExpansion(appId);
        if (expansion > 0)
            m_rows.append({RowType::GroupHeader, QRectF(20, y, width() - 40, 25),
                           group.first(), expansion});

        const auto noticeHeight = [&](int index) -> qreal {
            if (m_privateMode || m_notices[index].body.isEmpty())
                return 56;
            QFont bodyFont = font();
            bodyFont.setPixelSize(13);
            bodyFont.setWeight(QFont::Normal);
            const QFontMetricsF metrics(bodyFont);
            const QRectF bounds(0, 0, qMax(1, width() - 32 - 73), 0);
            const qreal height = metrics.boundingRect(bounds, Qt::TextWordWrap | Qt::TextWrapAnywhere,
                m_notices[index].body).height();
            return qMax(56, 40 + qMin(qCeil(height), qCeil(4 * metrics.lineSpacing())));
        };
        const qreal firstHeight = noticeHeight(group.first());
        const qreal collapsedEnd = y + firstHeight + 22;
        qreal expandedY = y + 34;
        const qsizetype firstRow = m_rows.size();
        const qsizetype count = expansion == 0 ? qMin(qsizetype(3), group.size()) : group.size();
        for (qsizetype i = 0; i < count; ++i) {
            const qreal rowHeight = noticeHeight(group[i]);
            const int stackInset = i == 0 ? 0 : i == 1 ? 3 : 7;
            const int stackOffset = i == 0 ? 0 : i == 1 ? 5 : 10;
            const QRectF stacked(16 + stackInset, y + stackOffset, width() - 32 - 2 * stackInset, firstHeight);
            const QRectF spread(16, expandedY, width() - 32, rowHeight);
            const QRectF rect(stacked.topLeft() + (spread.topLeft() - stacked.topLeft()) * expansion,
                             stacked.size() + (spread.size() - stacked.size()) * expansion);
            // Keep the fronts of overlapping cards above the cards emerging behind them.
            m_rows.append({RowType::Notice, rect, group[i], i == 0 ? 1 : expansion,
                           i == 0 || expansion == 1, i == 0 && group.size() > 1});
            expandedY += rowHeight + 10;
        }
        if (expansion < 1)
            std::reverse(m_rows.begin() + firstRow, m_rows.end());
        y = collapsedEnd + (expandedY - collapsedEnd) * expansion;
    }
    if (!m_store->connected()) {
        m_rows.append({RowType::Connection, QRectF(16, y, width() - 32, 68)});
        y += 80;
    }
    if (!m_store->connected() && !m_status.isEmpty()) {
        m_rows.append({RowType::Status, QRectF(23, y, width() - 46, 69)});
        y += 79;
    }
    for (int i = 0; i < m_cards.size(); ++i) {
        const auto &image = m_cards[i].image;
        const qreal rowHeight = image.isNull() ? 100 : image.height() / image.devicePixelRatio();
        m_rows.append({RowType::Widget, QRectF(16, y, width() - 32, rowHeight), i});
        y += rowHeight + 16;
    }
    m_contentHeight = qRound(y);
    m_scroll = qBound(0, m_scroll, qMax(0, m_contentHeight - qFloor(contentRect().bottom())));
}

void NotificationPanel::updateHitsAndGlass() {
    const QString focused = m_keyboard >= 0 && m_keyboard < m_hits.size()
        ? m_hits[m_keyboard].id : QString{};
    m_hits.clear();
    if (!m_notices.isEmpty())
        addHit(clearButton(), "clearNotifications", QStringLiteral("清除所有通知"),
               [this] { m_store->clearAll(); });

    const QRectF viewport = contentRect();
    setGlassClipRect(viewport);
    int shapeCount = 0;
    const auto shape = [&](const QRectF &r, float radius = 24.f, bool continuous = false) {
        if (!r.intersects(viewport))
            return;
        if (shapeCount == m_shapes.size())
            m_shapes.append(addGlassObject(r.topLeft(), r.size()));
        const int index = m_shapes[shapeCount++];
        setGlassObjectGeometry(index, r.topLeft(), r.size());
        setGlassObjectCornerRadius(index, radius);
        setGlassObjectContinuousCorners(index, continuous);
        setGlassObjectVisible(index, true);
    };

    for (const auto &row : std::as_const(m_rows)) {
        const QRectF r = row.rect.translated(0, -m_scroll);
        const QRectF hit = r.intersected(viewport);
        if (hit.isEmpty())
            continue;
        switch (row.type) {
        case RowType::GroupHeader: {
            const auto appId = m_groupKeys[row.index];
            addHit(collapseButton(r).intersected(viewport), "collapse:" + appId,
                   QStringLiteral("收起通知组"), [this, appId] {
                       setGroupExpanded(appId, false);
                   });
            break;
        }
        case RowType::Notice: {
            // 26B131 NotificationBackgroundModifier uses a 20-point continuous rectangle.
            shape(r, 20.f, true);
            const auto &notice = m_notices[row.index];
            if (!row.interactive)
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
                addHit(hit, "notice:" + notice.id, notice.app, {});
                addHit(dismiss, "dismiss:" + notice.id, QStringLiteral("清除此通知"),
                       [this, id = notice.id] { m_store->clear(id); });
            }
            break;
        }
        case RowType::Connection:
            shape(r);
            addHit(hit, "connectNotifications", QStringLiteral("连接系统通知"),
                   [this] { m_store->connectSystem(); });
            break;
        case RowType::Widget: {
            shape(r, 26);
            const auto &card = m_cards[row.index];
            addHit(hit, "widget:" + card.id, card.name, [source = card.source] {
                if (source) {
                    source->show();
                    source->raise();
                }
            });
            break;
        }
        case RowType::Empty:
            shape(r);
            break;
        case RowType::Status:
            break;
        }
    }
    for (int i = shapeCount; i < m_shapes.size(); ++i)
        setGlassObjectVisible(m_shapes[i], false);
    addHit(editButton(), "editSidebar", QStringLiteral("添加或编辑小组件"),
           [this] { m_action("library"); });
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
}

QRectF NotificationPanel::clearButton() const {
    const qreal size = 22;
    return QRectF(width() - 16 - size, (contentRect().top() - size) / 2, size, size);
}

void NotificationPanel::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    label(p, QRectF(16, 9, width() - 36, 34), QStringLiteral("通知中心"), 18, true);
    if (!m_notices.isEmpty()) {
        const QRectF clear = clearButton();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(127, 127, 127, 75));
        p.drawEllipse(clear);
        glyph(p, clear.adjusted(4, 4, -4, -4), "close");
    }
    const QRectF viewport = contentRect();
    p.save();
    p.setClipRect(viewport);
    for (const auto &row : std::as_const(m_rows)) {
        const QRectF r = row.rect.translated(0, -m_scroll);
        if (!r.intersects(viewport))
            continue;
        p.save();
        p.setOpacity(row.contentOpacity);
        switch (row.type) {
        case RowType::Empty:
            label(p, r, QStringLiteral("没有最近的通知"), 17, false, mutedInk(), Qt::AlignCenter);
            break;
        case RowType::GroupHeader:
            label(p, r, m_notices[row.index].app, 16, true);
            button(p, collapseButton(r), QStringLiteral("更少内容"));
            break;
        case RowType::Notice: {
            const auto &notice = m_notices[row.index];
            p.drawImage(QRectF(r.x() + 13, r.center().y() - 16, 32, 32), notice.icon);
            const QDate date = notice.time.toLocalTime().date();
            const QDate today = QDate::currentDate();
            const auto localTime = notice.time.toLocalTime();
            const QString time = date == today ? localTime.toString("H:mm")
                : date == today.addDays(-1) ? QStringLiteral("昨天 ") + localTime.toString("H:mm")
                : localTime.toString(QStringLiteral("M月d日 H:mm"));
            QFont timeFont = font();
            timeFont.setPixelSize(11);
            timeFont.setWeight(QFont::Normal);
            const qreal right = r.right() - 16;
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
            if (row.interactive) {
                const auto &groupKey = m_groupKeys[row.index];
                const bool collapsedGroup = row.groupFront && !m_expanded.contains(groupKey);
                const QString noticeHit = "notice:" + notice.id;
                const QString dismissHit = collapsedGroup ? "dismissGroup:" + groupKey
                                                          : "dismiss:" + notice.id;
                const auto isOnNotice = [&](int index) {
                    return index >= 0 && index < m_hits.size()
                        && (m_hits[index].id == noticeHit || m_hits[index].id == dismissHit);
                };
                if (isOnNotice(m_hover) || isOnNotice(m_keyboard)) {
                    const auto dismiss = dismissButton(r);
                    p.setPen(Qt::NoPen);
                    p.setBrush(darkModeEnabled() ? QColor(65, 65, 67) : QColor(232, 232, 235));
                    p.drawEllipse(dismiss);
                    glyph(p, dismiss.adjusted(4, 4, -4, -4), "close");
                }
            }
            break;
        }
        case RowType::Connection:
            label(p, r.adjusted(14, 6, -14, -32),
                  QStringLiteral("连接系统通知…"), 13, true);
            label(p, r.adjusted(14, 33, -14, -5),
                  QStringLiteral("点击连接 · 右键打开系统通知中心"), 11, false, mutedInk());
            break;
        case RowType::Status:
            label(p, r, m_status, 11, false, mutedInk(), Qt::TextWordWrap);
            break;
        case RowType::Widget:
            p.drawImage(r, m_cards[row.index].image);
            break;
        }
        p.restore();
    }
    p.restore();
    button(p, editButton(), QStringLiteral("编辑小组件"));
}

void NotificationPanel::wheelEvent(QWheelEvent *e) {
    m_scroll = qBound(0, m_scroll - e->angleDelta().y() / 2,
                      qMax(0, m_contentHeight - qFloor(contentRect().bottom())));
    updateHitsAndGlass();
    update();
    e->accept();
}
void NotificationPanel::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    rebuild();
}
void NotificationPanel::showEvent(QShowEvent *e) {
    refreshCards();
    ShellSurface::showEvent(e);
}
void NotificationPanel::hideEvent(QHideEvent *e) {
    m_refresh.stop();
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
        for (int direction : {-1, 1})
            add(direction < 0 ? QStringLiteral("上移") : QStringLiteral("下移"),
                [this, id, direction] {
                    QStringList order;
                    for (const auto &card : m_cards)
                        order.append(card.id);
                    const int index = order.indexOf(id), next = index + direction;
                    if (index >= 0 && next >= 0 && next < order.size()) {
                        order.swapItemsAt(index, next);
                        auto *prefs = ShellPreferences::instance();
                        prefs->setValue("shell/sidebar/customized", true);
                        prefs->setValue("shell/sidebar/widgets", order);
                        refreshCards();
                    }
                });
        add(QStringLiteral("从侧栏移除"), [this, id] {
            QStringList order;
            for (const auto &card : m_cards)
                if (card.id != id)
                    order.append(card.id);
            auto *prefs = ShellPreferences::instance();
            prefs->setValue("shell/sidebar/customized", true);
            prefs->setValue("shell/sidebar/widgets", order);
            refreshCards();
        });
    }
    add(QStringLiteral("显示全部桌面小组件"), [this] {
        ShellPreferences::instance()->setValue("shell/sidebar/customized", false);
        refreshCards();
    });
    add(QStringLiteral("Windows 通知中心"), [] { SystemControls::openNotificationCenter(); });
    add(QStringLiteral("通知设置…"), [this] { m_action("settings:Notifications"); });
    menu->popup(e->globalPos());
}
