#pragma once

#include <QByteArray>
#include <QColor>
#include "rendering/fontglyphimage.h"
#include <QPainterPath>
#include <QRawFont>

namespace Colr {
using Glyph = FontGlyphImage;

// The transform maps Qt's baseline-relative font coordinates to device pixels.
using ScanOutline = QImage (*)(const QPainterPath&, const QRect&, bool);
Glyph renderGlyph(const QByteArray& colr, const QByteArray& cpal, const QRawFont& font,
                  quint32 glyph, const QTransform& transform, const QColor& foreground,
                  bool aliased, ScanOutline scan);
}
