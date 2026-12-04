#include "WidgetGlass.h"
#include "rendering/nativewindows.h"
#include "shell/shellpreferences.h"
#include "app/appsettings.h"
#include "shell/shellappearance.h"
#include "rendering/liquidglasswidget.h"
#include <QGuiApplication>
#include <QStyleHints>
#include <QScreen>
#include <QTimer>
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
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(this, &QtGlassFlowScene::displayCadenceChanged, this, [this] {
        m_timer.setInterval(displayFrameInterval(screen()));
    });
    connect(&m_timer, &QChronoTimer::timeout, this, &WidgetGlass::refresh);
}

WidgetGlass::~WidgetGlass()
{
    DesktopCapture::setFrameListener(this, {});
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
    setGlassObjectGeometry(m_object, {}, QSizeF(bounds.size()));
    setGlassObjectCornerRadius(m_object, float(radius), true);
    if (isVisible()) refresh();
}

void WidgetGlass::refresh()
{
    if (!isVisible() || m_pending || !screen() || NativeWindows::isSystemCaptureActive()) return;
    const QRect bounds(mapToGlobal(QPoint()), size());
    // Keep enough surrounding pixels to present a completed frame while Finder moves.
    constexpr int movePadding = 32;
    const QRect area = bounds.adjusted(-movePadding, -movePadding, movePadding, movePadding)
        .intersected(screen()->geometry());
    if (area.isEmpty()) return;
    const qreal scale = devicePixelRatioF() * renderScale();
    const quint64 generation = m_generation;
    m_pending = true;
    m_frameAvailable = false;
    DesktopCapture::request(area, scale, m_target ? m_target : window()->winId(), this,
        [this, generation, area, scale](DesktopCapture::Frame frame) {
            if (generation != m_generation) return;
            m_pending = false;
            const QRect current(mapToGlobal(QPoint()), size());
            if (!isVisible() || !screen()) return;
            const QRect visible = current.intersected(screen()->geometry());
            if (!visible.isEmpty() && area.contains(visible)
                && scale == devicePixelRatioF() * renderScale()) {
                QImage image = m_cache.merge(std::move(frame), [area, scale] {
                    return LiquidGlassWidget::desktopWallpaper(area, scale);
                });
                if (!image.isNull()) {
                    // The helper sits directly below Finder. Exclude it from the lower glass stack.
                    LiquidGlassWidget::compositeDesktopGlass(image, area, m_registered);
                    if (image != m_backdrop)
                        m_backdrop = std::move(image);
                    setBackgroundImage(m_backdrop, area.translated(-current.topLeft()));
                }
            }
            if (m_frameAvailable)
                QTimer::singleShot(0, this, &WidgetGlass::refresh);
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
    DesktopCapture::setFrameListener(this, [this] {
        m_frameAvailable = true;
        refresh();
    });
    m_timer.start();
    refresh();
}

void WidgetGlass::hideEvent(QHideEvent *event)
{
    DesktopCapture::setFrameListener(this, {});
    m_timer.stop();
    ++m_generation;
    m_pending = false;
    m_frameAvailable = false;
    m_cache.clear();
    m_backdrop = {};
    NativeWindows::unregisterGlassWindow(m_registered);
    m_registered = 0;
    QtGlassFlowScene::hideEvent(event);
}


