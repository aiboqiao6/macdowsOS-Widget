#include "desktopitems.h"
#include "app/appsettings.h"
#include "rendering/liquidglasswidget.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellmotion.h"
#include "ui/dialogs/windowtransitions.h"
#include "ui/menus/liquidglassmenu.h"
#include <QApplication>
#include <QInputDialog>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <array>
#include <limits>
#include <utility>

namespace {
constexpr int groupPadding = 8;
constexpr int groupTitleHeight = 24;
constexpr int groupRadius = 18;
constexpr int legacyHorizontalPadding = 18;
constexpr int legacyVerticalPadding = 51;
constexpr std::array titlePixels{11, 13, 15};
constexpr std::array titleAlignments{Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};
const auto groupSetting = QStringLiteral("shell/desktop/iconGroups");

QRect titleBand(const QRect& bounds, bool below) {
    if (bounds.isEmpty())
        return {};
    const int top = below ? bounds.bottom() - groupTitleHeight - 2 : bounds.top() + 3;
    constexpr int titleInset = 11;
    return QRect(bounds.left() + titleInset, top, bounds.width() - 2 * titleInset, groupTitleHeight);
}

QRect groupContent(const QRect& bounds, bool below) {
    QRect content = bounds.adjusted(groupPadding, groupPadding, -groupPadding, -groupPadding);
    const QRect band = titleBand(bounds, below);
    if (below)
        content.setBottom(band.top() - 2);
    else
        content.setTop(band.bottom() + 2);
    return content;
}

QRect interpolateRect(const QRect& from, const QRect& to, qreal progress) {
    return QRect((QPointF(from.topLeft()) + QPointF(to.topLeft() - from.topLeft()) * progress).toPoint(),
                 (QSizeF(from.size()) + QSizeF(to.size() - from.size()) * progress).toSize());
}
}

QString DesktopItems::IconGroup::displayTitle() const {
    return title.isEmpty() ? QStringLiteral("图标分组") : title;
}

void DesktopItems::loadIconGroups() {
    QSet<QString> assigned;
    const auto stored = AppSettings().value(groupSetting).toList();
    for (const auto& entry : stored) {
        const auto record = entry.toMap();
        const auto bounds = record.value("bounds").toList();
        if (bounds.size() != 4)
            continue;
        IconGroup group;
        group.bounds = QRect(bounds.at(0).toInt(), bounds.at(1).toInt(),
                             bounds.at(2).toInt(), bounds.at(3).toInt());
        if (!group.bounds.isValid())
            continue;
        const auto cells = record.value("cells").toList();
        if (cells.size() == 2)
            group.cells = QSize(cells.at(0).toInt(), cells.at(1).toInt());
        group.title = record.value("title").toString();
        group.alignment = IconGroup::Alignment(qBound(0, record.value("alignment").toInt(), 2));
        group.titleSize = IconGroup::TitleSize(qBound(0, record.value("titleSize", IconGroup::Medium).toInt(), 2));
        group.titleBelow = record.value("titleBelow").toBool();
        const auto members = record.value("members").toStringList();
        for (const auto& target : members) {
            if (!target.isEmpty() && !assigned.contains(target)) {
                assigned.insert(target);
                group.members.append(target);
            }
        }
        if (!group.members.isEmpty())
            m_groups.append(std::move(group));
    }
}

void DesktopItems::saveIconGroups() {
    QVariantList records;
    for (const auto& group : std::as_const(m_groups)) {
        const QRect bounds = group.bounds;
        const QVariantList geometry{bounds.x(), bounds.y(), bounds.width(), bounds.height()};
        records.append(QVariantMap{{"bounds", geometry}, {"members", group.members},
            {"cells", QVariantList{group.cells.width(), group.cells.height()}},
            {"title", group.title}, {"alignment", int(group.alignment)},
            {"titleSize", int(group.titleSize)}, {"titleBelow", group.titleBelow}});
    }
    AppSettings().setValue(groupSetting, records);
}

int DesktopItems::groupOf(const QString& target) const {
    for (int index = 0; index < m_groups.size(); ++index)
        if (m_groups.at(index).members.contains(target))
            return index;
    return -1;
}

int DesktopItems::groupAt(QPoint point, bool settled) const {
    for (int index = int(m_groupRects.size()) - 1; index >= 0; --index)
        if ((settled ? m_groupRects.at(index) : displayedGroupBounds(index)).contains(point))
            return index;
    return -1;
}

QList<int> DesktopItems::visibleItems(bool includeFadingMembers) const {
    QList<int> result;
    if (!m_showItems)
        return result;
    const int first = m_page * pageCapacity();
    const int last = qMin(looseItemCount(), first + pageCapacity());
    for (int index = first; index < last; ++index)
        result.append(index);
    for (int index = looseItemCount(); index < m_items.size(); ++index)
        if (m_groupItemRects.contains(m_items.at(index).target) ||
            (includeFadingMembers && m_groupResize.members.value(m_items.at(index).target).opacity > 0.))
            result.append(index);
    return result;
}

QRect DesktopItems::fitGroup(QPoint origin, QSize cells) const {
    if (m_spacing.isEmpty() || m_layoutArea.width() < m_spacing.width() ||
        m_layoutArea.height() < m_spacing.height())
        return {};
    const int columns = qBound(1, cells.width(), m_layoutArea.width() / m_spacing.width());
    const int rows = qBound(1, cells.height(), m_layoutArea.height() / m_spacing.height());
    const QSize size(columns * m_spacing.width(), rows * m_spacing.height());
    const QPoint topLeft(qBound(m_layoutArea.left(), origin.x(), m_layoutArea.right() + 1 - size.width()),
                         qBound(m_layoutArea.top(), origin.y(), m_layoutArea.bottom() + 1 - size.height()));
    return QRect(topLeft, size);
}

bool DesktopItems::groupFits(int index, const QRect& bounds) const {
    if (bounds.isEmpty() || m_widgetFootprints.intersects(bounds))
        return false;
    for (int other = 0; other < m_groupRects.size(); ++other) {
        if (other != index && bounds.intersects(m_groupRects.at(other)))
            return false;
    }
    return true;
}

bool DesktopItems::adjustGroup(int index, QPoint origin, QSize cells) {
    const QRect bounds = fitGroup(origin, cells);
    if (bounds == m_groupRects.value(index) || !groupFits(index, bounds))
        return false;
    const QRect current = m_groupRects.at(index);
    const int duration = ShellMotion::duration("motion.desktopAvoidanceMs", .8);
    if (duration > 0 && current.size() != bounds.size()) {
        GroupResize resize{index, displayedGroupBounds(index), groupCompactMix(index), {}};
        for (const int member : m_groupMembers.at(index))
            resize.members.insert(m_items.at(member).target, groupMemberVisual(member));
        m_groupResize = std::move(resize);
        WindowTransitions::startOpacity(m_groupResizeAnimation, 0., 1., duration, ShellMotion::curve("out"));
    } else if (current.size() != bounds.size()) {
        resetGroupResize();
    } else if (m_groupResize.index == index) {
        const auto delta = bounds.topLeft() - current.topLeft();
        m_groupResize.bounds.translate(delta);
        for (auto& member : m_groupResize.members)
            if (!member.bounds.isEmpty())
                member.bounds.translate(delta);
    }
    auto& group = m_groups[index];
    group.bounds = bounds;
    if (cells != group.cells)
        group.cells = QSize(bounds.width() / m_spacing.width(), bounds.height() / m_spacing.height());
    refreshLayout();
    update();
    return true;
}

QRect DesktopItems::groupHandle(const QRect& bounds) const {
    return QRect(bounds.right() - 18, bounds.bottom() - 18, 19, 19);
}

void DesktopItems::resetGroupResize() {
    m_groupResizeAnimation.stop();
    m_groupResize = {};
}

QRect DesktopItems::displayedGroupBounds(int index) const {
    const QRect target = m_groupRects.value(index);
    if (index < 0 || m_groupResize.index != index || target.isEmpty())
        return target;
    return interpolateRect(m_groupResize.bounds, target, m_groupResizeAnimation.currentValue().toReal());
}

DesktopItems::GroupMemberVisual DesktopItems::groupMemberVisual(int index) const {
    const auto& target = m_items.at(index).target;
    const QRect bounds = m_groupItemRects.value(target);
    const qreal opacity = bounds.isEmpty() ? 0. : 1.;
    const auto from = m_groupResize.members.constFind(target);
    if (from == m_groupResize.members.cend())
        return {bounds, opacity};

    const qreal progress = m_groupResizeAnimation.currentValue().toReal();
    const QRect shown = from->bounds.isEmpty() ? bounds : bounds.isEmpty() ? from->bounds :
        interpolateRect(from->bounds, bounds, progress);
    return {shown, from->opacity + (opacity - from->opacity) * progress};
}

qreal DesktopItems::groupCompactMix(int index) const {
    const qreal target = m_groupRects.value(index).size() == m_spacing ? 1. : 0.;
    if (index < 0 || m_groupResize.index != index)
        return target;
    const qreal progress = m_groupResizeAnimation.currentValue().toReal();
    return m_groupResize.compactMix + (target - m_groupResize.compactMix) * progress;
}

QRect DesktopItems::groupTitleBand(int index) const {
    const QRect bounds = displayedGroupBounds(index);
    return bounds.isEmpty() ? QRect{} : titleBand(bounds, m_groups.at(index).titleBelow);
}

QRect DesktopItems::groupPreviewBounds(int index, const QRect& bounds, bool compact) const {
    if (bounds.isEmpty())
        return {};
    const bool below = m_groups.at(index).titleBelow;
    const QRect band = titleBand(bounds, below);
    if (compact)
        return groupContent(bounds, below);

    const QSize size = m_groupRects.at(index).size();
    const int capacity = (size.width() / m_spacing.width()) * (size.height() / m_spacing.height());
    const int count = int(m_groupMembers.at(index).size());
    if (band.width() < 57 && count <= capacity)
        return {};
    const int width = qMin(20 + 6 * int(QString::number(count).size()), band.width() / 2);
    const int right = band.right() - (below ? 4 : 0);
    return QRect(right - width + 1, band.center().y() - 7, width, 16);
}

QRect DesktopItems::groupPreviewHit(int index) const {
    return groupPreviewBounds(index, displayedGroupBounds(index), groupCompactMix(index) >= .5);
}

void DesktopItems::syncGroupGlass(int index) {
    if (index < 0 || index >= m_groupShapes.size())
        return;
    const int shape = m_groupShapes.at(index);
    const QRect card = displayedGroupBounds(index).adjusted(2, 2, -2, -2);
    setGlassObjectGeometry(shape, card.topLeft(), card.isEmpty() ? QSize() : card.size());
    setGlassObjectVisible(shape, !card.isEmpty());
}

QRegion DesktopItems::layoutGroups() {
    QRegion footprint;
    m_groupRects.clear();
    m_groupMembers.clear();
    m_groupItemRects.clear();
    QHash<QString, int> present;
    for (int index = looseItemCount(); index < m_items.size(); ++index)
        present.insert(m_items.at(index).target, index);
    for (auto& group : m_groups) {
        if (group.cells.isEmpty() && !m_spacing.isEmpty()) {
            group.cells = QSize(qMax(1, (group.bounds.width() - legacyHorizontalPadding) / m_spacing.width()),
                                qMax(1, (group.bounds.height() - legacyVerticalPadding) / m_spacing.height()));
        }
        QList<int> members;
        for (const auto& target : group.members) {
            if (const auto it = present.constFind(target); it != present.cend())
                members.append(it.value());
        }
        const QRect bounds = m_showItems && !members.isEmpty()
            ? fitGroup(group.bounds.topLeft(), group.cells) : QRect{};
        const int index = int(m_groupRects.size());
        m_groupRects.append(bounds);
        m_groupMembers.append(members);
        if (bounds.isEmpty())
            continue;
        footprint += bounds;
        if (bounds.size() == m_spacing)
            continue;

        const int columns = bounds.width() / m_spacing.width();
        const int rows = bounds.height() / m_spacing.height();
        const QRect content = groupContent(bounds, group.titleBelow);
        const int count = qMin(int(members.size()), columns * rows);
        const int usedRows = (count + columns - 1) / columns;
        const int contentY = content.y() + (rows - usedRows) * content.height() / (2 * rows);
        for (int slot = 0; slot < count; ++slot) {
            const int col = slot % columns;
            const int row = slot / columns;
            const int rowCount = qMin(columns, count - row * columns);
            const int contentX = content.x() + (columns - rowCount) * content.width() / (2 * columns);
            const int x = contentX + col * content.width() / columns;
            const int y = contentY + row * content.height() / rows;
            const int nextX = contentX + (col + 1) * content.width() / columns;
            const int nextY = contentY + (row + 1) * content.height() / rows;
            m_groupItemRects.insert(m_items.at(members.at(slot)).target,
                                    QRect(x, y, nextX - x, nextY - y));
        }
    }

    for (int index = 0; index < m_groupRects.size(); ++index) {
        if (index >= m_groupShapes.size()) {
            const int shape = addGlassObject({}, {});
            setGlassObjectCornerRadius(shape, groupRadius);
            m_groupShapes.append(shape);
        }
        syncGroupGlass(index);
    }
    for (int index = int(m_groupRects.size()); index < m_groupShapes.size(); ++index)
        setGlassObjectVisible(m_groupShapes.at(index), false);
    if (!footprint.isEmpty() && !m_groupBackdropTimer.isActive()) {
        m_groupBackdropTimer.start();
        QTimer::singleShot(0, this, &DesktopItems::refreshGroupBackdrop);
    } else if (footprint.isEmpty()) {
        m_groupBackdropTimer.stop();
    }
    return footprint;
}

void DesktopItems::refreshGroupBackdrop() {
    if (!isVisible() || m_groupBackdropPending || m_groupRects.isEmpty())
        return;
    QRect bounds;
    for (int i = 0; i < m_groupRects.size(); ++i)
        bounds |= displayedGroupBounds(i).united(m_groupRects.at(i));
    const int margin = backdropSamplingMargin();
    bounds = bounds.adjusted(-margin, -margin, margin, margin).intersected(rect());
    const QRect area = bounds.translated(mapToGlobal(QPoint()));
    if (area.isEmpty())
        return;
    const bool realtime = ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
    m_groupBackdropPending = true;
    DesktopCapture::request(area, devicePixelRatioF() * requiredBackdropScale(), winId(), this,
        [this, area, bounds, realtime](DesktopCapture::Frame frame) {
            m_groupBackdropPending = false;
            if (!isVisible() || area.topLeft() != mapToGlobal(bounds.topLeft()))
                return;
            QImage image = DesktopCapture::freshImage(std::move(frame));
            if (realtime || bounds != m_groupBackdropRect || image != m_groupBackdrop) {
                m_groupBackdrop = image;
                m_groupBackdropRect = bounds;
                setBackgroundImage(image, bounds);
            }
        }, 0, true, false, realtime);
}

bool DesktopItems::groupUsesLightInk() const {
    return darkModeEnabled() || materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
}

void DesktopItems::paintGroups(QPainter& painter) {
    if (m_groupRects.isEmpty())
        return;
    painter.save();
    const bool lightInk = groupUsesLightInk();
    const QFont baseFont = painter.font();
    const qreal stroke = 1. / devicePixelRatioF();
    const QColor titleInk = lightInk ? QColor(246, 249, 255) : QColor(29, 43, 64);
    const QColor secondaryInk = lightInk ? QColor(206, 220, 239) : QColor(56, 77, 105);
    const QColor chipFill = lightInk ? QColor(255, 255, 255, 26) : QColor(0, 0, 0, 14);
    const QColor chipEdge = lightInk ? QColor(255, 255, 255, 35) : QColor(0, 0, 0, 31);
    const auto paintChip = [&](const QRectF& bounds, qreal radius) {
        painter.setBrush(chipFill);
        painter.setPen(QPen(chipEdge, stroke));
        painter.drawRoundedRect(bounds.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2), radius, radius);
    };

    for (int index = 0; index < m_groupRects.size(); ++index) {
        const QRect bounds = displayedGroupBounds(index);
        if (bounds.isEmpty())
            continue;
        const auto& group = m_groups.at(index);
        const auto& members = m_groupMembers.at(index);
        const QRect band = titleBand(bounds, group.titleBelow);
        const QRect content = groupContent(bounds, group.titleBelow);
        const QRect badge = groupPreviewBounds(index, bounds, false);
        const qreal compactMix = groupCompactMix(index);

        QRect titleRect = band.adjusted(1, 0, -1, 0);
        if (group.titleBelow)
            titleRect.adjust(0, 0, -5, 0);
        if (!badge.isEmpty()) {
            const int expandedRight = badge.left() - 6;
            const int reserved = qMax(0, qRound((titleRect.right() - expandedRight) * (1. - compactMix)));
            titleRect.adjust(0, 0, -reserved, 0);
            if (group.alignment == IconGroup::Center)
                titleRect.adjust(qBound(0, titleRect.width() - 40, reserved), 0, 0, 0);
        }
        QFont titleFont = baseFont;
        titleFont.setPixelSize(titlePixels.at(group.titleSize));
        titleFont.setWeight(QFont::DemiBold);
        painter.setFont(titleFont);
        const QString title = painter.fontMetrics().elidedText(group.displayTitle(), Qt::ElideRight, titleRect.width());
        const int flags = titleAlignments.at(group.alignment) | Qt::AlignVCenter | Qt::TextSingleLine;
        painter.setPen(titleInk);
        painter.drawText(titleRect, flags, title);

        titleFont.setPixelSize(10);
        painter.setFont(titleFont);
        if (compactMix < 1. && !badge.isEmpty()) {
            painter.setOpacity(1. - compactMix);
            paintChip(badge, 8.);
            const QRect countRect = badge.adjusted(3, 0, -9, 0);
            const QString count = painter.fontMetrics().elidedText(QString::number(members.size()),
                Qt::ElideRight, countRect.width());
            painter.setPen(secondaryInk);
            painter.drawText(countRect, Qt::AlignCenter, count);
            const QPointF tip(badge.right() - 4.5, badge.center().y() + .5);
            QPainterPath chevron;
            chevron.moveTo(tip - QPointF(2.5, 2.5));
            chevron.lineTo(tip);
            chevron.lineTo(tip - QPointF(2.5, -2.5));
            painter.setPen(QPen(secondaryInk, 1., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPath(chevron);
        }

        if (compactMix > 0.) {
            painter.setOpacity(compactMix);
            const QRect compactContent = groupContent(QRect(bounds.topLeft(), m_spacing), group.titleBelow);
            const int count = qMin(4, int(members.size()));
            const int availableWidth = qMin(content.width(), compactContent.width());
            const int availableHeight = qMin(content.height(), compactContent.height());
            const int padSize = count == 1 ? qMin(availableWidth - 8, availableHeight - 6) :
                qMin((availableWidth - 12) / 2, qMin(26, count == 2 ? availableHeight - 12 : (availableHeight - 10) / 2));
            constexpr int gap = 4;
            const int rows = count > 2 ? 2 : 1;
            const int height = rows * padSize + (rows - 1) * gap;
            if (padSize > 6 && count > 0) {
                const int top = content.center().y() - height / 2;
                for (int slot = 0; slot < count; ++slot) {
                    const int row = slot / 2;
                    const int columnsInRow = qMin(2, count - row * 2);
                    const int rowWidth = columnsInRow * padSize + (columnsInRow - 1) * gap;
                    const QRect tile(content.center().x() - rowWidth / 2 + (slot % 2) * (padSize + gap),
                                     top + row * (padSize + gap), padSize, padSize);
                    paintChip(tile, count == 1 ? 8. : 5.);
                    if (slot == 3 && members.size() > 4) {
                        painter.setPen(secondaryInk);
                        const auto more = QStringLiteral("+%1").arg(members.size() - 3);
                        painter.drawText(tile, Qt::AlignCenter,
                            painter.fontMetrics().elidedText(more, Qt::ElideRight, tile.width() - 2));
                    } else {
                        const int inset = count == 1 ? 5 : 2;
                        paintItemImage(painter, tile.adjusted(inset, inset, -inset, -inset), m_items.at(members.at(slot)));
                    }
                }
            }
        }

        painter.setOpacity(1.);
        const auto corner = QPointF(bounds.bottomRight()) - QPointF(8., 8.);
        QPainterPath grip;
        grip.moveTo(corner - QPointF(5., 0.));
        grip.quadTo(corner, corner - QPointF(0., 5.));
        painter.setBrush(Qt::NoBrush);
        QColor gripInk = secondaryInk;
        gripInk.setAlpha(139);
        painter.setPen(QPen(gripInk, 1.3, Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(grip);
    }
    painter.restore();
}

void DesktopItems::resizeGroupFromPointer(QPoint point) {
    if (m_editingGroup < 0 || m_editingGroup >= m_groups.size())
        return;
    const QPoint delta = point - m_press;
    const QPoint origin = m_groupPressBounds.topLeft();
    if (m_resizingGroup) {
        const QSize size = m_groupPressBounds.size() + QSize(delta.x(), delta.y());
        const QSize steps(qMax(1, qRound(qreal(size.width()) / m_spacing.width())),
                          qMax(1, qRound(qreal(size.height()) / m_spacing.height())));
        adjustGroup(m_editingGroup, origin, steps);
    } else if (delta.manhattanLength() >= QApplication::startDragDistance() ||
               m_groupRects.value(m_editingGroup) != m_groupPressBounds) {
        adjustGroup(m_editingGroup, origin + delta, m_groups.at(m_editingGroup).cells);
    }
}

void DesktopItems::openGroupPreview(int index) {
    const QRect bounds = displayedGroupBounds(index);
    if (bounds.isEmpty() || (m_contextMenu && m_contextMenu->isVisible()))
        return;
    auto* menu = prepareDesktopMenu();
    const auto& group = m_groups.at(index);
    menu->addSection(group.displayTitle());
    for (int member : m_groupMembers.at(index)) {
        const auto item = m_items.at(member);
        const auto label = menu->fontMetrics().elidedText(item.name, Qt::ElideMiddle, 260);
        auto* action = menu->addAction(QIcon(QPixmap::fromImage(itemImage(item))),
                                      QString(label).replace(u'&', QStringLiteral("&&")));
        action->setToolTip(item.name);
        connect(action, &QAction::triggered, this, [this, item] { openItem(item); });
    }
    const QRect anchor = bounds.translated(mapToGlobal(QPoint()));
    menu->popupAdjacent(anchor, Qt::RightEdge, 5, LiquidGlassMenu::AnchorAlignment::Leading, anchor);
}

void DesktopItems::addGroupMenu(LiquidGlassMenu* menu, int index) {
    const auto& group = m_groups.at(index);
    const auto findGroup = [this, target = group.members.first()] { return groupOf(target); };
    const auto changeTitle = [this, findGroup](auto edit) {
        if (const int current = findGroup(); current >= 0) {
            edit(m_groups[current]);
            refreshLayout();
            saveIconGroups();
            update();
        }
    };

    connect(menu->addAction(QStringLiteral("查看分组内容")), &QAction::triggered, this, [this, findGroup] {
        QTimer::singleShot(0, this, [this, findGroup] { openGroupPreview(findGroup()); });
    });
    connect(menu->addAction(QStringLiteral("重命名分组…")), &QAction::triggered, this,
            [this, findGroup, changeTitle] {
        QTimer::singleShot(0, this, [this, findGroup, changeTitle] {
            const int current = findGroup();
            if (current < 0)
                return;
            bool accepted = false;
            const QString title = QInputDialog::getText(this, QStringLiteral("重命名分组"),
                QStringLiteral("标题"), QLineEdit::Normal, m_groups.at(current).displayTitle(), &accepted).trimmed();
            if (accepted)
                changeTitle([&title](IconGroup& entry) { entry.title = title; });
        });
    });

    const auto submenu = [menu](const QString& role, const QString& title) {
        auto* sub = LiquidGlassMenu::reusable(menu, role);
        if (sub) {
            sub->setTitle(title);
            menu->addMenu(sub);
        }
        return sub;
    };
    const auto addChoices = [this](LiquidGlassMenu* sub, const QStringList& labels, int selected, auto apply) {
        if (!sub)
            return;
        for (int i = 0; i < labels.size(); ++i) {
            auto* action = sub->addAction(labels.at(i));
            action->setCheckable(true);
            action->setChecked(i == selected);
            connect(action, &QAction::triggered, this, [apply, i] { apply(i); });
        }
    };

    addChoices(submenu("desktop-group-title-position", QStringLiteral("标题位置")),
        {QStringLiteral("顶部靠左"), QStringLiteral("顶部居中"), QStringLiteral("顶部靠右"),
         QStringLiteral("底部靠左"), QStringLiteral("底部居中"), QStringLiteral("底部靠右")},
        int(group.alignment) + (group.titleBelow ? 3 : 0), [changeTitle](int position) {
            changeTitle([position](IconGroup& entry) {
                entry.titleBelow = position >= 3;
                entry.alignment = IconGroup::Alignment(position % 3);
            });
        });
    addChoices(submenu("desktop-group-title-size", QStringLiteral("标题大小")),
        {QStringLiteral("小"), QStringLiteral("标准"), QStringLiteral("大")}, group.titleSize,
        [changeTitle](int size) {
            changeTitle([size](IconGroup& entry) { entry.titleSize = IconGroup::TitleSize(size); });
        });

    if (auto* sizes = submenu("desktop-group-grid-size", QStringLiteral("分组尺寸"))) {
        for (const QSize cells : {QSize(1, 1), QSize(2, 1), QSize(1, 2), QSize(2, 2),
                                  QSize(3, 2), QSize(3, 3), QSize(4, 3)}) {
            const QString label = QStringLiteral("%1 × %2").arg(cells.width()).arg(cells.height());
            auto* action = sizes->addAction(cells == QSize(1, 1) ? label + QStringLiteral("  图标预览") : label);
            const QRect bounds = fitGroup(m_groupRects.at(index).topLeft(), cells);
            const bool fullSize = bounds.size() ==
                QSize(cells.width() * m_spacing.width(), cells.height() * m_spacing.height());
            action->setCheckable(true);
            action->setChecked(fullSize && bounds == m_groupRects.at(index));
            action->setEnabled(fullSize && groupFits(index, bounds));
            connect(action, &QAction::triggered, this, [this, findGroup, cells] {
                if (const int current = findGroup(); current >= 0 &&
                    adjustGroup(current, m_groupRects.at(current).topLeft(), cells))
                    saveIconGroups();
            });
        }
    }
    if (auto* members = submenu("desktop-group-remove-member", QStringLiteral("移出成员"))) {
        for (const int member : m_groupMembers.at(index)) {
            const auto& item = m_items.at(member);
            const auto label = members->fontMetrics().elidedText(item.name, Qt::ElideMiddle, 260);
            auto* action = members->addAction(QIcon(QPixmap::fromImage(itemImage(item))),
                                             QString(label).replace(u'&', QStringLiteral("&&")));
            action->setToolTip(item.name);
            connect(action, &QAction::triggered, this, [this, target = item.target] {
                removeFromGroups({target});
            });
        }
        members->menuAction()->setEnabled(!members->actions().isEmpty());
    }
    menu->addSeparator();
    connect(menu->addAction(QStringLiteral("解散图标分组")), &QAction::triggered, this, [this, findGroup] {
        if (const int current = findGroup(); current >= 0) {
            const auto members = m_groups.at(current).members;
            removeFromGroups(members);
        }
    });
}

QRect DesktopItems::groupDrop(QPoint point, bool explicitGroup, bool commit) {
    const int dragged = draggedItem();
    if (dragged < 0 || !m_layoutArea.contains(point))
        return {};
    const int hit = itemAt(point, true);
    const int destination = groupAt(point, true);
    if (hit >= 0 && hit != dragged && m_items.at(hit).folder && !explicitGroup)
        return {};

    QStringList moving;
    for (int index : visibleItems()) {
        const auto& item = m_items.at(index);
        if (!item.stackSize && (index == dragged || m_selection.contains(item.target)))
            moving.append(item.target);
    }
    if (moving.isEmpty())
        return {};

    const QString hitTarget = hit >= 0 && !m_items.at(hit).stackSize ? m_items.at(hit).target : QString{};
    const bool create = destination < 0 && !hitTarget.isEmpty() && !moving.contains(hitTarget);
    const bool ungroup = destination < 0 && !create && hit < 0 &&
        std::any_of(moving.cbegin(), moving.cend(), [this](const QString& target) { return groupOf(target) >= 0; });
    if (destination < 0 && !create && !ungroup)
        return {};

    auto proposed = m_groups;
    for (auto& group : proposed)
        for (const auto& target : std::as_const(moving))
            group.members.removeAll(target);

    QRect preview;
    if (ungroup) {
        preview = QRect(point - m_dragOffset, m_spacing).intersected(m_layoutArea);
    } else {
        const int index = create ? int(proposed.size()) : destination;
        if (create) {
            IconGroup group;
            group.bounds = itemRect(hit, true);
            group.cells = QSize(2, (int(moving.size()) + 2) / 2);
            group.members = {hitTarget};
            proposed.append(std::move(group));
        }
        auto& group = proposed[index];
        int insertAt = group.members.indexOf(hitTarget);
        if (insertAt < 0 || create)
            insertAt = int(group.members.size());
        for (const auto& target : std::as_const(moving))
            group.members.insert(insertAt++, target);

        const auto fits = [&](const QRect& bounds) {
            if (bounds.isEmpty() || m_widgetFootprints.intersects(bounds))
                return false;
            for (int other = 0; other < proposed.size(); ++other)
                if (index != other && !proposed.at(other).members.isEmpty() &&
                    bounds.intersects(m_groupRects.value(other)))
                    return false;
            return true;
        };
        preview = fitGroup(group.bounds.topLeft(), group.cells);
        if (create && !fits(preview)) {
            QPoint closest;
            int best = std::numeric_limits<int>::max();
            const QRect desired = preview;
            for (int slot = 0;; ++slot) {
                const QRect cellBounds = cell(m_layoutArea, m_spacing, slot);
                if (cellBounds.isEmpty())
                    break;
                const QRect candidate = fitGroup(cellBounds.topLeft(), group.cells);
                const int distance = (candidate.topLeft() - desired.topLeft()).manhattanLength();
                if (distance < best && fits(candidate)) {
                    best = distance;
                    closest = candidate.topLeft();
                }
            }
            if (best != std::numeric_limits<int>::max())
                preview.moveTopLeft(closest);
        }
        if (!fits(preview))
            return {};
        group.bounds = preview;
    }

    if (commit && !preview.isEmpty()) {
        proposed.removeIf([](const IconGroup& group) { return group.members.isEmpty(); });
        m_groups = std::move(proposed);
        if (ungroup && manualPlacement()) {
            for (int index = 0; index < moving.size(); ++index) {
                const QPoint position = preview.topLeft() + QPoint(index * m_spacing.width(), 0);
                m_positions.insert(moving.at(index), QVariantList{
                    m_layoutArea.right() + 1 - position.x() - m_spacing.width(),
                    position.y() - m_layoutArea.top()});
            }
            savePositions();
        }
        saveIconGroups();
        rebuildStacks(true);
    }
    return preview;
}

void DesktopItems::removeFromGroups(const QStringList& targets) {
    bool changed = false;
    for (auto& group : m_groups)
        for (const auto& target : targets)
            changed |= group.members.removeAll(target) != 0;
    if (!changed)
        return;
    m_groups.removeIf([](const IconGroup& group) { return group.members.isEmpty(); });
    saveIconGroups();
    rebuildStacks(true);
}
