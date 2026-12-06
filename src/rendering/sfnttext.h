#pragma once

#include <QGlyphRun>
#include <QStringView>
#include <optional>

class QFont;

namespace SfntText {

struct ShapedLine {
    QList<QGlyphRun> runs;
    qreal advance = 0;
};

// Resolve explicitly ordered font families, then shape supported single-line
// runs directly from the selected faces' tables. QRawFont provides face access.
std::optional<ShapedLine> shapeLine(const QFont& font, QStringView text);

}
