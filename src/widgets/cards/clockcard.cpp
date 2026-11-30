#include "widgets/desktopwidget.h"
#include "widgets/cardink.h"
#include "widgets/cardmetrics.h"
#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include <QPainter>
#include <QTimeZone>
#include <QtMath>

using namespace CardMetrics;
using AppFonts::displayFont;

void DesktopWidget::drawAnalogClock(QPainter& painter, const QRectF& rect, QTime time,
                                    bool darkPlate, bool transparentDial, bool worldDial) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    const ResponsiveLayout::Metrics metrics(rect);
    const QPointF c = rect.center();
    const qreal r = qMin(rect.width(), rect.height()) * clockDialRadiusRatio();
    const bool lightDial = m_previewSurface == PreviewSurface::GalleryGlass && m_cardVariant == 0;
    const bool previousInk = CardInk::dark();
    if (lightDial)
        CardInk::setDark(false);
    // 表盘画在深色底板（多城市、城市时钟）上时保留浅色墨，直接画在玻璃上时随外观模式翻转。
    const auto ink = [darkPlate](const QColor& color) {
        return darkPlate ? color : CardInk::chrome(color);
    };
    const auto accent = [darkPlate](const QColor& color) {
        return darkPlate ? color : CardInk::accent(color);
    };
    if (transparentDial && !worldDial) {
        // 给刻度留出一层渐隐的底色，让浅色壁纸上的数字仍可辨认。
        const qreal shadeRadius = r + metrics.size(.09);
        QRadialGradient shade(c, shadeRadius);
        shade.setColorAt(0.0, QColor(12, 22, 25, 126));
        shade.setColorAt(0.87, QColor(12, 22, 25, 126));
        shade.setColorAt(1.0, QColor(12, 22, 25, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(shade);
        painter.drawEllipse(c, shadeRadius, shadeRadius);
    } else if (!transparentDial) {
        painter.setPen(QPen(ink(QColor(247, 250, 255, 72)), metrics.stroke(painter, .004)));
        painter.setBrush(lightDial ? QColor(252, 253, 253) : ink(QColor(255, 255, 255, 16)));
        painter.drawEllipse(c, r, r);
        for (int i = 0; i < 60; ++i) {
            const qreal a = (i / 60.0) * 2.0 * M_PI - M_PI / 2.0;
            const qreal outer = r - metrics.size(.012);
            const qreal inner = r - metrics.size((i % 5 == 0) ? .052 : .028);
            painter.setPen(QPen(ink(QColor(245, 249, 255, (i % 5 == 0) ? 210 : 100)),
                          metrics.stroke(painter, (i % 5 == 0) ? .008 : .004),
                          Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(c + QPointF(std::cos(a), std::sin(a)) * inner,
                       c + QPointF(std::cos(a), std::sin(a)) * outer);
        }
    }
    const int numberSize = transparentDial ? qMax(1, qRound(r * (worldDial ? .31 : .34)))
                                           : qMax(13, qRound(r * .23));
    const QColor numberInk = transparentDial ? QColor(235, 240, 240, 222)
                                             : QColor(238, 243, 253, 218);
    QFont numberFont = displayFont(numberSize, worldDial ? QFont::Normal : QFont::DemiBold);
    if (worldDial)
        numberFont.setPixelSize(numberSize);
    painter.setFont(numberFont);
    painter.setPen(ink(numberInk));
    const qreal numberRadius = transparentDial ? r : r - metrics.size(.108);
    for (int hour = 1; hour <= 12; ++hour) {
        const qreal a = (hour / 12.0) * 2.0 * M_PI - M_PI / 2.0;
        const QPointF pos = c + QPointF(std::cos(a), std::sin(a)) * numberRadius;
        const QString label = QString::number(hour);
        const qreal labelBox = metrics.size(transparentDial ? .18 : .104);
        ResponsiveLayout::drawSingleLine(painter, QRectF(pos.x() - labelBox * .5,
                                                    pos.y() - labelBox * .5,
                                                    labelBox, labelBox),
                       Qt::AlignCenter, label);
    }
    const auto hand = [&painter, c](qreal angle, qreal length, qreal width, const QColor& color) {
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(c, c + QPointF(std::cos(angle), std::sin(angle)) * length);
    };
    const qreal sec = (time.second() + time.msec() / 1000.0) / 60.0 * 2.0 * M_PI - M_PI / 2.0;
    const qreal min = (time.minute() + time.second() / 60.0) / 60.0 * 2.0 * M_PI - M_PI / 2.0;
    const qreal hour = ((time.hour() % 12) + time.minute() / 60.0) / 12.0 * 2.0 * M_PI - M_PI / 2.0;
    hand(hour, r * (worldDial ? .65 : .52),
         metrics.stroke(painter, worldDial ? .031 : (transparentDial ? .025 : .020)),
         ink(QColor(250, 252, 255, 230)));
    hand(min, r * (worldDial ? 1.10 : .73),
         metrics.stroke(painter, worldDial ? .025 : (transparentDial ? .018 : .013)),
         ink(QColor(250, 252, 255, 220)));
    if (!worldDial) {
        const QColor secondInk = transparentDial ? QColor(235, 243, 242, 150)
                                                 : QColor(255, 174, 172, 230);
        hand(sec, r * .80, metrics.stroke(painter, .006), accent(secondInk));
    }
    if (transparentDial) {
        painter.setPen(QPen(ink(QColor(240, 246, 246, 225)), metrics.stroke(painter, .013)));
        painter.setBrush(Qt::NoBrush);
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent(QColor(255, 195, 194, 240)));
    }
    painter.drawEllipse(c, metrics.size(.016), metrics.size(.016));
    CardInk::setDark(previousInk);
    painter.restore();
}

void DesktopWidget::drawDigitalClock(QPainter& painter, const QRectF& rect,
                                     const QDateTime& now) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    const ResponsiveLayout::Metrics metrics(rect);
    const qreal faceInset = metrics.size(clockFaceInsetRatio());
    const QRectF face = rect.adjusted(faceInset, faceInset,
                                      -faceInset, -faceInset);
    const bool wideLayout = face.width() >= face.height() * 1.35;
    painter.setPen(CardInk::chrome(QColor(246, 249, 255, 238)));
    painter.setFont(displayFont(qMax(22, qRound(face.height()
                                          * (wideLayout ? .38 : .23))),
                          QFont::DemiBold));
    const QRectF timeArea = wideLayout
        ? QRectF(face.left() + face.width() * .04,
                 face.top() + face.height() * .06,
                 face.width() * .92, face.height() * .66)
        : face.adjusted(face.width() * .08, face.height() * .20,
                        -face.width() * .08, -face.height() * .22);
    ResponsiveLayout::drawSingleLine(painter, timeArea, Qt::AlignCenter,
                                     now.toString(QStringLiteral("HH:mm")));
    painter.setPen(CardInk::chrome(QColor(220, 229, 244, 220)));
    painter.setFont(displayFont(qMax(8, qRound(face.height()
                                         * (wideLayout ? .085 : .075))),
                          QFont::Normal));
    const QRectF locationArea = wideLayout
        ? QRectF(face.left(), face.top() + face.height() * .72,
                 face.width(), face.height() * .18)
        : face.adjusted(0, face.height() * .73, 0, -face.height() * .08);
    ResponsiveLayout::drawSingleLine(
        painter, locationArea, Qt::AlignCenter,
        QStringLiteral("LOCAL"));
    // 横向数字时钟使用完整文字区域，方形布局才使用环形刻度。
    if (wideLayout) {
        painter.restore();
        return;
    }
    painter.setPen(QPen(CardInk::chrome(QColor(235, 242, 255, 150)),
                  metrics.stroke(painter, .003), Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 48; ++i) {
        const qreal angle = (i / 48.0) * 2.0 * M_PI - M_PI / 2.0;
        const qreal outer = qMin(face.width(), face.height()) * .43;
        const qreal inner = outer - metrics.size((i % 4 == 0) ? .020 : .010);
        const QPointF c = face.center();
        painter.drawLine(c + QPointF(std::cos(angle), std::sin(angle)) * inner,
                   c + QPointF(std::cos(angle), std::sin(angle)) * outer);
    }
    painter.restore();
}

void DesktopWidget::drawClockFace(QPainter& painter, const QRectF& rect, int style,
                                  const QDateTime& now) const
{
    const ResponsiveLayout::Metrics metrics(rect);
    if (style == 2 || style == 8) {
        drawDigitalClock(painter, rect, now);
        return;
    }
    if (style == 5 || style == 6 || style == 7) {
        painter.save();
        const int count = style == 5 ? 4 : (style == 6 ? 3 : 4);
        const int cols = style == 5 ? 2 : (style == 6 ? 3 : 4);
        const bool glassDial = !m_previewOnly && materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
        const bool wideWorld = style == 7;
        const bool wideGlass = wideWorld && glassDial;
        const qreal sideInset = wideGlass ? rect.width() * .032 : 0.0;
        const qreal gap = wideGlass ? 0.0 : rect.width() * .05;
        const qreal cellW = (rect.width() - 2.0 * sideInset - gap * (cols - 1)) / cols;
        const qreal cellH = style == 5 ? (rect.height() - gap) / 2.0 : rect.height();
        struct City {
            QString name;
            QTimeZone zone;
        };
        static const City compactCities[] = {
            {QStringLiteral("东京"), QTimeZone("Asia/Tokyo")},
            {QStringLiteral("北京"), QTimeZone("Asia/Shanghai")},
            {QStringLiteral("巴黎"), QTimeZone("Europe/Paris")},
            {QStringLiteral("纽约"), QTimeZone("America/New_York")},
        };
        static const City wideCities[] = {
            {QStringLiteral("伦敦"), QTimeZone("Europe/London")},
            {QStringLiteral("上海"), QTimeZone("Asia/Shanghai")},
            {QStringLiteral("洛杉矶"), QTimeZone("America/Los_Angeles")},
            {QStringLiteral("巴黎"), QTimeZone("Europe/Paris")},
        };
        const City* cities = wideWorld ? wideCities : compactCities;
        for (int i = 0; i < count; ++i) {
            const QRectF cell(rect.left() + sideInset + (i % cols) * (cellW + gap),
                              rect.top() + (i / cols) * (cellH + gap), cellW, cellH);
            if (!glassDial) {
                painter.setPen(QPen(QColor(255, 255, 255, 72), metrics.stroke(painter, .003)));
                painter.setBrush(QColor(32, 37, 48, style == 7 ? 198 : 182));
                painter.drawRoundedRect(cell, qMin(cellW, cellH) * .16, qMin(cellW, cellH) * .16);
            }
            QRectF dial = cell.adjusted(cellW * .08, cellH * .08, -cellW * .08, -cellH * .08);
            if (glassDial) {
                const qreal diameter = qMin(cellW * .81, cellH * (wideGlass ? .41 : .58));
                const qreal centerY = cell.top() + cellH * (wideGlass ? .364 : .41);
                dial = QRectF(0, 0, diameter, diameter);
                dial.moveCenter(QPointF(cell.center().x(), centerY));
            }
            const QDateTime cityTime = now.toTimeZone(cities[i].zone);
            drawAnalogClock(painter, dial, cityTime.time(), true, glassDial, wideGlass);
            painter.setPen(glassDial ? QColor(238, 242, 240, 222) : QColor(225, 232, 244, 185));
            const qreal captionSize = cellH * (wideGlass ? .066 : glassDial ? .052 : .07);
            const int captionFontSize = qMax(8, qRound(captionSize));
            QFont captionFont = displayFont(captionFontSize, glassDial ? QFont::DemiBold : QFont::Normal);
            if (wideGlass)
                captionFont.setPixelSize(captionFontSize);
            painter.setFont(captionFont);
            const qreal captionTop = cell.top() + cellH * (wideGlass ? .60 : .81);
            const QRectF caption(cell.left(), captionTop, cell.width(), cellH * .12);
            ResponsiveLayout::drawSingleLine(painter, caption, Qt::AlignCenter,
                                             cities[i].name);
            if (wideGlass) {
                const qint64 dayDelta = now.date().daysTo(cityTime.date());
                const QString day = dayDelta < 0 ? QStringLiteral("昨天") :
                    dayDelta > 0 ? QStringLiteral("明天") : QStringLiteral("今天");
                const int offset = cityTime.offsetFromUtc() - now.offsetFromUtc();
                const QString hours = QStringLiteral("%1%2 小时")
                    .arg(offset >= 0 ? QStringLiteral("+") : QString())
                    .arg(offset / 3600.0);
                const qreal rowStep = cellH * .08;
                painter.setPen(QColor(238, 242, 240, 112));
                ResponsiveLayout::drawSingleLine(painter, caption.translated(0, rowStep),
                                                 Qt::AlignCenter, day);
                ResponsiveLayout::drawSingleLine(painter, caption.translated(0, 2 * rowStep),
                                                 Qt::AlignCenter, hours);
            }
        }
        painter.restore();
        return;
    }

    painter.save();
    const qreal faceInset = metrics.size(clockFaceInsetRatio());
    const QRectF face = rect.adjusted(faceInset, faceInset,
                                      -faceInset, -faceInset);
    if (style == 1 || style == 4) {
        painter.setPen(QPen(QColor(255, 255, 255, 50), metrics.stroke(painter, .003)));
        painter.setBrush(QColor(26, 30, 38, 215));
        painter.drawRoundedRect(face, qMin(face.width(), face.height()) * .16,
                          qMin(face.width(), face.height()) * .16);
    }
    const bool cityClock = style == 3 || style == 4;
    QRectF dialArea = face;
    QRectF cityArea;
    if (cityClock) {
        const qreal labelHeight = rect.height() * clockCityLabelHeightRatio();
        const qreal labelGap = rect.height() * clockCityLabelGapRatio();
        cityArea = QRectF(face.left(), face.bottom() - labelHeight,
                          face.width(), labelHeight);
        dialArea.setBottom(cityArea.top() - labelGap);
    }
    const qreal dialInset = metrics.size(clockDialInsetRatio());
    const QRectF dial = style == 1 || style == 4
        ? dialArea.adjusted(dialInset, dialInset, -dialInset, -dialInset)
        : dialArea;
    static const QTimeZone beijing("Asia/Shanghai");
    const QTime time = cityClock ? now.toTimeZone(beijing).time() : now.time();
    drawAnalogClock(painter, dial, time, style == 1 || style == 4, false);
    if (cityClock) {
        painter.setPen(style == 1 || style == 4 ? QColor(235, 239, 247, 205)
                                         : CardInk::chrome(QColor(89, 98, 112, 205)));
        painter.setFont(displayFont(qMax(8, qRound(rect.height() * .065)), QFont::DemiBold));
        ResponsiveLayout::drawSingleLine(painter, cityArea, Qt::AlignCenter, QStringLiteral("北京"));
    }
    painter.restore();
}

void DesktopWidget::paintClockCard(QPainter& painter, const QRectF& card, const QDateTime& now) const
{
    painter.save();
    const ResponsiveLayout::Metrics clockMetrics(card);
    const qreal inset = clockMetrics.size(clockCardInsetRatio());
    drawClockFace(painter, card.adjusted(inset, inset, -inset, -inset), m_cardVariant, now);
    painter.restore();
}
