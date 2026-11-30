#pragma once

#include "rendering/qtglassflowscene.h"
#include "rendering/desktopcapture.h"
#include <QTimer>
#include <functional>

// The Widget renderer and capture pipeline, hosted by Files' compositor/menu.
class WidgetGlass final : public QtGlassFlowScene {
public:
    explicit WidgetGlass(QWidget *parent = nullptr);
    ~WidgetGlass() override;
    void fit(const QRect &bounds, qreal radius, WId target = 0);
    std::function<void(QPainter &)> overlay;
protected:
    void paintOverlay(QPainter &painter) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
private:
    void refresh();
    QImage fallback(const QRect &area, qreal scale);
    QTimer m_timer;
    DesktopCapture::Cache m_cache;
    WId m_target = 0;
    WId m_registered = 0;
    int m_object = -1;
    bool m_pending = false;
    quint64 m_generation = 0;
};
