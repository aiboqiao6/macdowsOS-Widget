#include "widgets/desktopwidget.h"
#include "widgets/cardink.h"
#include "widgets/cardmetrics.h"
#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include <QPainter>
#include <QPainterPath>
#include <QFontMetrics>
#include <QFontMetricsF>

using namespace CardMetrics;
using AppFonts::displayFont;

#include "widgets/weatherformat.h"
#include <QHash>
#include <limits>
#include <array>

using namespace WeatherFormat;

QRectF DesktopWidget::drawWeatherIcon(QPainter& painter, const QRectF& rect, bool night,
                                      int weatherCode) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, GraphicsQuality::enabled());

    // 使用随程序打包的白色天气素材，保留原始抗锯齿透明通道。
    QString iconName = weatherCode >= 0 ? QString::number(weatherCode)
                                         : QStringLiteral("01");
    if (weatherCode >= 0 && weatherCode < 10)
        iconName = iconName.rightJustified(2, QLatin1Char('0'));
    if (night && (iconName == QStringLiteral("00")
                  || iconName == QStringLiteral("01")
                  || iconName == QStringLiteral("03")
                  || iconName == QStringLiteral("13")))
        iconName += QLatin1Char('n');

    static QHash<QString, QImage> iconCache;
    // 素材是白色图标；亮色模式下按墨色重着色，否则会白底白图。
    const QString cacheKey = CardInk::dark() ? iconName : iconName + QStringLiteral("|ink");
    auto it = iconCache.constFind(cacheKey);
    if (it == iconCache.cend()) {
        QImage source(QStringLiteral(":/weather/%1.png").arg(iconName));
        if (source.isNull())
            source.load(QStringLiteral(":/weather/01.png"));
        source = source.convertToFormat(QImage::Format_ARGB32);

        // 裁掉天气素材的透明外边距，确保图标真实大小与视觉中心正确。
        int left = source.width();
        int top = source.height();
        int right = -1;
        int bottom = -1;
        for (int y = 0; y < source.height(); ++y) {
            const QRgb* scan = reinterpret_cast<const QRgb*>(source.constScanLine(y));
            for (int x = 0; x < source.width(); ++x) {
                if (qAlpha(scan[x]) == 0)
                    continue;
                left = qMin(left, x);
                top = qMin(top, y);
                right = qMax(right, x);
                bottom = qMax(bottom, y);
            }
        }
        if (right >= left && bottom >= top)
            source = source.copy(QRect(left, top, right - left + 1, bottom - top + 1));
        if (!CardInk::dark()) {
            // 只替换 RGB，保留原始 alpha 覆盖，抗锯齿边缘不变。
            const QColor ink = CardInk::chrome(QColor(255, 255, 255, 255));
            for (int y = 0; y < source.height(); ++y) {
                QRgb* scan = reinterpret_cast<QRgb*>(source.scanLine(y));
                for (int x = 0; x < source.width(); ++x) {
                    const int alpha = qAlpha(scan[x]);
                    scan[x] = qRgba(ink.red(), ink.green(), ink.blue(), alpha);
                }
            }
        }
        it = iconCache.constFind(iconCache.insert(cacheKey, source).key());
    }

    const QRectF paintedBounds = ResponsiveLayout::drawImageFitted(painter, rect, it.value());
    painter.restore();
    return paintedBounds;
}

void DesktopWidget::paintWeatherCard(QPainter& painter, const QRectF& card) const
{
    painter.save();
    // 天气卡片的边距、图标与字号统一按短边参考单位计算。
    const qreal shortEdge = qMin(card.width(), card.height());
    // 2×2 天气卡片沿用单网格的字号与图标尺寸，只增加信息容量。
    const qreal unit = qMax<qreal>(1.0,
        m_cardVariant == 2 ? shortEdge * .5 : shortEdge);
    const qreal xPad = unit * .11;
    const qreal yPad = unit * .095;
    const QRectF content = card.adjusted(xPad, yPad, -xPad, -yPad);
    const qreal w = content.width();
    const qreal h = content.height();
    const ResponsiveLayout::Metrics weatherMetrics(card);
    const auto weatherFont = [unit](qreal ratio, QFont::Weight weight) {
        return displayFont(qMax(8, qRound(unit * ratio)), weight);
    };
    const auto elided = [](const QString& value, const QFont& font,
                             qreal width) {
        return QFontMetrics(font).elidedText(value, Qt::ElideRight,
                                             qMax(1, qRound(width)));
    };
    const QString temp = weatherTemperatureLabel(m_weatherTemperature);
    const QString description = m_weatherDescription.isEmpty()
        ? QStringLiteral("获取天气中…") : m_weatherDescription;
    if (m_cardVariant >= 3) {
        const QColor ink = CardInk::chrome(QColor(255, 255, 255, 248));
        const QColor secondary = CardInk::chrome(QColor(235, 244, 255, 195));
        const QString unavailable = QStringLiteral("—");
        const auto text = [&](const QRectF& rect, const QString& label, qreal size,
                              const QColor& color, Qt::Alignment alignment = Qt::AlignLeft) {
            const QFont font = weatherFont(size, size > .14 ? QFont::DemiBold : QFont::Medium);
            painter.setFont(font);
            painter.setPen(color);
            ResponsiveLayout::drawSingleLine(painter, rect, alignment | Qt::AlignVCenter,
                elided(label.isEmpty() ? unavailable : label, font, rect.width()));
        };
        const auto row = [&](qreal y, qreal height) { return QRectF(content.left(), y, w, height); };
        const qreal top = content.top();
        text(row(top, unit * .15), m_weatherLocation, .094, secondary);

        if (m_cardVariant == 6) {
            const bool hasSun = m_weatherSunrise.isValid() && m_weatherSunset.isValid();
            const QTime now = QTime::currentTime();
            const bool duringDay = hasSun && now >= m_weatherSunrise && now < m_weatherSunset;
            const QTime next = duringDay ? m_weatherSunset : m_weatherSunrise;
            const QTime other = duringDay ? m_weatherSunrise : m_weatherSunset;
            const QString title = duringDay ? QStringLiteral("日落") : QStringLiteral("日出");
            const QString otherTitle = duringDay ? QStringLiteral("日出") : QStringLiteral("日落");
            text(row(top + unit * .16, unit * .13), title, .093, secondary);
            text(row(top + unit * .28, unit * .20), next.toString(QStringLiteral("HH:mm")), .195, ink);
            const QRectF graph = row(top + unit * .51, unit * .16);
            const QColor sun = CardInk::accent(QColor(255, 184, 101));
            const qreal baseline = graph.top() + graph.height() * .68;
            painter.setPen(QPen(secondary, .65));
            painter.drawLine(QPointF(graph.left(), baseline), QPointF(graph.right(), baseline));
            if (hasSun) {
                // A daylight arc, with its marker driven by the selected city's daylight interval.
                const auto point = [&](qreal fraction) {
                    return QPointF(graph.left() + graph.width() * fraction,
                        baseline - graph.height() * .63 * 4 * fraction * (1 - fraction));
                };
                QPainterPath arc(point(0));
                arc.quadTo(QPointF(graph.center().x(), baseline - graph.height() * 1.26), point(1));
                painter.setPen(QPen(sun, 1.8, Qt::SolidLine, Qt::RoundCap));
                painter.drawPath(arc);
                if (duringDay && m_weatherSunrise < m_weatherSunset) {
                    const qreal fraction = qreal(m_weatherSunrise.secsTo(now)) / m_weatherSunrise.secsTo(m_weatherSunset);
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(sun);
                    painter.drawEllipse(point(fraction), 3., 3.);
                }
            }
            text(row(content.bottom() - unit * .14, unit * .14),
                 QStringLiteral("%1 %2").arg(otherTitle, other.isValid() ? other.toString(QStringLiteral("HH:mm")) : unavailable),
                 .086, secondary);
            painter.restore();
            return;
        }

        text(row(top + unit * .14, unit * .24), temp, .205, ink);
        drawWeatherIcon(painter, QRectF(content.right() - unit * .19, top + unit * .015,
                                       unit * .17, unit * .16), m_weatherNight, m_weatherCode);

        qreal listTop = top + unit * .39;
        if (m_cardVariant == 4) {
            const std::array<QString, 4> labels{QStringLiteral("湿度"), QStringLiteral("风"),
                QStringLiteral("降水量"), QStringLiteral("空气质量")};
            const std::array values{m_weatherHumidity, m_weatherWind, m_weatherRain, m_weatherAirQuality};
            const qreal height = (content.bottom() - listTop) / labels.size();
            for (size_t i = 0; i < labels.size(); ++i) {
                const QRectF line = row(listTop + i * height, height);
                text(QRectF(line.left(), line.top(), w * .39, height), labels[i], .078, secondary);
                text(QRectF(line.left() + w * .41, line.top(), w * .59, height), values[i], .082, ink, Qt::AlignRight);
            }
        } else {
            if (m_cardVariant == 3) {
                const int count = qMin<int>(4, m_weatherHours.size());
                const qreal cell = w / 4;
                for (int i = 0; i < count; ++i) {
                    const auto& hour = m_weatherHours[i];
                    const qreal x = content.left() + i * cell;
                    text(QRectF(x, listTop, cell, unit * .13), hour.time, .074, secondary, Qt::AlignHCenter);
                    drawWeatherIcon(painter, QRectF(x + cell * .22, listTop + unit * .14, cell * .56, unit * .13),
                                    hour.night, hour.code);
                    text(QRectF(x, listTop + unit * .28, cell, unit * .14),
                         weatherTemperatureLabel(hour.temperature), .082, ink, Qt::AlignHCenter);
                }
                if (!count)
                    text(row(listTop, unit * .25), QStringLiteral("暂无逐小时预报"), .084, secondary);
                listTop += unit * .50;
                painter.setPen(QPen(secondary, .65));
                painter.drawLine(QPointF(content.left(), listTop), QPointF(content.right(), listTop));
                listTop += unit * .06;
            }
            const int first = !m_weatherDays.isEmpty() && m_weatherDays.first().label == QStringLiteral("今天") ? 1 : 0;
            const int limit = m_cardVariant == 3 ? 5 : 4;
            const qreal height = (content.bottom() - listTop) / limit;
            const int count = qMin<int>(limit, m_weatherDays.size() - first);
            if (!count)
                text(row(listTop, unit * .22), QStringLiteral("暂无每日预报"), .084, secondary);
            for (int i = 0; i < count; ++i) {
                const auto& day = m_weatherDays[i + first];
                const qreal y = listTop + i * height;
                const qreal x = content.left();
                text(QRectF(x, y, w * .25, height), day.label, .081, secondary);
                drawWeatherIcon(painter, QRectF(x + w * .28, y + height * .17, w * .14, height * .66), day.night, day.code);
                text(QRectF(x + w * .44, y, w * .25, height), weatherTemperatureLabel(day.low), .082, secondary, Qt::AlignRight);
                text(QRectF(x + w * .72, y, w * .28, height), weatherTemperatureLabel(day.high), .083, ink, Qt::AlignRight);
            }
        }
        painter.restore();
        return;
    }
    const auto drawLocation = [&painter, unit, &elided](const QRectF& area,
                                                   const QString& value) {
        const QString label = elided(value, painter.font(), area.width() - unit * .08);
        ResponsiveLayout::drawSingleLine(painter, area, Qt::AlignLeft | Qt::AlignVCenter, label);
        const qreal textWidth = QFontMetricsF(painter.font()).horizontalAdvance(label);
        const qreal size = unit * .052;
        const QPointF anchor(area.left() + textWidth + unit * .020,
                             area.center().y());
        QPainterPath marker;
        marker.moveTo(anchor.x(), anchor.y() - size * .10);
        marker.lineTo(anchor.x() + size, anchor.y() - size * .42);
        marker.lineTo(anchor.x() + size * .64, anchor.y() + size * .52);
        marker.lineTo(anchor.x() + size * .44, anchor.y() + size * .14);
        marker.closeSubpath();
        painter.save();
        painter.setPen(Qt::NoPen);
        painter.setBrush(CardInk::chrome(QColor(224, 231, 241, 210)));
        painter.drawPath(marker);
        painter.restore();
    };
    const auto drawHighLow = [&painter, &weatherFont, unit](
                                                      const QRectF& area,
                                                      const QString& high,
                                                      const QString& low,
                                                      qreal valueFontRatio) {
        const qreal groupWidth = area.width() * .50;
        const auto group = [&painter, &weatherFont, unit, valueFontRatio](const QRectF& box,
                                                    const QString& label,
                                                    const QString& value) {
            const qreal labelWidth = box.width() * .25;
            painter.setFont(weatherFont(.040, QFont::DemiBold));
            painter.setPen(CardInk::chrome(QColor(205, 213, 226, 205)));
            const qreal half = box.height() * .50;
            ResponsiveLayout::drawSingleLine(painter, QRectF(box.left(), box.top(), labelWidth, half),
                            Qt::AlignCenter, label.left(1));
            ResponsiveLayout::drawSingleLine(painter, QRectF(box.left(), box.top() + half,
                                   labelWidth, half),
                            Qt::AlignCenter, label.mid(1, 1));
            painter.setFont(weatherFont(valueFontRatio, QFont::Normal));
            painter.setPen(CardInk::chrome(QColor(235, 240, 247, 225)));
            ResponsiveLayout::drawSingleLine(painter, QRectF(box.left() + labelWidth + unit * .006,
                                   box.top(), box.width() - labelWidth,
                                   box.height()),
                            Qt::AlignLeft | Qt::AlignVCenter,
                            weatherTemperatureLabel(value));
        };
        group(QRectF(area.left(), area.top(), groupWidth, area.height()),
              QStringLiteral("最高"), high);
        group(QRectF(area.left() + groupWidth, area.top(),
                     groupWidth, area.height()),
              QStringLiteral("最低"), low);
    };

    if (m_cardVariant == 0) {
        painter.setFont(weatherFont(.075, QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(240, 244, 250, 228)));
        drawLocation(QRectF(content.left(), content.top(), w, h * .105),
                     m_weatherLocation);

        // 紧凑天气卡片依次排列地点、温度、天气状态和高低温。
        painter.setFont(weatherFont(.22, QFont::Normal));
        painter.setPen(CardInk::chrome(QColor(248, 250, 253, 242)));
        const QRectF temperatureArea(content.left(), content.top() + h * .17,
                                     w, h * .27);
        const QRectF temperatureBounds = ResponsiveLayout::drawSingleLine(
            painter, temperatureArea, Qt::AlignLeft | Qt::AlignVCenter, temp);
        const QRectF highLowArea(content.left(), content.top() + h * .755,
                                 w, h * .17);
        const qreal iconSize = unit * .115;
        const qreal flowGap = unit * .018;
        const qreal descriptionHeight = h * .10;
        const qreal preferredIconTop = content.top() + h * .44;
        const qreal latestIconTop = highLowArea.top() - flowGap
                                  - descriptionHeight - flowGap - iconSize;
        const qreal iconTop = qMin(latestIconTop,
            qMax(preferredIconTop, temperatureBounds.bottom() + flowGap));
        const QRectF iconArea(content.left(), iconTop, iconSize, iconSize);
        drawWeatherIcon(painter, iconArea,
                        m_weatherNight, m_weatherCode);
        painter.setFont(weatherFont(weatherCompactConditionFontRatio(),
                              QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(235, 239, 246, 220)));
        // 短天气描述居中于图标列，长描述从同一前沿展开。
        const qreal measuredDescriptionWidth =
            QFontMetricsF(painter.font()).tightBoundingRect(description).width();
        const qreal descriptionWidth = qMin(
            w * .72, qMax(iconSize, measuredDescriptionWidth));
        const QRectF descriptionArea(content.left(), iconArea.bottom() + flowGap,
                                     descriptionWidth, descriptionHeight);
        ResponsiveLayout::drawSingleLine(
            painter, descriptionArea, Qt::AlignCenter,
            elided(description, painter.font(), descriptionArea.width()));
        drawHighLow(highLowArea, m_weatherHigh, m_weatherLow, .115);
        painter.restore();
        return;
    }

    if (m_cardVariant == 1) {
        painter.setFont(weatherFont(.068, QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(240, 244, 250, 228)));
        drawLocation(QRectF(content.left(), content.top(), w * .56, h * .105),
                     m_weatherLocation);
        painter.setFont(weatherFont(.205, QFont::Normal));
        painter.setPen(CardInk::chrome(QColor(248, 250, 253, 242)));
        ResponsiveLayout::drawSingleLine(painter, QRectF(content.left(), content.top() + h * .17,
                               w * .43, h * .27),
                        Qt::AlignLeft | Qt::AlignVCenter, temp);
        const qreal summaryWidth = w * .37;
        const qreal summaryLeft = content.right() - summaryWidth;
        const qreal iconSize = unit * (darkModeEnabled() ? .10 : .14);
        const qreal conditionWidth = iconSize * (darkModeEnabled() ? 1.0 : 1.35);
        const QRectF conditionColumn(content.right() - conditionWidth,
                                     content.top(), conditionWidth, h * .27);
        const QRectF summaryIcon(conditionColumn.center().x() - iconSize * .5,
                                 content.top() + unit * (darkModeEnabled() ? .020 : -.050),
                                 iconSize, iconSize);
        const QRectF paintedSummaryIcon = drawWeatherIcon(
            painter, summaryIcon, m_weatherNight, m_weatherCode);
        painter.setFont(weatherFont(weatherWideConditionFontRatio(),
                              QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(232, 237, 245, 220)));
        const qreal conditionTextTop = paintedSummaryIcon.bottom()
                                       + unit * weatherConditionGapRatio();
        const QRectF conditionText(
            summaryLeft, conditionTextTop,
            summaryWidth,
            qMax<qreal>(0.0, conditionColumn.bottom() - conditionTextTop));
        ResponsiveLayout::drawSingleLine(
            painter, conditionText, Qt::AlignRight | Qt::AlignVCenter,
            elided(description, painter.font(), conditionText.width()));
        drawHighLow(QRectF(summaryLeft, content.top() + h * .28,
                           summaryWidth, h * .15),
                    m_weatherHigh, m_weatherLow, .115);
        const qreal stripTop = content.top() + h * .535;
        const qreal stripHeight = h * .40;
        const int hourCount = qMin(weatherHourlySlots(), m_weatherHours.size());
        if (hourCount > 0) {
            // 部分网络回复仍保留六列布局，后续数据到达时不改变已有位置。
            const qreal cellW = w / weatherHourlySlots();
            for (int i = 0; i < hourCount; ++i) {
                const WeatherHour& hour = m_weatherHours.at(i);
                const QRectF cell(content.left() + cellW * i, stripTop,
                                  cellW, stripHeight);
                painter.setFont(weatherFont(.060, QFont::Normal));
                painter.setPen(CardInk::chrome(QColor(193, 204, 222, 190)));
                ResponsiveLayout::drawSingleLine(painter, QRectF(cell.left(), cell.top(), cell.width(),
                                       stripHeight * .18),
                                Qt::AlignCenter, hour.time);
                const qreal icon = unit * (darkModeEnabled() ? .125 : .14);
                drawWeatherIcon(painter, QRectF(cell.center().x() - icon * .5,
                                          cell.top() + stripHeight * .24,
                                          icon, icon * .84),
                                hour.night, hour.code);
                painter.setFont(weatherFont(.060, QFont::DemiBold));
                painter.setPen(CardInk::chrome(QColor(235, 240, 247, 218)));
                ResponsiveLayout::drawSingleLine(painter, QRectF(cell.left(),
                                       cell.top() + stripHeight * .88,
                                       cell.width(), stripHeight * .18),
                                Qt::AlignCenter,
                                weatherTemperatureLabel(hour.temperature));
            }
        }
        painter.restore();
        return;
    }

    painter.setFont(weatherFont(weatherLargeLocationFontRatio(), QFont::DemiBold));
    painter.setPen(CardInk::chrome(QColor(241, 245, 251, 232)));
    drawLocation(QRectF(content.left(), content.top(), w * .56, unit * .11),
                 m_weatherLocation);
    painter.setFont(weatherFont(weatherLargeTemperatureFontRatio(), QFont::Normal));
    painter.setPen(CardInk::chrome(QColor(249, 251, 254, 242)));
    ResponsiveLayout::drawSingleLine(painter, QRectF(content.left(), content.top() + unit * .155,
                           w * .45, unit * .25),
                    Qt::AlignLeft | Qt::AlignVCenter, temp);
    // 右侧用紧凑的图标与状态摘要显示当前天气，高低温位于其下方。
    const qreal summaryWidth = w * .35;
    const qreal summaryLeft = content.right() - summaryWidth;
    const qreal iconSize = unit * .14;
    const qreal conditionWidth = iconSize * 1.35;
    const QRectF conditionColumn(content.right() - conditionWidth,
                                 content.top(), conditionWidth, unit * .22);
    const QRectF summaryIcon(conditionColumn.center().x() - iconSize * .5,
                             content.top() + unit * .025,
                             iconSize, iconSize * .84);
    const QRectF paintedSummaryIcon = drawWeatherIcon(
        painter, summaryIcon, m_weatherNight, m_weatherCode);
    painter.setFont(weatherFont(weatherLargeConditionFontRatio(), QFont::Normal));
    painter.setPen(CardInk::chrome(QColor(202, 211, 226, 195)));
    const qreal conditionTextTop = paintedSummaryIcon.bottom()
                                   + unit * weatherConditionGapRatio();
    const QRectF conditionText(conditionColumn.left(), conditionTextTop,
                               conditionColumn.width(),
                               qMax<qreal>(0.0,
                                   conditionColumn.bottom()
                                   - conditionTextTop));
    ResponsiveLayout::drawSingleLine(
        painter, conditionText, Qt::AlignCenter,
        elided(description, painter.font(), conditionText.width()));
    drawHighLow(QRectF(summaryLeft, content.top() + unit * .230,
                       summaryWidth, unit * .15),
                m_weatherHigh, m_weatherLow,
                weatherLargeRangeFontRatio());
    // 当前天气、六小时预报和五日列表分别使用固定比例分区。
    const qreal cardHeight = card.height();
    const qreal summaryDividerY = card.top()
                                  + cardHeight * weatherSummaryDividerRatio();
    const qreal hourlyTop = card.top()
                            + cardHeight * weatherHourlyTopRatio();
    const int hourCount = qMin(weatherHourlySlots(), m_weatherHours.size());
    if (hourCount > 0) {
        const qreal cellW = w / weatherHourlySlots();
        for (int i = 0; i < hourCount; ++i) {
            const WeatherHour& hour = m_weatherHours.at(i);
            const QRectF cell(content.left() + cellW * i, hourlyTop,
                              cellW, cardHeight * .20);
            painter.setFont(weatherFont(weatherLargeHourlyFontRatio(), QFont::Normal));
            painter.setPen(CardInk::chrome(QColor(196, 206, 222, 195)));
            ResponsiveLayout::drawSingleLine(painter, QRectF(cell.left(), cell.top(), cell.width(),
                                   cardHeight * .055),
                            Qt::AlignCenter, hour.time);
            const qreal icon = unit * .14;
            drawWeatherIcon(painter, QRectF(cell.center().x() - icon * .5,
                                      hourlyTop + cardHeight
                                                  * weatherHourlyIconOffsetRatio(),
                                      icon, icon * .82),
                            hour.night, hour.code);
            painter.setFont(weatherFont(weatherLargeHourlyFontRatio(), QFont::DemiBold));
            painter.setPen(CardInk::chrome(QColor(241, 245, 251, 225)));
            ResponsiveLayout::drawSingleLine(painter, QRectF(cell.left(),
                                   hourlyTop + cardHeight
                                               * weatherHourlyTemperatureOffsetRatio(),
                                   cell.width(), cardHeight * .055),
                            Qt::AlignCenter,
                            weatherTemperatureLabel(hour.temperature));
        }
    }
    // 小时文字完成后重绘分隔线，避免后续文字批次影响抗锯齿边缘。
    ResponsiveLayout::drawLine(
        painter, weatherMetrics, QPointF(content.left(), summaryDividerY),
        QPointF(content.right(), summaryDividerY),
        CardInk::chrome(QColor(255, 255, 255, 105)), .003);
    const qreal dividerY = card.top()
                           + cardHeight * weatherDailyDividerRatio();
    ResponsiveLayout::drawLine(
        painter, weatherMetrics, QPointF(content.left(), dividerY),
        QPointF(content.right(), dividerY),
        CardInk::chrome(QColor(255, 255, 255, 105)), .003);
    const int dayStart = !m_weatherDays.isEmpty()
                         && m_weatherDays.first().label == QStringLiteral("今天")
                       ? 1 : 0;
    const int dayCount = qMin(weatherDailySlots(),
                              qMax(0, m_weatherDays.size() - dayStart));
    const qreal rowTop = card.top() + cardHeight * .56;
    // 部分预报仍保留五行布局，避免单日数据撑满整个区域。
    const qreal rowH = qMax<qreal>(
        0.0, (content.bottom() - rowTop) / weatherDailySlots());

    // 所有日期共用温度数值范围，区间条的位置可直接比较。
    const auto numericTemperature = [](QString value, qreal* result) {
        value.remove(QChar(0x2103));
        value.remove(QChar(0x00B0));
        bool ok = false;
        const qreal number = value.trimmed().toDouble(&ok);
        if (ok && result)
            *result = number;
        return ok;
    };
    qreal scaleMinimum = std::numeric_limits<qreal>::max();
    qreal scaleMaximum = std::numeric_limits<qreal>::lowest();
    bool hasTemperatureScale = false;
    for (int i = 0; i < dayCount; ++i) {
        const WeatherDay& day = m_weatherDays.at(i + dayStart);
        qreal value = 0.0;
        if (numericTemperature(day.low, &value)) {
            scaleMinimum = qMin(scaleMinimum, value);
            scaleMaximum = qMax(scaleMaximum, value);
            hasTemperatureScale = true;
        }
        if (numericTemperature(day.high, &value)) {
            scaleMinimum = qMin(scaleMinimum, value);
            scaleMaximum = qMax(scaleMaximum, value);
            hasTemperatureScale = true;
        }
    }
    const qreal temperatureSpan = scaleMaximum - scaleMinimum;
    for (int i = 0; i < dayCount; ++i) {
        const WeatherDay& day = m_weatherDays.at(i + dayStart);
        const QRectF row(content.left(), rowTop + rowH * i, content.width(), rowH);
        painter.setFont(weatherFont(weatherLargeDailyLabelFontRatio(),
                              QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(226, 232, 242, 210)));
        ResponsiveLayout::drawSingleLine(painter, QRectF(row.left(), row.top(), w * .12, row.height()),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        normalizedWeekdayLabel(day.label));
        const qreal icon = unit * .13;
        drawWeatherIcon(painter, QRectF(row.left() + w * .13,
                                  row.center().y() - icon * .5,
                                  icon, icon * .88),
                        day.night, day.code);
        painter.setFont(weatherFont(weatherLargeDailyTemperatureFontRatio(),
                              QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(219, 227, 239, 204)));
        ResponsiveLayout::drawSingleLine(painter, QRectF(row.left() + w * .30, row.top(),
                               w * .12, row.height()),
                        Qt::AlignLeft | Qt::AlignVCenter,
                        weatherTemperatureLabel(day.low));
        const QRectF rangeArea(row.left() + w * .47,
                               row.center().y() - row.height() * .12,
                               row.width() - w * .59,
                               row.height() * .24);
        qreal low = 0.0;
        qreal high = 0.0;
        const bool hasLow = numericTemperature(day.low, &low);
        const bool hasHigh = numericTemperature(day.high, &high);
        if (hasTemperatureScale && hasLow && hasHigh) {
            const qreal lowRatio = qFuzzyIsNull(temperatureSpan)
                ? .5 : (low - scaleMinimum) / temperatureSpan;
            const qreal highRatio = qFuzzyIsNull(temperatureSpan)
                ? .5 : (high - scaleMinimum) / temperatureSpan;
            ResponsiveLayout::drawRangeBar(
                painter, weatherMetrics, rangeArea, lowRatio, highRatio,
                CardInk::chrome(QColor(255, 255, 255, 28)),
                CardInk::chrome(QColor(238, 242, 248, 185)), .010, .035);
        } else {
            ResponsiveLayout::drawLine(
                painter, weatherMetrics,
                QPointF(rangeArea.left(), rangeArea.center().y()),
                QPointF(rangeArea.right(), rangeArea.center().y()),
                CardInk::chrome(QColor(255, 255, 255, 28)), .010);
        }
        painter.setPen(CardInk::chrome(QColor(219, 227, 239, 204)));
        ResponsiveLayout::drawSingleLine(painter, QRectF(row.right() - w * .11, row.top(),
                               w * .11, row.height()),
                        Qt::AlignRight | Qt::AlignVCenter,
                        weatherTemperatureLabel(day.high));
    }
    painter.restore();
}
