#include "widgets/widgetgeometry.h"
#include "widgets/cardmetrics.h"
#include <QtMath>

using namespace CardMetrics;

namespace WidgetGeometry {
int defaultVariant(DesktopWidget::CardKind kind)
{
    switch (kind) {
    case DesktopWidget::CardKind::Battery: return 1;    // 横向状态。
    case DesktopWidget::CardKind::Weather: return 0;    // 紧凑预报。
    case DesktopWidget::CardKind::Clock: return 0;      // 浅色指针表盘。
    case DesktopWidget::CardKind::Dictionary: return 1; // 横向释义。
    case DesktopWidget::CardKind::Music: return 1;
    case DesktopWidget::CardKind::Countdown: return 0;
    case DesktopWidget::CardKind::Custom: return 1;
    case DesktopWidget::CardKind::CpuMonitor:
    case DesktopWidget::CardKind::GpuMonitor:
    case DesktopWidget::CardKind::TemperatureMonitor:
    case DesktopWidget::CardKind::NetworkMonitor:
    case DesktopWidget::CardKind::DiskMonitor:
    case DesktopWidget::CardKind::SystemResources: return 1;
    }
    return 0;
}

int variantCount(DesktopWidget::CardKind kind)
{
    if (kind == DesktopWidget::CardKind::Weather) return 7;
    return kind == DesktopWidget::CardKind::Clock ? 9
        : kind == DesktopWidget::CardKind::Music || kind == DesktopWidget::CardKind::Countdown ? 2 : 3;
}

int normalizedVariant(DesktopWidget::CardKind kind, int variant)
{
    if (variant < 0)
        return defaultVariant(kind);
    return qBound(0, variant, variantCount(kind) - 1);
}

QVector<int> sizeVariants(DesktopWidget::CardKind kind, int current, int compactDictionary)
{
    using Kind = DesktopWidget::CardKind;
    current = normalizedVariant(kind, current);
    if (kind == Kind::Clock) {
        // Clock variants also encode dial styles; resizing must stay in one family.
        if (current == 2 || current == 8) return {2, 8};
        if (current == 5 || current == 7) return {5, 7};
        return {current};
    }
    if (kind == Kind::Weather)
        return current <= 3 ? QVector<int>{0, 1, 2, 3} : QVector<int>{current};
    if (kind == Kind::Dictionary)
        return {compactDictionary == 2 ? 2 : 0, 1};
    if (kind == Kind::Music || kind == Kind::Countdown)
        return {0, 1};
    return {0, 1, 2};
}

QString sizeLabel(DesktopWidget::CardKind kind, int variant)
{
    if (kind == DesktopWidget::CardKind::Weather && variant == 3) return QStringLiteral("竖向");
    return gridRowSpan(kind, variant) > 1 ? QStringLiteral("大")
        : gridColumnSpan(kind, variant) > 1 ? QStringLiteral("中") : QStringLiteral("小");
}

int gridColumnSpan(DesktopWidget::CardKind kind, int variant)
{
    variant = normalizedVariant(kind, variant);
    if (kind == DesktopWidget::CardKind::Clock)
        return variant == 7 || variant == 8 ? 2 : 1;
    if (kind == DesktopWidget::CardKind::Battery || kind == DesktopWidget::CardKind::Weather)
        return variant == 1 || variant == 2 ? 2 : 1;
    if (kind == DesktopWidget::CardKind::Custom || DesktopWidget::isSystemMonitor(kind))
        return variant == 0 ? 1 : 2;
    return variant == 1 ? 2 : 1;
}

int gridRowSpan(DesktopWidget::CardKind kind, int variant)
{
    const int normalized = normalizedVariant(kind, variant);
    if (kind == DesktopWidget::CardKind::Clock)
        return 1;
    if (kind == DesktopWidget::CardKind::Weather && normalized == 3)
        return 2;
    return ((kind == DesktopWidget::CardKind::Battery
             || kind == DesktopWidget::CardKind::Weather || kind == DesktopWidget::CardKind::Custom
             || DesktopWidget::isSystemMonitor(kind))
            && normalized == 2) ? 2 : 1;
}

qreal displayFactor(const QRect& area)
{
    if (area.isEmpty())
        return 1.;
    const qreal shorterSide = qMin(area.width(), area.height());
    const qreal fitted = qBound(ShellAppearance::number("widget.grid.minimumScreenFactor"),
        shorterSide / ShellAppearance::number("widget.grid.referenceScreenHeight"),
        ShellAppearance::number("widget.grid.maximumScreenFactor"));
    return 1. + (fitted - 1.) * ShellAppearance::number("widget.grid.screenAdaptation");
}

int gridGapForArea(const QRect& area, qreal scale)
{
    const int minimum = qRound(ShellAppearance::number("widget.grid.minimumGap"));
    const int maximum = qRound(ShellAppearance::number("widget.grid.maximumGap"));
    return qBound(minimum, qRound(gridBaseGap() * scale * displayFactor(area)), maximum);
}

QSize gridWidgetSize(DesktopWidget::CardKind kind, int variant, int cell, int gap)
{
    const int span = gridColumnSpan(kind, variant);
    const int rows = gridRowSpan(kind, variant);
    return QSize(cell * span + gap * (span - 1),
                 cell * rows + gap * (rows - 1));
}

CustomLayout customLayout(const QSize& windowSize, qreal scale)
{
    const auto metric = [](const char* name) {
        return ShellAppearance::number((QByteArray("widget.custom.") + name).constData());
    };
    const int margin = qMax(qRound(metric("minimumMargin")), qRound(metric("margin") * scale));
    const int top = qMax(qRound(metric("minimumHeader")), qRound(metric("headerHeight") * scale));
    const qreal titleInset = metric("titleInset") * scale;
    const qreal titleTop = metric("titleTop") * scale;
    return {QRectF(titleInset, titleTop, qMax(qreal(0), windowSize.width() - titleInset * 2),
                   qMax(qreal(0), qMin(metric("titleHeight") * scale, top - titleTop))),
            QRectF(margin, top, qMax(1, windowSize.width() - margin * 2),
                   qMax(1, windowSize.height() - top - margin))};
}

DictionaryLayout dictionaryLayout(const QRectF& bounds, int variant)
{
    const auto metric = [](const char* name) {
        return ShellAppearance::number((QByteArray("widget.dictionary.") + name).constData());
    };
    const bool wide = variant == 1;
    const qreal insetX = bounds.width() * metric(wide ? "wideInsetX" : "compactInsetX");
    const qreal insetY = bounds.height() * metric("insetY");
    const qreal contentWidth = qMax(qreal(0), bounds.width() - insetX * 2);
    const qreal left = bounds.left() + insetX;
    const qreal headerWidth = wide ? contentWidth * metric("wideHeaderFraction") : contentWidth;
    const auto row = [&](qreal y, qreal height) {
        return QRectF(left, bounds.top() + bounds.height() * y, headerWidth, bounds.height() * height);
    };
    DictionaryLayout result;
    result.title = QRectF(left, bounds.top() + insetY, headerWidth, bounds.height() * metric("titleHeight"));
    result.phonetic = row(metric("phoneticTop"), metric("phoneticHeight"));
    if (wide) result.partOfSpeech = row(metric("partTop"), metric("partHeight"));
    result.footer = row(metric("footerTop"), metric("footerHeight"));
    result.refresh = result.footer;
    if (wide) {
        result.refresh.setWidth(qMin(headerWidth, bounds.width() * metric("buttonWidth")));
        const qreal bodyLeft = result.title.right() + bounds.width() * metric("columnGap");
        result.definition = QRectF(bodyLeft, bounds.top() + insetY,
            qMax(qreal(0), bounds.right() - insetX - bodyLeft), bounds.height() - insetY * 2);
    } else {
        const qreal bodyTop = bounds.top() + bounds.height() * metric("definitionTop");
        result.definition = QRectF(left, bodyTop, contentWidth,
            qMax(qreal(0), result.footer.top() - bounds.height() * metric("definitionFooterGap") - bodyTop));
    }
    return result;
}

QPoint gridOrigin(const QRect& area, int gap)
{
    // 外侧留白与相邻网格间隙保持一致。
    return area.topLeft() + QPoint(gap, gap);
}


}
