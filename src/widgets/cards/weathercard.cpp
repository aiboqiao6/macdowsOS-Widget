#include "widgets/desktop/desktopwidget.h"
#include "cardink.h"
#include "cardmetrics.h"
#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include <QPainter>
#include <QPainterPath>
#include <QFontMetrics>
#include <QFontMetricsF>

using namespace CardMetrics;
using AppFonts::displayFont;

#include "weatherformat.h"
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
        const QColor rule = CardInk::chrome(QColor(230, 242, 255, 68));
        const QString unavailable = QStringLiteral("—");
        const auto text = [&](const QRectF& rect, const QString& label, qreal size, const QColor& color,
                              Qt::Alignment alignment = Qt::AlignLeft, bool elide = false) {
            const QFont font = weatherFont(size, size >= .14 ? QFont::DemiBold : QFont::Medium);
            const QString& value = label.isEmpty() ? unavailable : label;
            painter.setFont(font);
            painter.setPen(color);
            ResponsiveLayout::drawSingleLine(painter, rect, alignment | Qt::AlignVCenter,
                elide ? elided(value, font, rect.width()) : value);
        };
        const auto row = [&](qreal offset, qreal height) {
            return QRectF(content.left(), content.top() + unit * offset, w, unit * height);
        };
        const auto divider = [&](qreal offset) {
            const QRectF line = row(offset, 0);
            painter.setPen(QPen(rule, .65));
            painter.drawLine(line.topLeft(), line.topRight());
        };
        const auto time = [&](const QTime& value) {
            return value.isValid() ? value.toString(QStringLiteral("HH:mm")) : unavailable;
        };
        QRectF location = row(0, .14);
        if (m_cardVariant != 6)
            location.setRight(content.right() - unit * .20);
        text(location, m_weatherLocation, .085, secondary, Qt::AlignLeft, true);

        if (m_cardVariant == 6) {
            const QRectF graph = row(.20, .30);
            const qreal baseline = graph.bottom();
            const QColor sun = CardInk::accent(QColor(255, 184, 101));
            divider(.50);
            if (m_weatherSunrise.isValid() && m_weatherSunrise < m_weatherSunset) {
                const auto point = [&](qreal fraction) {
                    return QPointF(graph.left() + graph.width() * fraction,
                        baseline - graph.height() * .78 * 4 * fraction * (1 - fraction));
                };
                QPainterPath arc(point(0));
                arc.quadTo(QPointF(graph.center().x(), baseline - graph.height() * 1.56), point(1));
                painter.setPen(QPen(sun, 1.65, Qt::SolidLine, Qt::RoundCap));
                painter.drawPath(arc);
                const QTime now = QTime::currentTime();
                if (now >= m_weatherSunrise && now <= m_weatherSunset) {
                    const qreal fraction = qreal(m_weatherSunrise.secsTo(now)) / m_weatherSunrise.secsTo(m_weatherSunset);
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(sun);
                    painter.drawEllipse(point(fraction), 2.7, 2.7);
                }
            }
            const qreal half = (w - unit * .06) / 2;
            for (int i = 0; i < 2; ++i) {
                const qreal x = i ? content.right() - half : content.left();
                const auto alignment = i ? Qt::AlignRight : Qt::AlignLeft;
                text(QRectF(x, row(.56, 0).y(), half, unit * .09),
                    i ? QStringLiteral("日落") : QStringLiteral("日出"), .062, secondary, alignment);
                text(QRectF(x, row(.66, 0).y(), half, unit * .125),
                    time(i ? m_weatherSunset : m_weatherSunrise), .102, ink, alignment);
            }
        } else {
            const bool tall = m_cardVariant == 3;
            const bool conditions = m_cardVariant == 4;
            text(row(.13, tall ? .26 : .18), temp, tall ? .20 : .142, ink);
            const qreal symbol = unit * (tall ? .17 : .135);
            drawWeatherIcon(painter, QRectF(content.right() - symbol, content.top() + unit * .025,
                                           symbol, symbol), m_weatherNight, m_weatherCode);
            if (conditions) {
                divider(.34);
                const std::array<QString, 4> labels{QStringLiteral("湿度"), QStringLiteral("风况"),
                    QStringLiteral("降水"), QStringLiteral("空气质量")};
                const std::array<QString, 4> values{m_weatherHumidity, m_weatherWind, m_weatherRain, m_weatherAirQuality};
                const qreal gap = unit * .075;
                const qreal leftWidth = (w - gap) * .40;
                for (int i = 0; i < int(labels.size()); ++i) {
                    const bool right = i % 2 != 0;
                    const qreal x = right ? content.left() + leftWidth + gap : content.left();
                    const qreal cell = right ? w - leftWidth - gap : leftWidth;
                    const qreal y = row(.38 + (i / 2) * .223, 0).y();
                    text(QRectF(x, y, cell, unit * .085), labels[i], .053, secondary);
                    const qreal size = i == 1 ? .062 : .076;
                    text(QRectF(x, y + unit * .087, cell, unit * .104), values[i], size, ink);
                }
            } else {
                qreal listTop = .39;
                if (tall) {
                    divider(.43);
                    constexpr int columns = 3;
                    const qreal cell = w / columns;
                    const int count = qMin<int>(columns, m_weatherHours.size());
                    if (!count)
                        text(row(.52, .24), QStringLiteral("暂无逐小时预报"), .066, secondary);
                    for (int i = 0; i < count; ++i) {
                        const auto& hour = m_weatherHours[i];
                        const qreal x = content.left() + i * cell;
                        const qreal icon = unit * .108;
                        text(QRectF(x, row(.475, 0).y(), cell, unit * .108), hour.time, .062, secondary, Qt::AlignHCenter);
                        drawWeatherIcon(painter, QRectF(x + (cell - icon) / 2, row(.61, 0).y(), icon, icon),
                                        hour.night, hour.code);
                        text(QRectF(x, row(.735, 0).y(), cell, unit * .11),
                             weatherTemperatureLabel(hour.temperature), .074, ink, Qt::AlignHCenter);
                    }
                    divider(.90);
                    listTop = .985;
                } else {
                    divider(.322);
                    text(QRectF(content.right() - w * .49, row(.353, 0).y(), w * .22, unit * .065),
                         QStringLiteral("最低"), .05, secondary, Qt::AlignRight);
                    text(QRectF(content.right() - w * .24, row(.353, 0).y(), w * .24, unit * .065),
                         QStringLiteral("最高"), .05, secondary, Qt::AlignRight);
                    listTop = .428;
                }
                const int first = !m_weatherDays.isEmpty() && m_weatherDays.first().label == QStringLiteral("今天") ? 1 : 0;
                const int limit = tall ? 5 : 4;
                const qreal height = (h - unit * listTop) / limit;
                const int count = qMin<int>(limit, m_weatherDays.size() - first);
                if (!count)
                    text(row(listTop, .16), QStringLiteral("暂无每日预报"), .065, secondary);
                for (int i = 0; i < count; ++i) {
                    const auto& day = m_weatherDays[i + first];
                    const qreal x = content.left();
                    const qreal y = row(listTop, 0).y() + i * height;
                    text(QRectF(x, y, w * .28, height), normalizedWeekdayLabel(day.label), tall ? .071 : .063, secondary);
                    const qreal icon = qMin(unit * .097, height * .70);
                    drawWeatherIcon(painter, QRectF(x + w * .31, y + (height - icon) / 2, icon, icon), day.night, day.code);
                    text(QRectF(x + w * .46, y, w * .27, height),
                         weatherTemperatureLabel(day.low), tall ? .077 : .067, secondary, Qt::AlignRight);
                    text(QRectF(x + w * .75, y, w * .25, height),
                         weatherTemperatureLabel(day.high), tall ? .078 : .068, ink, Qt::AlignRight);
                }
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
        const QRectF descriptionArea(content.left(), iconArea.bottom() + flowGap, w, descriptionHeight);
        ResponsiveLayout::drawSingleLine(painter, descriptionArea, Qt::AlignLeft | Qt::AlignVCenter,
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
        const qreal summaryWidth = w * .47;
        const qreal summaryLeft = content.right() - summaryWidth;
        const qreal iconSize = unit * .138;
        const QRectF summaryIcon(content.right() - iconSize, content.top(), iconSize, iconSize);
        drawWeatherIcon(painter, summaryIcon, m_weatherNight, m_weatherCode);
        painter.setFont(weatherFont(weatherWideConditionFontRatio(), QFont::DemiBold));
        painter.setPen(CardInk::chrome(QColor(232, 237, 245, 220)));
        const QRectF conditionText(summaryLeft, content.top(),
                                   summaryWidth - iconSize - unit * .045, iconSize);
        ResponsiveLayout::drawSingleLine(painter, conditionText, Qt::AlignRight | Qt::AlignVCenter,
            elided(description, painter.font(), conditionText.width()));

        painter.setFont(weatherFont(.078, QFont::Medium));
        painter.setPen(CardInk::chrome(QColor(219, 227, 239, 212)));
        const QString range = QStringLiteral("高 %1   低 %2").arg(
            weatherTemperatureLabel(m_weatherHigh), weatherTemperatureLabel(m_weatherLow));
        const QRectF rangeArea(summaryLeft, content.top() + h * .255, summaryWidth, h * .16);
        ResponsiveLayout::drawSingleLine(painter, rangeArea, Qt::AlignRight | Qt::AlignVCenter, range);

        const qreal stripTop = content.top() + h * .54;
        const qreal stripHeight = content.bottom() - stripTop;
        const int hourCount = qMin(weatherHourlySlots(), m_weatherHours.size());
        if (hourCount > 0) {
            const qreal divider = content.top() + h * .47;
            ResponsiveLayout::drawLine(painter, weatherMetrics,
                QPointF(content.left(), divider), QPointF(content.right(), divider),
                CardInk::chrome(QColor(255, 255, 255, 66)), .003);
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
                                          cell.top() + stripHeight * .28,
                                          icon, icon * .84),
                                hour.night, hour.code);
                painter.setFont(weatherFont(.060, QFont::DemiBold));
                painter.setPen(CardInk::chrome(QColor(235, 240, 247, 218)));
                ResponsiveLayout::drawSingleLine(painter, QRectF(cell.left(),
                                       cell.top() + stripHeight * .75,
                                       cell.width(), stripHeight * .25),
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
