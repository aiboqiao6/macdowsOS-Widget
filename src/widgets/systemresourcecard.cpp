#include "widgets/systemresourcecard.h"

#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include "widgets/cardink.h"
#include <QApplication>
#include <QFutureWatcher>
#include <QHash>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QWidget>
#include <QtConcurrentRun>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>
#include <vector>
#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <qt_windows.h>
#include <iphlpapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#pragma comment(lib, "pdh.lib")
#endif

namespace {
using Clock = std::chrono::steady_clock;
constexpr int historySize = 30;
using SystemResourceCard::Metric;
using SystemResourceCard::Metrics;
using SystemResourceCard::metricMask;

#ifdef Q_OS_WIN
class PerformanceCounter final {
public:
    ~PerformanceCounter() { if (m_query) PdhCloseQuery(m_query); }

    template<class ReadValue>
    void read(const wchar_t* path, ReadValue accept)
    {
        if (!m_query && PdhOpenQueryW(nullptr, 0, &m_query) != ERROR_SUCCESS)
            return;
        if (!m_counter && PdhAddEnglishCounterW(m_query, path, 0, &m_counter) != ERROR_SUCCESS)
            return;
        if (PdhCollectQueryData(m_query) != ERROR_SUCCESS)
            return;

        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(m_counter, format, &bytes, &count, nullptr) != PDH_MORE_DATA)
            return;
        // Align the buffer for both the entries and the strings returned by PDH.
        m_buffer.resize((size_t(bytes) + sizeof(Item) - 1) / sizeof(Item));
        if (PdhGetFormattedCounterArrayW(m_counter, format, &bytes, &count, m_buffer.data()) != ERROR_SUCCESS)
            return;
        for (DWORD i = 0; i < count; ++i) {
            const auto& entry = m_buffer[i];
            if ((entry.FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || entry.FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                && std::isfinite(entry.FmtValue.doubleValue))
                accept(entry.szName, entry.FmtValue.doubleValue);
        }
    }

private:
    using Item = PDH_FMT_COUNTERVALUE_ITEM_W;
    static constexpr DWORD format = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;
    PDH_HQUERY m_query = nullptr;
    PDH_HCOUNTER m_counter = nullptr;
    std::vector<Item> m_buffer;
};
#else
class PerformanceCounter {};
#endif

struct ProcessorTimes {
    quint64 idle;
    quint64 kernel;
    quint64 user;
};

struct Capacity {
    quint64 used;
    quint64 total;
};

struct Traffic {
    quint64 received = 0;
    quint64 sent = 0;
};

struct Sample {
    Clock::time_point time;
    std::optional<ProcessorTimes> processor;
    std::optional<Capacity> memory, disk;
    std::optional<QHash<quint64, Traffic>> adapters;
    std::optional<qreal> gpu, temperature;
};

struct Reading {
    QList<qreal> cpuHistory;
    std::optional<Capacity> memory, disk;
    std::optional<Traffic> bytesPerSecond;
    QList<qreal> gpuHistory, temperatureHistory;
    QList<Traffic> networkHistory;
};

Sample sampleResources(Metrics metrics, PerformanceCounter* gpu, PerformanceCounter* thermal)
{
    Sample sample;
    sample.time = Clock::now();
#ifdef Q_OS_WIN
    const bool overview = metrics & metricMask(Metric::Overview);
    FILETIME idle{}, kernel{}, user{};
    if ((overview || (metrics & metricMask(Metric::Cpu))) && GetSystemTimes(&idle, &kernel, &user)) {
        const auto ticks = [](FILETIME time) {
            return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        sample.processor = ProcessorTimes{ticks(idle), ticks(kernel), ticks(user)};
    }

    MEMORYSTATUSEX memory{sizeof(memory)};
    if (overview && GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys > 0)
        sample.memory = Capacity{memory.ullTotalPhys - memory.ullAvailPhys, memory.ullTotalPhys};

    if (overview || (metrics & metricMask(Metric::Disk))) {
        wchar_t windowsDirectory[MAX_PATH]{};
        const auto length = GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
        ULARGE_INTEGER total{}, free{};
        if (length > 0 && length < MAX_PATH
            && GetDiskFreeSpaceExW(windowsDirectory, nullptr, &total, &free) && total.QuadPart > 0)
            sample.disk = Capacity{total.QuadPart - qMin(total.QuadPart, free.QuadPart), total.QuadPart};
    }

    MIB_IF_TABLE2* table = nullptr;
    if ((overview || (metrics & metricMask(Metric::Network))) && GetIfTable2(&table) == NO_ERROR) {
        sample.adapters.emplace();
        for (ULONG index = 0; index < table->NumEntries; ++index) {
            const auto& row = table->Table[index];
            if (row.OperStatus == IfOperStatusUp && row.InterfaceAndOperStatusFlags.HardwareInterface
                && row.Type != IF_TYPE_SOFTWARE_LOOPBACK && row.Type != IF_TYPE_TUNNEL)
                sample.adapters->insert(row.InterfaceLuid.Value, {row.InOctets, row.OutOctets});
        }
        FreeMibTable(table);
    }

    if (gpu) {
        QHash<QString, qreal> engines;
        gpu->read(L"\\GPU Engine(*)\\Utilization Percentage", [&](const wchar_t* instance, qreal load) {
            const QString name = QString::fromWCharArray(instance);
            const auto engine = name.indexOf(QStringLiteral("luid_"));
            if (engine >= 0 && load >= 0)
                engines[name.mid(engine)] += load;
        });
        // Sum processes on the same physical engine, then report the busiest engine.
        for (qreal load : engines)
            sample.gpu = qBound(0., qMax(sample.gpu.value_or(0.), load / 100.), 1.);
    }
    if (thermal) {
        thermal->read(L"\\Thermal Zone Information(*)\\Temperature", [&](const wchar_t*, qreal kelvin) {
            if (kelvin >= 223.15 && kelvin <= 473.15) {
                const qreal celsius = kelvin - 273.15;
                sample.temperature = sample.temperature ? qMax(*sample.temperature, celsius) : celsius;
            }
        });
    }
#endif
    return sample;
}

std::optional<qreal> processorLoad(const ProcessorTimes& before, const ProcessorTimes& after)
{
    if (after.kernel < before.kernel || after.user < before.user || after.idle < before.idle)
        return std::nullopt;
    const quint64 total = (after.kernel - before.kernel) + (after.user - before.user);
    const quint64 idle = after.idle - before.idle;
    if (!total || idle > total)
        return std::nullopt;
    return qreal(total - idle) / total;
}

Traffic trafficRate(const QHash<quint64, Traffic>& before,
                    const QHash<quint64, Traffic>& after, double seconds)
{
    Traffic delta;
    for (auto adapter = after.cbegin(); adapter != after.cend(); ++adapter) {
        const auto previous = before.constFind(adapter.key());
        if (previous == before.cend())
            continue;
        if (adapter->received >= previous->received)
            delta.received += adapter->received - previous->received;
        if (adapter->sent >= previous->sent)
            delta.sent += adapter->sent - previous->sent;
    }
    return {quint64(delta.received / seconds), quint64(delta.sent / seconds)};
}

template<class T>
void record(QList<T>& history, const std::optional<T>& value)
{
    if (!value) {
        history.clear();
        return;
    }
    if (history.size() == historySize)
        history.removeFirst();
    history.append(*value);
}

class ResourceMonitor final : public QObject {
public:
    explicit ResourceMonitor(QObject* owner) : QObject(owner)
    {
        m_timer.setInterval(2000);
        connect(&m_timer, &QTimer::timeout, this, &ResourceMonitor::requestSample);
        connect(&m_watcher, &QFutureWatcher<Sample>::finished, this, [this] {
            m_sampling = false;
            if (m_consumers.isEmpty())
                return;
            Sample fresh = m_watcher.result();
            m_reading.memory = fresh.memory;
            m_reading.disk = fresh.disk;
            m_reading.bytesPerSecond.reset();
            const double seconds = std::chrono::duration<double>(fresh.time - m_previous.time).count();
            std::optional<qreal> cpu;
            if (seconds > 0.25 && seconds < 8.) {
                if (m_previous.processor && fresh.processor)
                    cpu = processorLoad(*m_previous.processor, *fresh.processor);
                if (m_previous.adapters && fresh.adapters)
                    m_reading.bytesPerSecond = trafficRate(*m_previous.adapters, *fresh.adapters, seconds);
            }
            record(m_reading.cpuHistory, cpu);
            if (m_gpu)
                record(m_reading.gpuHistory, fresh.gpu);
            if (m_thermal)
                record(m_reading.temperatureHistory, fresh.temperature);
            record(m_reading.networkHistory, m_reading.bytesPerSecond);
            m_previous = std::move(fresh);
            for (QWidget* consumer : m_consumers.keys())
                consumer->update();
        });
    }

    void watch(QWidget* consumer, Metrics metrics)
    {
        if (m_consumers.value(consumer).metrics == metrics)
            return;
        if (!metrics) {
            disconnect(m_consumers.take(consumer).connection);
        } else if (auto it = m_consumers.find(consumer); it != m_consumers.end()) {
            it->metrics = metrics;
        } else {
            m_consumers.insert(consumer, {metrics, connect(consumer, &QObject::destroyed, this,
                [this, consumer] { watch(consumer, 0); })});
        }

        m_metrics = 0;
        for (const auto& item : std::as_const(m_consumers))
            m_metrics |= item.metrics;
        updateCounter(m_gpu, Metric::Gpu, m_reading.gpuHistory);
        updateCounter(m_thermal, Metric::Temperature, m_reading.temperatureHistory);
        if (!m_metrics) {
            m_timer.stop();
            m_previous = {};
            m_reading = {};
        } else if (!m_timer.isActive()) {
            m_timer.start();
            requestSample();
        }
    }

    const Reading& reading() const { return m_reading; }

private:
    void updateCounter(std::shared_ptr<PerformanceCounter>& counter, Metric metric, QList<qreal>& history)
    {
        if (m_metrics & metricMask(metric)) {
            if (!counter)
                counter = std::make_shared<PerformanceCounter>();
        } else {
            counter.reset();
            history.clear();
        }
    }

    void requestSample()
    {
        if (m_sampling)
            return;
        m_sampling = true;
        m_watcher.setFuture(QtConcurrent::run([metrics = m_metrics, gpu = m_gpu, thermal = m_thermal] {
            return sampleResources(metrics, gpu.get(), thermal.get());
        }));
    }

    struct Consumer {
        Metrics metrics = 0;
        QMetaObject::Connection connection;
    };
    QHash<QWidget*, Consumer> m_consumers;
    Metrics m_metrics = 0;
    std::shared_ptr<PerformanceCounter> m_gpu, m_thermal;
    QTimer m_timer;
    QFutureWatcher<Sample> m_watcher;
    bool m_sampling = false;
    Sample m_previous;
    Reading m_reading;
};

ResourceMonitor& monitor()
{
    static auto* sampler = new ResourceMonitor(qApp);
    return *sampler;
}

const Reading& example()
{
    static const Reading reading{
        {.18, .20, .31, .28, .24, .47, .59, .43, .30, .26, .27, .35, .42, .36, .28,
         .35, .57, .49, .32, .25, .29, .39, .63, .66, .43, .37, .31, .38, .34, .32},
        Capacity{16492674416, 34359738368}, Capacity{316753838080, 512000000000},
        Traffic{1536000, 184320},
        {.12, .21, .35, .19, .24, .56, .51, .73, .61, .46, .39, .42},
        {47, 48, 48, 50, 51, 53, 54, 56, 56, 55, 53, 52},
        {{320000, 50000}, {630000, 91000}, {1210000, 148000}, {810000, 310000},
         {2800000, 590000}, {2400000, 240000}, {1200000, 112000}, {1536000, 184320}}
    };
    return reading;
}

enum OverviewMetric { Processor, Memory, Disk, Network, Graphics, Thermal };

void paintMetricIcon(QPainter& painter, const QRectF& bounds, OverviewMetric metric, const QColor& ink)
{
    const ResponsiveLayout::Metrics m(bounds);
    painter.save();
    painter.setPen(QPen(ink, m.stroke(painter, .09), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (metric == Processor) {
        painter.drawRoundedRect(m.rect(.26, .26, .48, .48), m.size(.09), m.size(.09));
        painter.drawRoundedRect(m.rect(.41, .41, .18, .18), m.size(.025), m.size(.025));
        for (qreal position : {.36, .64}) {
            painter.drawLine(m.point(position, .10), m.point(position, .26));
            painter.drawLine(m.point(position, .74), m.point(position, .90));
            painter.drawLine(m.point(.10, position), m.point(.26, position));
            painter.drawLine(m.point(.74, position), m.point(.90, position));
        }
    } else if (metric == Graphics) {
        painter.drawRoundedRect(m.rect(.08, .22, .84, .53), m.size(.08), m.size(.08));
        painter.drawEllipse(m.rect(.24, .35, .26, .26));
        painter.drawLine(m.point(.63, .40), m.point(.80, .40));
        painter.drawLine(m.point(.63, .57), m.point(.80, .57));
        painter.drawLine(m.point(.27, .75), m.point(.69, .75));
    } else if (metric == Thermal) {
        QPainterPath outline;
        outline.moveTo(m.point(.42, .59));
        outline.lineTo(m.point(.42, .22));
        outline.quadTo(m.point(.50, .08), m.point(.58, .22));
        outline.lineTo(m.point(.58, .59));
        outline.cubicTo(m.point(.84, .82), m.point(.16, .99), m.point(.42, .59));
        painter.drawPath(outline);
        painter.drawLine(m.point(.50, .40), m.point(.50, .75));
    } else if (metric == Memory) {
        painter.drawRoundedRect(m.rect(.10, .24, .80, .48), m.size(.08), m.size(.08));
        for (qreal position : {.32, .50, .68}) {
            painter.drawLine(m.point(position, .43), m.point(position, .53));
            painter.drawLine(m.point(position, .72), m.point(position, .86));
        }
    } else if (metric == Disk) {
        painter.drawRoundedRect(m.rect(.16, .23, .68, .54), m.size(.10), m.size(.10));
        painter.drawLine(m.point(.16, .55), m.point(.84, .55));
        painter.drawPoint(m.point(.66, .66));
    } else {
        painter.drawPolyline(QPolygonF{m.point(.14, .43), m.point(.33, .24), m.point(.52, .43)});
        painter.drawLine(m.point(.33, .24), m.point(.33, .77));
        painter.drawPolyline(QPolygonF{m.point(.48, .57), m.point(.67, .76), m.point(.86, .57)});
        painter.drawLine(m.point(.67, .23), m.point(.67, .76));
    }
    painter.restore();
}

QString percent(qreal fraction)
{
    return QStringLiteral("%1%").arg(qRound(100 * fraction));
}

qreal fraction(const Capacity& capacity)
{
    return qreal(capacity.used) / capacity.total;
}

QString speed(quint64 bytesPerSecond)
{
    return QLocale::system().formattedDataSize(qint64(bytesPerSecond), 1) + QStringLiteral("/s");
}

QString volume(quint64 bytes)
{
    return QLocale::system().formattedDataSize(qint64(bytes), 1);
}

void paintText(QPainter& painter, const QRectF& rect, const QString& value, int pixels,
               const QColor& color, QFont::Weight weight = QFont::Normal,
               Qt::Alignment alignment = Qt::AlignLeft)
{
    QFont font(AppFonts::family());
    font.setPixelSize(pixels);
    font.setWeight(weight);
    AppFonts::applySmoothing(font);
    painter.setFont(font);
    painter.setPen(color);
    ResponsiveLayout::drawSingleLine(painter, rect, alignment | Qt::AlignVCenter,
        QFontMetrics(font).elidedText(value, Qt::ElideRight, qMax(0, qFloor(rect.width()))));
}

template<class T, class ScaleValue>
void paintHistory(QPainter& painter, const QRectF& chart, const QList<T>& history,
                  const QColor& ink, ScaleValue scaleValue)
{
    if (history.isEmpty())
        return;
    QPainterPath trend;
    for (qsizetype i = 0; i < history.size(); ++i) {
        const qreal x = chart.right() - (history.size() - 1 - i) * chart.width() / (historySize - 1);
        const qreal level = qBound(0., scaleValue(history[i]), 1.);
        const QPointF point(x, chart.bottom() - level * chart.height());
        if (i == 0)
            trend.moveTo(point);
        else
            trend.lineTo(point);
    }
    painter.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(trend);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    painter.drawEllipse(trend.currentPosition(), 2., 2.);
}
}

void SystemResourceCard::watch(QWidget* consumer, Metrics metrics)
{
    monitor().watch(consumer, metrics);
}

void SystemResourceCard::paintPulse(QPainter& painter, const QRectF& bounds)
{
    const ResponsiveLayout::Metrics m(bounds);
    painter.drawPolyline(QPolygonF{m.point(.15, .53), m.point(.32, .53), m.point(.43, .30),
        m.point(.56, .72), m.point(.67, .46), m.point(.85, .46)});
}

QString SystemResourceCard::styleName(int style)
{
    static const std::array<QString, styleCount> names{
        QStringLiteral("脉冲"), QStringLiteral("频谱"), QStringLiteral("极简")
    };
    return names[qBound(0, style, styleCount - 1)];
}

SystemResourceCard::StyleWeights SystemResourceCard::styleWeights(int style)
{
    StyleWeights weights{};
    weights[qBound(0, style, styleCount - 1)] = 1.;
    return weights;
}

void SystemResourceCard::paint(QPainter& painter, const QRectF& bounds, int variant, bool preview,
                               const StyleWeights& styles)
{
    const Reading& data = preview ? example() : monitor().reading();
    const bool wide = variant == 1;
    const bool large = variant == 2;
    const QColor primary = CardInk::chrome(QColor(248, 251, 254, 248));
    const QColor secondary = CardInk::chrome(QColor(222, 232, 241, 192));
    const QColor track = CardInk::chrome(QColor(232, 240, 250, 42));
    static const std::array<std::array<QRgb, 4>, styleCount> palettes{{
        {qRgb(58, 224, 187), qRgb(162, 145, 255), qRgb(255, 179, 97), qRgb(100, 190, 255)},
        {qRgb(246, 139, 221), qRgb(113, 180, 255), qRgb(244, 220, 98), qRgb(113, 219, 157)},
        {qRgb(230, 238, 246), qRgb(230, 238, 246), qRgb(230, 238, 246), qRgb(230, 238, 246)}
    }};
    std::array<QColor, 4> accents;
    for (size_t metric = 0; metric < accents.size(); ++metric) {
        qreal red = 0, green = 0, blue = 0;
        for (int style = 0; style < styleCount; ++style) {
            const auto color = CardInk::accent(QColor(palettes[style][metric]));
            red += styles[style] * color.redF();
            green += styles[style] * color.greenF();
            blue += styles[style] * color.blueF();
        }
        accents[metric] = QColor::fromRgbF(qBound(0., red, 1.), qBound(0., green, 1.), qBound(0., blue, 1.));
    }
    const qreal barWeight = styles[1];
    const qreal minimalWeight = styles[2];
    const std::array<QString, 4> labels{QStringLiteral("CPU"), QStringLiteral("内存"),
        QStringLiteral("系统盘"), QStringLiteral("网络")};
    const QString unavailable = QStringLiteral("—");
    const auto capacityPercent = [&](const std::optional<Capacity>& capacity) {
        return capacity ? percent(fraction(*capacity)) : unavailable;
    };
    const auto capacityDetail = [&](const std::optional<Capacity>& capacity) {
        return capacity ? QStringLiteral("%1 / %2").arg(volume(capacity->used), volume(capacity->total))
                        : unavailable;
    };
    const auto networkValue = [&](bool download) {
        return data.bytesPerSecond ? speed(download ? data.bytesPerSecond->received : data.bytesPerSecond->sent)
                                   : unavailable;
    };
    const QString cpuValue = data.cpuHistory.isEmpty() ? unavailable : percent(data.cpuHistory.last());

    const auto text = [&](const QRectF& rect, const QString& value, int pixels, const QColor& color,
                          QFont::Weight weight = QFont::Normal, Qt::Alignment alignment = Qt::AlignLeft) {
        paintText(painter, rect, value, pixels, color, weight, alignment);
    };
    const auto fill = [&](const QRectF& rect, qreal radius, const QColor& color) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(rect, radius, radius);
    };
    const auto label = [&](OverviewMetric metric, const QPointF& topLeft, qreal width) {
        paintMetricIcon(painter, QRectF(topLeft + QPointF(0, 2), QSizeF(15, 15)), metric, accents[metric]);
        text(QRectF(topLeft + QPointF(20, 0), QSizeF(width - 20, 19)), labels[metric], 11, secondary);
    };
    const auto drawTrend = [&](const QRectF& chart) {
        painter.save();
        const qreal baseOpacity = painter.opacity();
        painter.setOpacity(baseOpacity * (1. - minimalWeight));
        painter.setPen(QPen(track, 1));
        for (qreal level : {0., .5, 1.})
            painter.drawLine(chart.bottomLeft() - QPointF(0, level * chart.height()),
                             chart.bottomRight() - QPointF(0, level * chart.height()));
        if (data.cpuHistory.isEmpty()) {
            painter.restore();
            return;
        }
        const qreal step = chart.width() / (historySize - 1);
        const qreal first = chart.right() - step * (data.cpuHistory.size() - 1);
        if (barWeight > 0.) {
            painter.setOpacity(baseOpacity * barWeight);
            const qreal barWidth = step * .62;
            for (qsizetype i = 0; i < data.cpuHistory.size(); ++i) {
                const qreal height = qMax(1., data.cpuHistory[i] * chart.height());
                fill(QRectF(first + i * step - barWidth / 2, chart.bottom() - height, barWidth, height),
                     barWidth / 2, accents[Processor]);
            }
        }
        painter.setOpacity(baseOpacity * (1. - barWeight));
        QPainterPath trend;
        for (qsizetype i = 0; i < data.cpuHistory.size(); ++i) {
            const QPointF point(first + i * step, chart.bottom() - data.cpuHistory[i] * chart.height());
            if (i == 0) trend.moveTo(point);
            else trend.lineTo(point);
        }
        QPainterPath area = trend;
        area.lineTo(chart.bottomRight());
        area.lineTo(first, chart.bottom());
        area.closeSubpath();
        QColor tint = accents[Processor];
        tint.setAlpha(qRound(52 * (1. - minimalWeight)));
        QLinearGradient gradient(chart.topLeft(), chart.bottomLeft());
        gradient.setColorAt(0, tint);
        tint.setAlpha(0);
        gradient.setColorAt(1, tint);
        painter.fillPath(area, gradient);
        painter.setPen(QPen(accents[Processor], 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(trend);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accents[Processor]);
        painter.drawEllipse(trend.currentPosition(), 2., 2.);
        painter.restore();
    };

    painter.save();
    const QRectF content = bounds.adjusted(14, 12, -14, -12);
    const QRectF pulse(content.topLeft(), QSizeF(23, 23));
    QColor iconFill = accents[Processor];
    iconFill.setAlpha(qRound(38 * (1. - minimalWeight)));
    fill(pulse, 7, iconFill);
    painter.setPen(QPen(accents[Processor], 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    paintPulse(painter, pulse);
    text(QRectF(pulse.right() + 7, pulse.top(), content.width() - 30, pulse.height()),
         QStringLiteral("系统监视"), 13, primary, QFont::DemiBold);

    if (!wide && !large) {
        const std::array<QString, 4> values{cpuValue, capacityPercent(data.memory),
            capacityPercent(data.disk), networkValue(true)};
        const qreal rowHeight = (content.height() - 32) / 4;
        for (int metric = Processor; metric <= Network; ++metric) {
            const qreal y = pulse.bottom() + 8 + metric * rowHeight;
            label(OverviewMetric(metric), QPointF(content.left(), y), 66);
            if (minimalWeight < 1. && metric <= Disk) {
                const std::array<std::optional<qreal>, 3> levels{
                    data.cpuHistory.isEmpty() ? std::nullopt : std::optional<qreal>(data.cpuHistory.last()),
                    data.memory ? std::optional<qreal>(fraction(*data.memory)) : std::nullopt,
                    data.disk ? std::optional<qreal>(fraction(*data.disk)) : std::nullopt
                };
                if (levels[metric]) {
                    QColor emphasis = accents[metric];
                    emphasis.setAlphaF((.18 + barWeight * .50) * (1. - minimalWeight));
                    fill(QRectF(content.left() + 64, y + 14, 26 * *levels[metric], 2), 1, emphasis);
                }
            }
            text(QRectF(content.left() + 56, y, content.width() - 56, 19),
                 metric == Network && data.bytesPerSecond ? QStringLiteral("↓ %1").arg(values[metric])
                                                          : values[metric],
                 11, primary, QFont::DemiBold, Qt::AlignRight);
        }
    } else if (wide) {
        const qreal width = (content.width() - 18) / 2;
        const qreal top = pulse.bottom() + 10;
        const qreal right = content.left() + width + 18;
        label(Processor, QPointF(content.left(), top), width);
        text(QRectF(content.left(), top + 16, width, 29), cpuValue, 25, primary, QFont::DemiBold);
        drawTrend(QRectF(content.left() + 2, top + 51, width - 4, qMax(6., content.bottom() - top - 53)));
        for (OverviewMetric metric : {Memory, Disk, Network}) {
            const qreal y = top + (metric - 1) * 25;
            label(metric, QPointF(right, y), 66);
            const QString value = metric == Memory ? capacityPercent(data.memory)
                : metric == Disk ? capacityPercent(data.disk) : QStringLiteral("↓ %1").arg(networkValue(true));
            text(QRectF(right + 56, y, width - 56, 19), value, 11, primary, QFont::DemiBold, Qt::AlignRight);
        }
        text(QRectF(right + 44, top + 68, width - 44, 19),
             QStringLiteral("↑ %1").arg(networkValue(false)), 10, secondary, QFont::Normal, Qt::AlignRight);
    } else {
        const qreal gap = 9;
        const qreal top = pulse.bottom() + 10;
        const qreal width = (content.width() - gap) / 2;
        const qreal height = (content.bottom() - top - gap) / 2;
        for (int metric = Processor; metric <= Network; ++metric) {
            const QRectF panel(content.left() + (metric % 2) * (width + gap),
                               top + (metric / 2) * (height + gap), width, height);
            QColor tint = accents[metric];
            tint.setAlpha(qRound(22 * (1. - minimalWeight)));
            fill(panel, 12, tint);
            const QRectF inset = panel.adjusted(10, 8, -10, -8);
            label(OverviewMetric(metric), inset.topLeft(), inset.width());
            const auto metricText = [&](qreal y, const QString& value, int pixels, const QColor& ink,
                                        QFont::Weight weight = QFont::Normal) {
                text(QRectF(inset.left(), inset.top() + y, inset.width(), pixels + 7),
                     value, pixels, ink, weight);
            };
            if (metric == Processor) {
                metricText(22, cpuValue, 25, primary, QFont::DemiBold);
                drawTrend(QRectF(inset.left() + 2, inset.top() + 61, inset.width() - 4,
                            qMax(6., inset.height() - 65)));
            } else if (metric == Network) {
                metricText(24, QStringLiteral("↓ %1").arg(networkValue(true)), 14, primary, QFont::DemiBold);
                metricText(52, QStringLiteral("↑ %1").arg(networkValue(false)), 14, primary, QFont::DemiBold);
            } else {
                const auto& capacity = metric == Memory ? data.memory : data.disk;
                metricText(22, capacityPercent(capacity), 25, primary, QFont::DemiBold);
                metricText(58, capacityDetail(capacity), 10, secondary);
                const QRectF bar(inset.left(), inset.bottom() - 9, inset.width(), 4);
                fill(bar, 2, track);
                if (capacity && capacity->used)
                    fill(QRectF(bar.topLeft(), QSizeF(bar.width() * fraction(*capacity), bar.height())),
                         2, accents[metric]);
            }
        }
    }
    painter.restore();
}

QString SystemResourceCard::metricName(Metric metric)
{
    switch (metric) {
    case Metric::Overview: return QStringLiteral("系统监视");
    case Metric::Cpu: return QStringLiteral("CPU");
    case Metric::Gpu: return QStringLiteral("GPU");
    case Metric::Temperature: return QStringLiteral("温度");
    case Metric::Network: return QStringLiteral("网络");
    case Metric::Disk: return QStringLiteral("磁盘");
    }
    return {};
}

QString SystemResourceCard::metricDescription(Metric metric)
{
    switch (metric) {
    case Metric::Overview: return QStringLiteral("CPU、内存、系统盘和网络");
    case Metric::Cpu: return QStringLiteral("处理器使用率与趋势");
    case Metric::Gpu: return QStringLiteral("最繁忙的 GPU 引擎使用率与趋势");
    case Metric::Temperature: return QStringLiteral("Windows 热区最高温度与趋势");
    case Metric::Network: return QStringLiteral("实时下载与上传速率");
    case Metric::Disk: return QStringLiteral("Windows 系统盘的已用与可用空间");
    }
    return {};
}

void SystemResourceCard::paintMetric(QPainter& painter, const QRectF& bounds, int variant,
                                     bool preview, Metric metric)
{
    const auto& data = preview ? example() : monitor().reading();
    const bool compact = variant == 0;
    const bool wide = variant == 1;
    const bool large = variant == 2;
    const QRectF content = bounds.adjusted(14, 13, -14, -13);
    const QColor primary = CardInk::chrome(QColor(248, 251, 254, 248));
    const QColor secondary = CardInk::chrome(QColor(222, 232, 241, 192));
    const QColor track = CardInk::chrome(QColor(232, 240, 250, 42));

    struct Appearance {
        OverviewMetric icon;
        QRgb color;
    };
    static constexpr std::array<Appearance, 5> appearances{{
        {Processor, qRgb(58, 224, 187)}, {Graphics, qRgb(162, 145, 255)},
        {Thermal, qRgb(255, 156, 112)}, {Network, qRgb(100, 190, 255)},
        {Disk, qRgb(255, 193, 102)}
    }};
    const auto& appearance = appearances[unsigned(metric) - 1];
    const QColor accent = CardInk::accent(QColor(appearance.color));
    const QColor uploadInk = CardInk::accent(QColor(175, 155, 255));
    const QString unavailable = QStringLiteral("—");
    const auto text = [&](qreal x, qreal y, qreal width, const QString& value, int pixels, const QColor& color,
                          QFont::Weight weight = QFont::Normal) {
        paintText(painter, QRectF(x, y, width, pixels + 9), value, pixels, color, weight);
    };
    const auto fill = [&](const QRectF& rect, qreal radius, QColor color) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(rect, radius, radius);
    };

    painter.save();
    QColor badge = accent;
    badge.setAlpha(40);
    const QRectF icon(content.topLeft(), QSizeF(24, 24));
    fill(icon, 7, badge);
    paintMetricIcon(painter, icon.adjusted(4, 4, -4, -4), appearance.icon, accent);
    text(icon.right() + 7, icon.top(), content.width() - 31, metricName(metric), 15, primary, QFont::DemiBold);

    const qreal x = content.left();
    const qreal top = icon.bottom() + (large ? 16 : 8);
    const qreal valueWidth = wide ? content.width() * .48 : content.width();
    QRectF chart;
    if (wide)
        chart = QRectF(x + valueWidth + 13, top + 14, content.width() - valueWidth - 16, content.bottom() - top - 18);
    else
        chart = QRectF(x + 3, top + (large ? 104 : 70), content.width() - 6,
                       qMax(10., content.bottom() - top - (large ? 132 : 73)));

    if (metric == Metric::Disk) {
        const QString used = data.disk ? volume(data.disk->used) : unavailable;
        const QString free = data.disk ? volume(data.disk->total - data.disk->used) : unavailable;
        const QString total = data.disk ? volume(data.disk->total) : unavailable;
        text(x, top, valueWidth, data.disk ? percent(fraction(*data.disk)) : unavailable,
             large ? 48 : 33, primary, QFont::DemiBold);
        text(x, top + (large ? 61 : 43), valueWidth, QStringLiteral("系统盘 · 已用"), 12, secondary);
        if (compact) {
            text(x, top + 62, valueWidth, QStringLiteral("可用  %1").arg(free), 11, secondary);
        } else {
            const qreal detailX = wide ? chart.left() : x;
            const qreal detailY = wide ? top + 1 : top + 126;
            const qreal detailWidth = wide ? chart.width() : content.width();
            text(detailX, detailY, detailWidth, QStringLiteral("已用  %1 / %2").arg(used, total), 12, primary);
            text(detailX, detailY + 22, detailWidth, QStringLiteral("可用  %1").arg(free), 12, secondary);
        }
        const QRectF bar(x, content.bottom() - (large ? 38 : 9), content.width(), large ? 12 : 5);
        fill(bar, bar.height() / 2, track);
        if (data.disk && data.disk->used)
            fill(QRectF(bar.topLeft(), QSizeF(bar.width() * fraction(*data.disk), bar.height())),
                 bar.height() / 2, accent);
    } else if (metric == Metric::Network) {
        const auto value = [&](bool upload) {
            return data.bytesPerSecond
                ? speed(upload ? data.bytesPerSecond->sent : data.bytesPerSecond->received) : unavailable;
        };
        const int pixels = large ? 25 : 15;
        text(x, top, valueWidth, QStringLiteral("↓ %1").arg(value(false)), pixels, accent, QFont::DemiBold);
        text(x, top + (large ? 39 : 29), valueWidth, QStringLiteral("↑ %1").arg(value(true)),
             pixels, uploadInk, QFont::DemiBold);
        if (!compact) {
            quint64 peak = 1;
            for (const auto& rates : data.networkHistory)
                peak = qMax(peak, qMax(rates.received, rates.sent));
            painter.setPen(track);
            painter.drawLine(chart.bottomLeft(), chart.bottomRight());
            paintHistory(painter, chart, data.networkHistory, accent,
                [peak](const Traffic& rates) { return qreal(rates.received) / peak; });
            paintHistory(painter, chart, data.networkHistory, uploadInk,
                [peak](const Traffic& rates) { return qreal(rates.sent) / peak; });
            if (large && data.bytesPerSecond)
                text(chart.left(), chart.bottom() + 5, chart.width(),
                     QStringLiteral("最近采样 · 峰值 %1").arg(speed(peak)), 11, secondary);
        } else {
            text(x, top + 62, valueWidth, QStringLiteral("下载 / 上传"), 11, secondary);
        }
    } else {
        const bool temperature = metric == Metric::Temperature;
        const auto& history = temperature ? data.temperatureHistory
            : metric == Metric::Gpu ? data.gpuHistory : data.cpuHistory;
        const QString value = history.isEmpty() ? unavailable : temperature
            ? QStringLiteral("%1 °C").arg(qRound(history.last())) : percent(history.last());
        const QString caption = temperature ? QStringLiteral("最高热区温度") : metric == Metric::Gpu
            ? QStringLiteral("最繁忙 GPU 引擎") : QStringLiteral("处理器使用率");
        text(x, top, valueWidth, value, large ? 48 : 33, primary, QFont::DemiBold);
        text(x, top + (large ? 61 : 43), valueWidth,
             history.isEmpty() ? QStringLiteral("暂无读数") : caption, 12, secondary);
        painter.setPen(track);
        painter.drawLine(chart.bottomLeft(), chart.bottomRight());
        paintHistory(painter, chart, history, accent,
            [temperature](qreal sample) { return temperature ? sample / 120. : sample; });
        if (large && !history.isEmpty())
            text(chart.left(), chart.bottom() + 5, chart.width(), QStringLiteral("最近采样"), 11, secondary);
    }
    painter.restore();
}
