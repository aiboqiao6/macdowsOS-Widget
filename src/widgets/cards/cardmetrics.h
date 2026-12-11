#pragma once
#include <QtGlobal>
#include "app/appsettings.h"
#include "shell/shellappearance.h"

// Logical geometry is read lazily from the one immutable theme snapshot.
namespace CardMetrics {
inline qreal userScale(qreal preference) { return qBound<qreal>(0.40, preference, 2.0); }
inline qreal desktopSizeFactor() { return ShellAppearance::number("widget.desktopSizeFactor"); }
inline qreal desktopScale(qreal preference) { return userScale(preference) * desktopSizeFactor(); }
inline int gridBaseCell() { return qRound(ShellAppearance::number("widget.grid.cell")); }
inline int batteryListRows() { return qRound(ShellAppearance::number("widget.battery.listRows")); }
inline int weatherHourlySlots() { return qRound(ShellAppearance::number("widget.weather.hourlySlots")); }
inline int weatherDailySlots() { return qRound(ShellAppearance::number("widget.weather.dailySlots")); }
inline qreal weatherSummaryDividerRatio() { return ShellAppearance::number("widget.weather.summaryDividerRatio"); }
inline qreal weatherDailyDividerRatio() { return ShellAppearance::number("widget.weather.dailyDividerRatio"); }
inline qreal weatherHourlyTopRatio() { return ShellAppearance::number("widget.weather.hourlyTopRatio"); }
inline qreal weatherHourlyIconOffsetRatio() { return ShellAppearance::number("widget.weather.hourlyIconOffsetRatio"); }
inline qreal weatherHourlyTemperatureOffsetRatio() { return ShellAppearance::number("widget.weather.hourlyTemperatureOffsetRatio"); }
inline qreal weatherLargeLocationFontRatio() { return ShellAppearance::number("widget.weather.largeLocationFontRatio"); }
inline qreal weatherLargeTemperatureFontRatio() { return ShellAppearance::number("widget.weather.largeTemperatureFontRatio"); }
inline qreal weatherCompactConditionFontRatio() { return ShellAppearance::number("widget.weather.compactConditionFontRatio"); }
inline qreal weatherWideConditionFontRatio() { return ShellAppearance::number("widget.weather.wideConditionFontRatio"); }
inline qreal weatherLargeConditionFontRatio() { return ShellAppearance::number("widget.weather.largeConditionFontRatio"); }
inline qreal weatherConditionGapRatio() { return ShellAppearance::number("widget.weather.conditionGapRatio"); }
inline qreal weatherLargeRangeFontRatio() { return ShellAppearance::number("widget.weather.largeRangeFontRatio"); }
inline qreal weatherLargeHourlyFontRatio() { return ShellAppearance::number("widget.weather.largeHourlyFontRatio"); }
inline qreal weatherLargeDailyLabelFontRatio() { return ShellAppearance::number("widget.weather.largeDailyLabelFontRatio"); }
inline qreal weatherLargeDailyTemperatureFontRatio() { return ShellAppearance::number("widget.weather.largeDailyTemperatureFontRatio"); }
inline qreal clockCardInsetRatio() { return ShellAppearance::number("widget.clock.cardInsetRatio"); }
inline qreal clockFaceInsetRatio() { return ShellAppearance::number("widget.clock.faceInsetRatio"); }
inline qreal clockDialInsetRatio() { return ShellAppearance::number("widget.clock.dialInsetRatio"); }
inline qreal clockDialRadiusRatio() { return ShellAppearance::number("widget.clock.dialRadiusRatio"); }
inline qreal clockCityLabelHeightRatio() { return ShellAppearance::number("widget.clock.cityLabelHeightRatio"); }
inline qreal clockCityLabelGapRatio() { return ShellAppearance::number("widget.clock.cityLabelGapRatio"); }
inline qreal gridBaseGap() { return ShellAppearance::number("widget.grid.gap"); }
inline int maxConnectedDevices() { return batteryListRows() - 1; }
}
