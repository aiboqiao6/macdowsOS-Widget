#pragma once

#include <QPainterPath>
#include <optional>

class QRawFont;

namespace TrueTypeOutline {

// Empty paths represent valid glyphs with no contours. A disengaged result
// lets callers handle hinted or unsupported outlines separately.
std::optional<int> variationAdvance(const QRawFont& font, quint32 glyph);
std::optional<QPainterPath> path(const QRawFont& font, quint32 glyph);
std::optional<QPainterPath> pathForDrawing(const QRawFont& font, quint32 glyph);

}
