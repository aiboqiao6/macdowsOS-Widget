#include "desktopwidget.h"
#include "widgetgeometry.h"
#include "widgets/cards/cardmetrics.h"
#include "app/appsettings.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QtMath>

using namespace CardMetrics;
using namespace WidgetGeometry;

QString DesktopWidget::kindName(CardKind kind)
{
    switch (kind) {
    case CardKind::Battery: return QStringLiteral("battery");
    case CardKind::Weather: return QStringLiteral("weather");
    case CardKind::Clock: return QStringLiteral("clock");
    case CardKind::Dictionary: return QStringLiteral("dictionary");
    case CardKind::Music: return QStringLiteral("music");
    case CardKind::Countdown: return QStringLiteral("countdown");
    case CardKind::Custom: return QStringLiteral("custom");
    case CardKind::SystemResources: return QStringLiteral("systemResources");
    case CardKind::CpuMonitor: return QStringLiteral("cpuMonitor");
    case CardKind::GpuMonitor: return QStringLiteral("gpuMonitor");
    case CardKind::TemperatureMonitor: return QStringLiteral("temperatureMonitor");
    case CardKind::NetworkMonitor: return QStringLiteral("networkMonitor");
    case CardKind::DiskMonitor: return QStringLiteral("diskMonitor");
    }
    return QStringLiteral("battery");
}

DesktopWidget::CardKind DesktopWidget::kindFromName(const QString& value)
{
    if (value == QStringLiteral("weather")) return CardKind::Weather;
    if (value == QStringLiteral("clock")) return CardKind::Clock;
    if (value == QStringLiteral("dictionary")) return CardKind::Dictionary;
    if (value == QStringLiteral("music")) return CardKind::Music;
    if (value == QStringLiteral("countdown")) return CardKind::Countdown;
    if (value == QStringLiteral("custom")) return CardKind::Custom;
    if (value == QStringLiteral("systemResources")) return CardKind::SystemResources;
    if (value == QStringLiteral("cpuMonitor")) return CardKind::CpuMonitor;
    if (value == QStringLiteral("gpuMonitor")) return CardKind::GpuMonitor;
    if (value == QStringLiteral("temperatureMonitor")) return CardKind::TemperatureMonitor;
    if (value == QStringLiteral("networkMonitor")) return CardKind::NetworkMonitor;
    if (value == QStringLiteral("diskMonitor")) return CardKind::DiskMonitor;
    return CardKind::Battery;
}

QString DesktopWidget::configurationPath()
{
    const QString path = AppSettings::filePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    return path;
}

void DesktopWidget::saveConfiguration() const
{
    saveAllConfigurations();
}

void DesktopWidget::saveAllConfigurations()
{
    QJsonArray widgets;
    for (DesktopWidget* widget : s_instances) {
        if (!widget)
            continue;
        QJsonObject item;
        item.insert(QStringLiteral("id"), widget->m_instanceId);
        item.insert(QStringLiteral("type"), kindName(widget->m_cardKind));
        item.insert(QStringLiteral("variant"), widget->m_cardVariant);
        if (widget->m_instanceScalePercent)
            item.insert(QStringLiteral("scalePercent"), widget->m_instanceScalePercent);
        item.insert(QStringLiteral("x"), widget->x());
        item.insert(QStringLiteral("y"), widget->y());
        item.insert(QStringLiteral("visible"), widget->wantsVisible());
        if (widget->m_cardKind == CardKind::Custom) {
            item.insert(QStringLiteral("custom"), widget->m_custom.toJson());
            if (widget->m_customSizeOverride)
                item.insert(QStringLiteral("sizeOverride"), widget->m_cardVariant);
        }
        if (widget->m_cardKind == CardKind::SystemResources)
            item.insert(QStringLiteral("resourceStyle"), widget->resourceStyle());
        if (widget->m_cardKind == CardKind::Dictionary)
            item.insert(QStringLiteral("compactVariant"), widget->m_dictionaryCompactVariant);
        if (widget->m_cardKind == CardKind::Countdown) {
            QJsonObject event;
            event.insert(QStringLiteral("title"), widget->m_countdown.title);
            event.insert(QStringLiteral("date"), widget->m_countdown.date.toString(Qt::ISODate));
            event.insert(QStringLiteral("annual"), widget->m_countdown.annual);
            item.insert(QStringLiteral("countdown"), event);
        }
        widgets.append(item);
    }
    const QString path = configurationPath();
    QJsonObject root;
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly)) {
        root = QJsonDocument::fromJson(existing.readAll()).object();
        existing.close();
    }
    root.insert(QStringLiteral("version"), 4);
    root.insert(QStringLiteral("scale"), userScale(AppSettings().value("appearance/scale", 1.0).toDouble()));
    root.insert(QStringLiteral("widgets"), widgets);
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

DesktopWidget* DesktopWidget::addWidget(CardKind kind, const QPoint& desktopPoint, int variant)
{
    if (kind == CardKind::Custom)
        return nullptr;
    auto* widget = new DesktopWidget(nullptr, kind, false, QString(), variant);
    widget->setAttribute(Qt::WA_DeleteOnClose, true);
    if (!widget->placeAtDesktopPoint(desktopPoint)) {
        delete widget;
        return nullptr;
    }
    widget->show();
    saveAllConfigurations();
    return widget;
}

QList<DesktopWidget*> DesktopWidget::restoreWidgets(bool* validConfiguration)
{
    if (validConfiguration) *validConfiguration = false;
    QList<DesktopWidget*> result;
    QFile file(configurationPath());
    if (!file.open(QIODevice::ReadOnly))
        return result;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    file.close(); // Constructing widgets may save settings; release the read handle first.
    if (error.error != QJsonParseError::NoError || !document.isObject()) return result;
    const QJsonObject root = document.object();
    if (!root.value(QStringLiteral("widgets")).isArray()) return result;
    const int version = root.value(QStringLiteral("version")).toInt();
    const QJsonArray widgets = root.value(QStringLiteral("widgets")).toArray();
    const auto customDefinitions = CustomWidgets::load();
    for (const QJsonValue& value : widgets) {
        const QJsonObject item = value.toObject();
        const QString type = item.value(QStringLiteral("type")).toString();
        const CardKind kind = kindFromName(type);
        if (kindName(kind) != type)
            continue;
        CustomWidgets::Definition custom;
        if (kind == CardKind::Custom) {
            if (!CustomWidgets::fromJson(item.value(QStringLiteral("custom")).toObject(), custom)) continue;
            for (const auto& definition : customDefinitions)
                if (definition.id == custom.id) { custom = definition; break; }
        }
        const int sizeOverride = item.value(QStringLiteral("sizeOverride")).toInt(-1);
        const bool customSize = kind == CardKind::Custom && sizeOverride >= 0
            && sizeOverride < variantCount(CardKind::Custom);
        if (customSize) custom.variant = sizeOverride;
        const int storedVariant = kind == CardKind::Custom ? custom.variant : item.contains(QStringLiteral("variant"))
            ? item.value(QStringLiteral("variant")).toInt() : defaultVariant(kind);
        auto* widget = new DesktopWidget(nullptr,
                                         kind,
                                         false,
                                         item.value(QStringLiteral("id")).toString(),
                                         storedVariant);
        const int instanceScale = item.value(QStringLiteral("scalePercent")).toInt();
        if (instanceScale >= 40 && instanceScale <= 200) {
            widget->m_instanceScalePercent = instanceScale;
            widget->m_widgetScale = desktopScale(instanceScale / 100.);
        }
        if (kind == CardKind::SystemResources)
            widget->setResourceStyle(item.value(QStringLiteral("resourceStyle")).toInt(), false);
        if (kind == CardKind::Custom) {
            widget->m_custom = custom;
            widget->m_customSizeOverride = customSize;
        }
        if (kind == CardKind::Dictionary)
            widget->m_dictionaryCompactVariant = item.value(QStringLiteral("compactVariant"))
                .toInt(widget->m_dictionaryCompactVariant) == 2 ? 2 : 0;
        if (kind == CardKind::Countdown) {
            const QJsonObject event = item.value(QStringLiteral("countdown")).toObject();
            const QString title = event.value(QStringLiteral("title")).toString().simplified().left(80);
            const QDate date = QDate::fromString(event.value(QStringLiteral("date")).toString(), Qt::ISODate);
            if (!title.isEmpty())
                widget->m_countdown.title = title;
            if (date.isValid() && date.year() >= 1900 && date.year() <= 9999)
                widget->m_countdown.date = date;
            widget->m_countdown.annual = event.value(QStringLiteral("annual")).toBool(false);
        }
        QPoint restoredPosition(item.value(QStringLiteral("x")).toInt(),
                                item.value(QStringLiteral("y")).toInt());
        if (version < 4 && item.contains(QStringLiteral("gridColumn"))
            && item.contains(QStringLiteral("gridRow"))) {
            QScreen* targetScreen = nullptr;
            const QString screenName = item.value(QStringLiteral("screen")).toString();
            for (QScreen* candidate : QGuiApplication::screens()) {
                if (candidate && candidate->name() == screenName) {
                    targetScreen = candidate;
                    break;
                }
            }
            if (!targetScreen)
                targetScreen = QGuiApplication::screenAt(restoredPosition);
            if (!targetScreen)
                targetScreen = QGuiApplication::primaryScreen();
            if (targetScreen) {
                const QRect targetArea = targetScreen->availableGeometry();
                const int cell = gridCellForScale(widget->m_widgetScale, false, targetArea);
                const int gap = gridGapForArea(targetArea, widget->m_widgetScale);
                const int pitch = cell + gap;
                restoredPosition = gridOrigin(targetArea, gap)
                    + QPoint(item.value(QStringLiteral("gridColumn")).toInt() * pitch,
                             item.value(QStringLiteral("gridRow")).toInt() * pitch);
            }
        }
        QRect restoredTarget;
        if (version < 4) {
            restoredTarget = nearestGridRect(kind, widget->m_cardVariant,
                                             restoredPosition, widget->m_widgetScale, widget);
        } else {
            QScreen* screen = nullptr;
            int bestOverlap = 0;
            // 显示器变更后保存中心可能位于所有屏幕之外，需要重新选择目标屏幕。
            for (QScreen* candidate : QGuiApplication::screens()) {
                const QRect candidateArea = candidate->availableGeometry();
                const int candidateGap = gridGapForArea(candidateArea, widget->m_widgetScale);
                const int candidateCell = gridCellForScale(widget->m_widgetScale, false, candidateArea);
                const QSize candidateSize = gridWidgetSize(
                    kind, widget->m_cardVariant, candidateCell, candidateGap);
                const QRect overlap = candidateArea.intersected(
                    QRect(restoredPosition, candidateSize));
                const int pixels = overlap.isValid() ? overlap.width() * overlap.height() : 0;
                if (pixels > bestOverlap) {
                    bestOverlap = pixels;
                    screen = candidate;
                }
            }
            if (!screen)
                screen = QGuiApplication::primaryScreen();
            const QRect area = screen ? screen->availableGeometry() : QRect();
            const int gap = gridGapForArea(area, widget->m_widgetScale);
            const int cell = gridCellForScale(widget->m_widgetScale, false, area);
            const QSize size = gridWidgetSize(kind, widget->m_cardVariant, cell, gap);
            if (screen) {
                restoredPosition.setX(qBound(area.left(), restoredPosition.x(),
                    qMax(area.left(), area.right() - size.width() + 1)));
                restoredPosition.setY(qBound(area.top(), restoredPosition.y(),
                    qMax(area.top(), area.bottom() - size.height() + 1)));
            }
            restoredTarget = QRect(restoredPosition, size);
            if (overlapsVisibleWidget(restoredTarget, widget)) {
                const QRect nearby = nearbyWidgetRect(kind, widget->m_cardVariant,
                                                      restoredPosition, widget->m_widgetScale, widget);
                if (nearby.isValid())
                    restoredTarget = nearby;
            }
        }
        if (!restoredTarget.isValid()) {
            delete widget;
            continue;
        }
        widget->m_restoringPosition = true;
        widget->setFixedSize(restoredTarget.size());
        widget->move(restoredTarget.topLeft());
        widget->m_restoringPosition = false;
        widget->m_hasSavedPosition = true;
        if (kind == CardKind::Custom) widget->applyCustomContent();
        if (item.value(QStringLiteral("visible")).toBool(true))
            widget->show();
        result.append(widget);
    }
    // A deliberate empty array must survive restart. A nonempty array whose
    // entries all failed restoration is treated as corrupt/unsupported.
    if (validConfiguration) *validConfiguration = widgets.isEmpty() || !result.isEmpty();
    // 恢复旧网格配置后迁移为精确位置。
    if (!result.isEmpty())
        saveAllConfigurations();
    return result;
}
