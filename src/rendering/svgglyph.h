#pragma once

#include <QColor>
#include "rendering/fontglyphimage.h"

#include <QByteArrayView>

class QPainterPath;
class QTransform;

namespace SvgGlyph {
using ScanOutline = QImage (*)(const QPainterPath&, const QRect&, bool);
FontGlyphImage render(QByteArrayView svg, QByteArrayView cpal, quint32 glyph, qreal unitsPerEm,
                      qreal pixelSize, const QTransform& transform, const QColor& foreground,
                      bool aliased, ScanOutline scan, bool allowCompatibility = true, bool allowQtSvg = true);
}
