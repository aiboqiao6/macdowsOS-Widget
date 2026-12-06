#pragma once

#include "rendering/cleartypetext.h"
#include <QPaintDevice>
#include <QPaintEngine>
#include <QPainter>
#include <memory>

// Qt owns layout, selection and input. This adapter routes the resulting text
// operations through our outline scanner, while forwarding all other painting.
namespace AppText {
void drawText(QPainter& painter, const QRectF& rect, int flags, const QString& text);

enum class TextItemLayout { Reshape, Preserve };

class PaintDevice final : public QPaintDevice
{
public:
    explicit PaintDevice(QPainter& destination,
                         ClearTypeText::FontSelection selection = ClearTypeText::FontSelection::Application,
                         TextItemLayout textLayout = TextItemLayout::Reshape);
    ~PaintDevice() override;
    QPaintEngine* paintEngine() const override;
    bool drawText(QPainter& source, const QPointF& baseline, const QString& text, bool phonetic = false);
    static PaintDevice* forPainter(const QPainter& painter);
protected:
    int metric(PaintDeviceMetric metric) const override;
private:
    class Engine;
    QPainter& m_destination;
    std::unique_ptr<Engine> m_engine;
};
}
