#include "WidgetGlass.h"
#include "rendering/nativewindows.h"
#include "shell/shellpreferences.h"
#include "app/appsettings.h"
#include "shell/shellappearance.h"
#include "rendering/liquidglasswidget.h"
#include <QGuiApplication>
#include <QStyleHints>
#include <QScreen>
#include <QPainter>
#include <QShowEvent>
#include <QHideEvent>
#include <Windows.h>

WidgetGlass::WidgetGlass(QWidget *parent) : QtGlassFlowScene(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setFocusPolicy(Qt::NoFocus);
    const auto synchronize = [this] {
        reloadMaterialFromSettings(ShellPreferences::instance()->dark(), true);
        setRenderScale(AppSettings().value("performance/renderScale", .6).toFloat());
    };
    synchronize();
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
        [synchronize](const QString &) { synchronize(); });
    connect(qGuiApp->styleHints(), &QStyleHints::colorSchemeChanged, this, synchronize);
    setAnimationEnabled(false);
    m_object = addGlassObject({}, QSizeF(size()));
    m_timer.setInterval(qRound(ShellAppearance::number("finder.glassCaptureMs")));
    connect(&m_timer, &QTimer::timeout, this, &WidgetGlass::refresh);
}

WidgetGlass::~WidgetGlass()
{
    NativeWindows::unregisterGlassWindow(m_registered);
}

void WidgetGlass::fit(const QRect &bounds, qreal radius, WId target)
{
    const bool targetChanged = m_target != target;
    if (size() != bounds.size() || targetChanged) {
        ++m_generation;
        m_pending = false;
        m_cache.clear();
    }
    if (geometry() != bounds) setGeometry(bounds);
    m_target = target;
    if (targetChanged || !isVisible()) {
        const QRect area(mapToGlobal(QPoint()), size());
        setBackgroundImage(fallback(area, devicePixelRatioF() * renderScale()));
    }
    setGlassObjectGeometry(m_object, {}, QSizeF(bounds.size()));
    setGlassObjectCornerRadius(m_object, float(radius), true);
    if (isVisible()) refresh();
}

QImage WidgetGlass::fallback(const QRect &area, qreal scale)
{
    return LiquidGlassWidget::desktopWallpaper(area, scale);
}

void WidgetGlass::refresh()
{
    if (!isVisible() || m_pending || NativeWindows::isSystemCaptureActive()) return;
    const QRect bounds(mapToGlobal(QPoint()), size());
    // Keep enough surrounding pixels to present a completed frame while Finder moves.
    constexpr int movePadding = 32;
    const QRect area = bounds.adjusted(-movePadding, -movePadding, movePadding, movePadding);
    const qreal scale = devicePixelRatioF() * renderScale();
    const quint64 generation = m_generation;
    m_pending = true;
    DesktopCapture::request(area, scale, m_target ? m_target : window()->winId(), this,
        [this, generation, area, scale](DesktopCapture::Frame frame) {
            if (generation != m_generation) return;
            m_pending = false;
            const QRect current(mapToGlobal(QPoint()), size());
            if (!isVisible() || !area.contains(current) || scale != devicePixelRatioF() * renderScale()) return;
            QImage image = m_cache.merge(std::move(frame), [this, area, scale] { return fallback(area, scale); });
            if (image.isNull()) return;
            // The helper sits directly below Finder. Use its own handle here
            // so compositing lower glass never reads this surface back into itself.
            LiquidGlassWidget::compositeDesktopGlass(image, area, m_registered);
            setBackgroundImage(image, area.translated(-current.topLeft()));
        }, 0, true, true);
}

void WidgetGlass::paintOverlay(QPainter &painter)
{
    if (overlay) overlay(painter);
}

void WidgetGlass::showEvent(QShowEvent *event)
{
    QtGlassFlowScene::showEvent(event);
    m_registered = window()->winId();
    NativeWindows::registerGlassWindow(m_registered);
    m_timer.start();
    refresh();
}

void WidgetGlass::hideEvent(QHideEvent *event)
{
    m_timer.stop();
    ++m_generation;
    m_pending = false;
    m_cache.clear();
    NativeWindows::unregisterGlassWindow(m_registered);
    m_registered = 0;
    QtGlassFlowScene::hideEvent(event);
}


