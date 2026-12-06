#pragma once

#include <QtGlobal>
#include <array>

class QPainter;
class QRectF;
class QString;
class QWidget;

namespace SystemResourceCard {
enum class Metric { Overview, Cpu, Gpu, Temperature, Network, Disk };
using Metrics = unsigned;
constexpr Metrics metricMask(Metric metric) { return 1u << unsigned(metric); }

QString metricName(Metric metric);
QString metricDescription(Metric metric);
void watch(QWidget* consumer, Metrics metrics);
void paintMetric(QPainter& painter, const QRectF& bounds, int variant, bool preview, Metric metric);
constexpr int styleCount = 3;
using StyleWeights = std::array<qreal, styleCount>;
QString styleName(int style);
StyleWeights styleWeights(int style);
void paint(QPainter& painter, const QRectF& bounds, int variant, bool preview, const StyleWeights& styles);
void paintPulse(QPainter& painter, const QRectF& bounds);
}
