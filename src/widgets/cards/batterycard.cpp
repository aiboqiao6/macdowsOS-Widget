#include "widgets/desktopwidget.h"
#include "widgets/cardink.h"
#include "widgets/cardmetrics.h"
#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QtMath>

using namespace CardMetrics;
using AppFonts::displayFont;

namespace {
const QColor kBatteryForeground(226, 229, 228, 203);
const QColor kBatteryProgress(226, 232, 234, 239);

// 内容坐标使用逻辑像素，避免磅字号额外放大文字。
QFont batteryFont(qreal pixels, QFont::Weight weight = QFont::Normal)
{
    QFont font = displayFont(1, weight);
    font.setPixelSize(qMax(1, qRound(pixels)));
    return font;
}

// Native AppKit/SF alpha templates are shared with Control Center.
void drawNativeBatteryGlyph(QPainter &painter, const QRectF &rect, const QString &name, const QColor &color)
{
    const QString key = QStringLiteral("battery-native-%1-%2").arg(name, color.name(QColor::HexArgb));
    QPixmap image;
    if (!QPixmapCache::find(key, &image)) {
        image.load(QStringLiteral(":/desktop/status/%1.png").arg(name));
        if (image.isNull()) return;
        QPainter tint(&image);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(image.rect(), color); tint.end();
        QPixmapCache::insert(key, image);
    }
    const QSizeF size = QSizeF(image.size()).scaled(rect.size(), Qt::KeepAspectRatio);
    painter.save(); painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(QRectF(rect.center() - QPointF(size.width(), size.height()) / 2, size), image, image.rect());
    painter.restore();
}
void drawDeviceIcon(QPainter &painter, const QPointF &center, qreal radius, int kind, bool connected)
{
    if (!connected && kind != 0) return;
    const QString icon = kind == 0 || kind == 5 ? QStringLiteral("device-computer")
        : kind == 1 ? QStringLiteral("mouse") : kind == 2 ? QStringLiteral("keyboard")
        : kind == 3 ? QStringLiteral("headphones") : QStringLiteral("bluetooth");
    const QColor color = connected ? CardInk::chrome(kBatteryForeground) : CardInk::chrome(QColor(226, 229, 228, 55));
    drawNativeBatteryGlyph(painter, QRectF(center.x() - radius * .52, center.y() - radius * .52, radius * 1.04, radius * 1.04), icon, color);
}
}

void DesktopWidget::drawBatteryIcon(QPainter& painter, const QRectF& rect, int level, bool charging)
{
    const int bucket = level < 0 ? 0 : qBound(0, (level + 12) / 25 * 25, 100);
    const QString icon = charging ? QStringLiteral("battery-charging") : QStringLiteral("battery-level-%1").arg(bucket);
    drawNativeBatteryGlyph(painter, rect, icon, CardInk::chrome(kBatteryForeground));
}

void DesktopWidget::drawDeviceRing(QPainter& painter, const QPointF& center, qreal radius,
                                   int level, int iconKind, bool connected,
                                   bool showCaption) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    const QRectF ring(center.x() - radius, center.y() - radius,
                      radius * 2.0, radius * 2.0);
    const ResponsiveLayout::Metrics metrics(ring);
    // 两种圆环卡片保持相同粗细，切换外观时不改变布局。
    const qreal stroke = metrics.stroke(painter, .102);

    const bool desktopGlass = !m_previewOnly && materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
    const int trackAlpha = desktopGlass ? (connected ? 24 : 23) : (connected ? 48 : 25);
    QPen track(CardInk::chrome(QColor(238, 240, 240, trackAlpha)), stroke,
               Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(track);
    painter.drawEllipse(ring);

    const int clamped = qBound(0, level, 100);
    if (connected && level >= 0 && clamped > 0) {
        const qreal span = -360.0 * clamped / 100.0;
        QColor progressInk = m_previewSurface == PreviewSurface::GalleryGlass
            ? QColor(50, 217, 87) : kBatteryProgress;
        if (desktopGlass && darkModeEnabled())
            progressInk.setAlpha(224);
        QPen progress(CardInk::chrome(progressInk), stroke,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(progress);
        constexpr qreal startAngle = 90.0;
        painter.drawArc(ring, qRound(startAngle * 16.0), qRound(span * 16.0));

    }

    drawDeviceIcon(painter, center, radius, iconKind, connected);

    // 空槽不显示说明，仅真实连接设备显示文字。
    if (showCaption && (connected || iconKind == 0)) {
        painter.setFont(batteryFont(radius * .60, desktopGlass ? QFont::Medium : QFont::Normal));
        painter.setPen(connected ? CardInk::chrome(kBatteryForeground) : CardInk::chrome(QColor(226, 229, 228, 66)));
        ResponsiveLayout::drawSingleLine(painter, QRectF(center.x() - radius * .72,
                                 center.y() + radius * 1.52,
                                 radius * 1.44, radius * .80),
                       Qt::AlignHCenter | Qt::AlignVCenter,
                       !connected ? QStringLiteral("—")
                                  : (level >= 0
                                         ? QString::number(clamped) + QChar('%')
                                         : QStringLiteral("已连接")));
    }
    painter.restore();
}

void DesktopWidget::paintBatteryCard(QPainter& painter, const QRectF& card) const
{
    painter.save();
    if (m_cardVariant == 0 || m_cardVariant == 1) {
        const bool compact = m_cardVariant == 0;
        const qreal ringRadius = qMin(card.width(), card.height()) * .178;
        // 本机与前三个真实外设依次占位；方形两行两列，横向一行四列。
        for (int slot = 0; slot < 4; ++slot) {
            const qreal xRatio = compact ? (slot % 2 == 0 ? .270 : .730)
                                        : .148 + .704 * slot / 3.0;
            const qreal yRatio = compact ? (slot < 2 ? .270 : .730) : .407;
            const QPointF center(card.left() + card.width() * xRatio,
                                 card.top() + card.height() * yRatio);
            if (slot == 0) {
                drawDeviceRing(painter, center, ringRadius,
                               m_hasBattery ? m_batteryLevel : -1, 0, m_hasBattery, !compact);
                continue;
            }
            const bool connected = slot - 1 < m_connectedDevices.size();
            const ConnectedDevice device = connected ? m_connectedDevices.at(slot - 1)
                                                      : ConnectedDevice{};
            drawDeviceRing(painter, center, ringRadius, device.level,
                           connected ? device.iconKind : -1, connected, !compact);
        }
        painter.restore();
        return;
    }

    if (m_cardVariant == 2) {
        // 六行铺满卡片，图标、设备名、电量和电池分别共用固定对齐列。
        const ResponsiveLayout::Metrics cardMetrics(card);
        const auto row = [&painter](const QRectF& area, const QString& name,
                              int level, int iconKind) {
            const ResponsiveLayout::Metrics rowMetrics(area);
            const qreal s = area.height();
            drawDeviceIcon(painter, QPointF(area.left() + s * .44, area.center().y()),
                           s * .32, iconKind, true);
            painter.setPen(CardInk::chrome(kBatteryForeground));
            painter.setFont(batteryFont(s * .20));
            const int nameWidth = qMax(1, qFloor(area.width() - s * 2.55));
            ResponsiveLayout::drawSingleLine(
                painter, QRectF(area.left() + s * .88, area.top(),
                          nameWidth, area.height()),
                Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetrics(painter.font()).elidedText(name, Qt::ElideRight, nameWidth));
            painter.setFont(batteryFont(s * .19));
            painter.setPen(CardInk::chrome(kBatteryForeground));
            ResponsiveLayout::drawSingleLine(
                painter, QRectF(area.right() - s * 1.59, area.top(),
                          s * .65, area.height()),
                Qt::AlignRight | Qt::AlignVCenter,
                level >= 0 ? QString::number(qBound(0, level, 100)) + QChar('%')
                           : QStringLiteral("—"));
            const qreal height = s * .15;
            const qreal stroke = qMin(height * .18, rowMetrics.stroke(painter, .014));
            const QRectF bounds(area.right() - s * .71,
                                area.center().y() - height * .5, s * .35, height);
            const QRectF body = bounds.adjusted(stroke * .5, stroke * .5,
                                                -height * .24 - stroke * .5, -stroke * .5);
            const qreal radius = height * .20;
            painter.setPen(QPen(CardInk::chrome(kBatteryForeground), stroke));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(body, radius, radius);
            if (level >= 0) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(CardInk::chrome(kBatteryProgress));
                const qreal inset = stroke * 1.5;
                QRectF fill = body.adjusted(inset, inset, -inset, -inset);
                fill.setWidth(fill.width() * qBound(0, level, 100) / 100.0);
                if (fill.width() > 0.0 && fill.height() > 0.0) {
                    const qreal fillRadius = qMin(radius * .5, fill.width() * .5);
                    painter.drawRoundedRect(fill, fillRadius, fillRadius);
                }
            }
            // 端子使用垂直居中的短胶囊，与外壳保留间隙，避免看起来像悬浮的减号。
            const QRectF terminal(bounds.right() - height * .14,
                                  bounds.center().y() - height * .18,
                                  height * .14, height * .36);
            painter.setPen(Qt::NoPen);
            painter.setBrush(CardInk::chrome(kBatteryForeground));
            painter.drawRoundedRect(terminal, terminal.width() * .5, terminal.width() * .5);
        };
        // 六行等高，只有真实设备填充内容，剩余行保持空白。
        const qreal rowHeight = card.height() / batteryListRows();
        const QRectF firstRow(card.left(), card.top(), card.width(), rowHeight);
        const QRectF secondRow(card.left(), card.top() + rowHeight,
                               card.width(), rowHeight);
        row(firstRow, m_hostDeviceName,
            m_hasBattery ? m_batteryLevel : -1, 0);
        for (int slot = 0; slot < qMin(batteryListRows() - 1,
                                       int(m_connectedDevices.size())); ++slot) {
            const ConnectedDevice& device = m_connectedDevices.at(slot);
            const QRectF deviceRow(card.left(), secondRow.top() + rowHeight * slot,
                                   card.width(), rowHeight);
            row(deviceRow,
                device.name.isEmpty() ? QStringLiteral("已连接设备") : device.name,
                device.level, device.iconKind);
        }
        painter.setPen(QPen(CardInk::chrome(QColor(238, 240, 240, 25)),
                      cardMetrics.stroke(painter, .0015)));
        for (int i = 1; i < batteryListRows(); ++i) {
            const qreal y = card.top() + rowHeight * i;
            painter.drawLine(QPointF(card.left() + rowHeight * .88, y),
                             QPointF(card.right(), y));
        }
        painter.restore();
        return;
    }

    painter.restore();
}
