#include "rendering/cleartypetext.h"
#include "rendering/renderdiagnostics.h"
#include "rendering/glpixeltransfer.h"
#include "rendering/textpaintdevice.h"
#include "rendering/sbixglyph.h"
#include "rendering/sbitglyph.h"
#include "rendering/colrglyph.h"
#include "rendering/svgglyph.h"
#include "rendering/sfnttext.h"
#include "rendering/truetypeoutline.h"
#include "app/fontsettings.h"

#include <QDir>
#include <QFontMetricsF>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QGlyphRun>
#include <QRawFont>
#include <QRegion>
#include <QTextLayout>
#include <QTextCharFormat>
#include <QVector2D>
#include <QVector4D>
#include <QtMath>
#include <QtEndian>
#include <private/qfontengine_p.h>
#include <private/qrawfont_p.h>
#include <algorithm>
#include <cmath>

namespace ClearTypeText {
namespace {
bool s_enabled = true;
thread_local Renderer* s_activeRenderer = nullptr;
thread_local quint64 s_rasterDraws = 0;

struct OutlineKey {
    QRawFont face;
    quint32 glyph;
    int weight;
    bool italic;

    bool operator==(const OutlineKey& other) const {
        return face == other.face && glyph == other.glyph && weight == other.weight
            && italic == other.italic;
    }
};

size_t qHash(const OutlineKey& key, size_t seed = 0) noexcept {
    return qHashMulti(seed, key.face, key.glyph, key.weight, key.italic);
}

const QImage& metricDevice()
{
    static thread_local const QImage device = [] {
        QImage result(1, 1, QImage::Format_Grayscale8);
        result.setDotsPerMeterX(3780); result.setDotsPerMeterY(3780); // logical 96 DPI
        return result;
    }();
    return device;
}

// Resolve only the bundled font's three known missing IPA glyphs. Explicit
// character formats avoid Windows' first automatic fallback scan. Other text
// retains Qt's normal fallback policy, including unsupported writing systems.
bool applyPhoneticFaces(QTextLayout& layout, const QFont& font, const QString& text)
{
#ifdef Q_OS_WIN
    if (font.family() != AppFonts::family()) return false;
    // Keep the fast path to a single Latin/IPA word. Mixed scripts, spacing,
    // bidi controls and combining marks retain Qt's original itemized metrics.
    // Tight bounds round each script item's local edges before accumulating them.
    // Reconstructing those bounds from globally positioned runs changes fitting.
    QRawFont primary = QRawFont::fromFont(font);
    if (!primary.isValid()) return false;
    for (const QChar ch : text) {
        const auto script = ch.script();
        if (ch.isSpace() || ch.isMark() || ch.category() == QChar::Other_Format
            || ch.isSurrogate() || (script != QChar::Script_Latin && script != QChar::Script_Common))
            return false;
        const ushort value = ch.unicode();
        if (value != 0x02cc && value != 0x02c8 && value != 0x026a
            && !primary.supportsCharacter(ch))
            return false;
    }
    QList<QTextLayout::FormatRange> formats;
    QRawFont fallback;
    QTextCharFormat format;
    format.setFontFamilies({QStringLiteral("Tahoma")});
    for (qsizetype i = 0; i < text.size(); ++i) {
        const ushort value = text[i].unicode();
        if (value != 0x02cc && value != 0x02c8 && value != 0x026a) continue;
        if (primary.supportsCharacter(text[i])) continue;
        if (!fallback.isValid()) {
            QFont face(font);
            face.setFamily(QStringLiteral("Tahoma"));
            fallback = QRawFont::fromFont(face);
        }
        if (fallback.familyName().compare(QStringLiteral("Tahoma"), Qt::CaseInsensitive) == 0
            && fallback.supportsCharacter(text[i]))
            formats.append({int(i), 1, format});
    }
    if (!formats.isEmpty()) {
        layout.setFormats(formats);
        return true;
    }
#else
    Q_UNUSED(layout); Q_UNUSED(font); Q_UNUSED(text);
#endif
    return false;
}

QSize glyphPositionGrid(const QTransform& transform, qreal pixels, bool aliased)
{
    if (aliased)
        return {1, 1};
    // CoreGraphics 26B131: _CGFontGetQuantizationLevelWithStyle / _scale_level.
    constexpr int maxPhases = 5;
    const qreal a = transform.m11() * pixels;
    const qreal b = transform.m12() * pixels;
    const qreal c = transform.m21() * pixels;
    const qreal d = transform.m22() * pixels;
    if (!transform.isAffine())
        return {maxPhases, maxPhases};
    if (b == 0 && c == 0) {
        if ((a == d || a == -d) && a >= 6 && a <= 24 && a == std::floor(a)) {
            if (a <= 8) return {5, 2};
            if (a <= 11) return {4, 1};
            if (a <= 16) return {3, 1};
            return {2, 1};
        }
        const auto phases = [maxPhases](qreal size, qreal threshold) {
            const qreal count = std::ceil(1 / (std::abs(size) * threshold));
            return int(qBound(qreal(1), count, qreal(maxPhases)));
        };
        return {phases(a, .03), phases(d, .12)};
    }
    if (!transform.isInvertible())
        return {maxPhases, maxPhases};
    const QTransform inverse = transform.inverted();
    const auto phases = [pixels](qreal x, qreal y, qreal threshold) {
        const qreal lengthSquared = (x * x + y * y) / (pixels * pixels);
        for (int count = 1; count < maxPhases; ++count)
            if (lengthSquared < threshold * count * count) return count;
        return maxPhases;
    };
    return {phases(inverse.m11(), inverse.m12(), .0009),
            phases(inverse.m21(), inverse.m22(), .0144)};
}

QPointF quantizedGlyphPosition(QPointF position, const QSize& grid)
{
    // _CGFontGetGlyphIdentifiers biases the coordinates before splitting the
    // integer pixel origin and per-axis phase. Floor also handles negative positions.
    const auto quantize = [](qreal coordinate, int phases) {
        const qreal biased = coordinate + .001;
        const qreal origin = std::floor(biased);
        return origin + std::floor((biased - origin) * phases) / phases;
    };
    return {quantize(position.x(), grid.width()), quantize(position.y(), grid.height())};
}

enum FaceFlag {
    SbixFace = 1, ColrFace = 2, SvgFace = 4, ColorSbitFace = 8, LegacySbitFace = 16, BitmapOnlyFace = 32
};
constexpr int SbitFaces = ColorSbitFace | LegacySbitFace;

uint fontTableSize(const QFontEngine& engine, const char (&name)[5])
{
    uint size = 0;
    const auto tag = qFromBigEndian<quint32>(name);
    return engine.getSfntTableData(tag, nullptr, &size) ? size : 0;
}

int glyphFaceFlags(const QRawFont& face)
{
    if (!face.isValid())
        return 0;
    static thread_local QCache<QRawFont, int> cache(64);
    if (const auto* cached = cache.object(face))
        return *cached;

    const auto* engine = QRawFontPrivate::get(face)->fontEngine;
    const auto hasTable = [engine](const char (&name)[5]) { return fontTableSize(*engine, name) != 0; };
    int flags = hasTable("sbix") ? SbixFace : 0;
    if (hasTable("COLR"))
        flags |= ColrFace;
    if (hasTable("CBDT") && hasTable("CBLC"))
        flags |= ColorSbitFace;
    if (hasTable("EBDT") && hasTable("EBLC"))
        flags |= LegacySbitFace;
    if (hasTable("SVG "))
        flags |= SvgFace;
    if ((flags & LegacySbitFace) && !hasTable("glyf") && !hasTable("CFF ") && !hasTable("CFF2"))
        flags |= BitmapOnlyFace;
    cache.insert(face, new int(flags));
    return flags;
}

bool hasSpecialGlyphs(const QList<QGlyphRun>& runs)
{
    return std::any_of(runs.cbegin(), runs.cend(), [](const QGlyphRun& run) {
        return glyphFaceFlags(run.rawFont()) != 0;
    });
}

struct BitmapKey {
    QRawFont face;
    quint32 glyph;
    qreal target;

    bool operator==(const BitmapKey& other) const {
        return face == other.face && glyph == other.glyph && target == other.target;
    }
};

size_t qHash(const BitmapKey& key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.face, key.glyph, key.target);
}

Sbix::Glyph sbixGlyph(const QRawFont& face, quint32 glyph, qreal devicePixels)
{
    if (!std::isfinite(devicePixels) || devicePixels <= 0)
        return {Sbix::Glyph::Unsupported};
    const qreal target = std::round(devicePixels);
    const BitmapKey key{face, glyph, target};
    static thread_local QCache<BitmapKey, Sbix::Glyph> glyphs(8 * 1024);
    if (const auto* cached = glyphs.object(key))
        return *cached;
    // Apple Color Emoji has a table over 180 MiB. Keep file-backed strikes
    // mapped and let the system page in only the selected records.
    static thread_local QCache<QRawFont, Sbix::MappedTable> mappings(8);
    static thread_local QCache<QRawFont, QByteArray> tables(24 * 1024);
    const auto* engine = QRawFontPrivate::get(face)->fontEngine;
    const auto* mapping = mappings.object(face);
    if (!mapping) {
        const auto id = engine->faceId();
        auto opened = std::make_unique<Sbix::MappedTable>(QFile::decodeName(id.filename), id.index);
        mapping = opened.get();
        mappings.insert(face, opened.release());
    }
    QByteArrayView bytes = mapping->data();
    if (bytes.isEmpty()) {
        const auto* stored = tables.object(face);
        if (!stored) {
            const auto cost = qMax<qsizetype>(1, (qint64(fontTableSize(*engine, "sbix")) + 1023) / 1024);
            if (cost > tables.maxCost())
                return {Sbix::Glyph::Unsupported};
            auto table = std::make_unique<QByteArray>(face.fontTable("sbix"));
            stored = table.get();
            tables.insert(face, table.release(), cost);
        }
        bytes = *stored;
    }
    const auto maxp = face.fontTable("maxp");
    if (maxp.size() < 6)
        return {Sbix::Glyph::Unsupported};
    auto result = Sbix::readGlyph(bytes, qFromBigEndian<quint16>(maxp.constData() + 4), glyph, target > 0 ? target : devicePixels);
    const auto cost = qMax<qsizetype>(1, (result.image.sizeInBytes() + 1023) / 1024);
    if (cost <= glyphs.maxCost())
        glyphs.insert(key, new Sbix::Glyph(result), cost);
    return result;
}

struct SbitKey {
    BitmapKey bitmap;
    int width;
    bool color;

    bool operator==(const SbitKey& other) const
    {
        return bitmap == other.bitmap && width == other.width && color == other.color;
    }
};

size_t qHash(const SbitKey& key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.bitmap, key.width, key.color);
}

Sbit::Glyph sbitGlyph(const QRawFont& face, quint32 glyph, const QSize& ppem, bool color, bool bitmapOnly)
{
    const SbitKey key{{face, glyph, qreal(ppem.height())}, ppem.width(), color};
    static thread_local QCache<SbitKey, Sbit::Glyph> glyphs(8 * 1024);
    if (const auto* cached = glyphs.object(key))
        return *cached;

    const auto* engine = QRawFontPrivate::get(face)->fontEngine;
    const auto id = engine->faceId();
    const char (&dataTag)[5] = color ? "CBDT" : "EBDT";
    const char (&indexTag)[5] = color ? "CBLC" : "EBLC";
    const qint64 dataBytes = fontTableSize(*engine, dataTag);
    static thread_local QCache<QFontEngine::FaceId, Sbix::MappedTable> colorMappings(8);
    static thread_local QCache<QFontEngine::FaceId, Sbix::MappedTable> legacyMappings(8);
    auto& mappings = color ? colorMappings : legacyMappings;
    QByteArrayView bytes;
    const auto filename = QFile::decodeName(id.filename);
    if (QDir::isAbsolutePath(filename) && !filename.startsWith(u':')) {
        const auto* mapping = mappings.object(id);
        if (!mapping) {
            auto opened = std::make_unique<Sbix::MappedTable>(filename, id.index, dataTag);
            mapping = opened.get();
            mappings.insert(id, opened.release());
        }
        if (mapping->data().size() == dataBytes)
            bytes = mapping->data();
    }

    struct Tables { QByteArray locations, scaling, data; };
    static thread_local QCache<QRawFont, Tables> colorTables(24 * 1024);
    static thread_local QCache<QRawFont, Tables> legacyTables(16 * 1024);
    auto& tables = color ? colorTables : legacyTables;
    const auto* table = tables.object(face);
    if (!table || (bytes.isEmpty() && table->data.isEmpty())) {
        const qint64 indexBytes = fontTableSize(*engine, indexTag);
        const qint64 scalingBytes = color ? 0 : fontTableSize(*engine, "EBSC");
        const qint64 cost = qMax<qint64>(1, (indexBytes + scalingBytes + (bytes.isEmpty() ? dataBytes : 0) + 1023) / 1024);
        if (cost > tables.maxCost())
            return {Sbit::Glyph::Unsupported};
        auto loaded = std::make_unique<Tables>();
        loaded->locations = face.fontTable(indexTag);
        if (scalingBytes)
            loaded->scaling = face.fontTable("EBSC");
        if (bytes.isEmpty())
            loaded->data = face.fontTable(dataTag);
        table = loaded.get();
        tables.insert(face, loaded.release(), cost);
    }
    if (bytes.isEmpty())
        bytes = table->data;
    auto result = Sbit::readGlyph(table->locations, bytes, table->scaling, glyph, ppem, bitmapOnly);
    const auto cost = qMax<qsizetype>(1, (result.image.sizeInBytes() + sizeof(SbitKey) + 1023) / 1024);
    if (cost <= glyphs.maxCost())
        glyphs.insert(key, new Sbit::Glyph(result), cost);
    return result;
}

bool appendGlyphOutlines(QPainterPath& outline, const QList<QGlyphRun>& runs,
                         const QFont& font, const QPointF& offset, const QTransform& device,
                         bool requireVector)
{
    const QTransform inverse = device.inverted();
    const bool aliased = font.styleStrategy() & QFont::NoAntialias;
    for (const QGlyphRun& run : runs) {
        const QRawFont raw = run.rawFont();
        if (!raw.isValid())
            return false;
        if (requireVector && glyphFaceFlags(raw))
            return false;
        const QSize grid = glyphPositionGrid(device, raw.pixelSize(), aliased);
        const QByteArray weightTable = raw.fontTable("OS/2");
        const int faceWeight = weightTable.size() >= 6
            ? (quint8(weightTable[4]) << 8) | quint8(weightTable[5]) : raw.weight();
        const qreal embolden = raw.pixelSize() * qMax(0, int(font.weight()) - faceWeight) / 8500.0;
        QPainterPathStroker stroke;
        stroke.setWidth(embolden);
        stroke.setJoinStyle(Qt::RoundJoin);
        const auto indexes = run.glyphIndexes();
        const auto positions = run.positions();
        static thread_local QCache<OutlineKey, QPainterPath> outlines(2 * 1024);
        for (qsizetype i = 0; i < indexes.size(); ++i) {
            // Glyph indexes are local to an actual face, including Qt's fallback runs.
            const OutlineKey key{raw, indexes[i], font.weight(), font.italic()};
            QPainterPath glyph;
            if (const auto* cached = outlines.object(key)) glyph = *cached;
            else {
                if (auto decoded = TrueTypeOutline::pathForDrawing(raw, indexes[i])) {
                    glyph = std::move(*decoded);
                } else {
                    glyph = raw.pathForGlyph(indexes[i]);
                    if (requireVector && glyph.isEmpty() && !raw.boundingRect(indexes[i]).isEmpty())
                        return false;
                }
                if (font.italic() && raw.style() == QFont::StyleNormal) {
                    QTransform italic;
                    italic.shear(-.2, 0);
                    glyph = italic.map(glyph);
                }
                // 字体文件只有常规字重时补足轮廓厚度，避免提取轮廓后丢失半粗体。
                if (embolden > 0 && !glyph.isEmpty())
                    glyph = glyph.united(stroke.createStroke(glyph));
                const int cost = qMax(1, int((glyph.elementCount() * sizeof(QPainterPath::Element)
                    + sizeof(OutlineKey) + 1023) / 1024));
                if (cost <= outlines.maxCost()) outlines.insert(key, new QPainterPath(glyph), cost);
            }
            const QPointF origin = offset + positions[i];
            glyph.translate(inverse.map(quantizedGlyphPosition(device.map(origin), grid)));
            outline.addPath(glyph);
        }
    }
    return true;
}

struct ShapedText {
    QList<QGlyphRun> runs;
    QPointF origin;
    QPainterPath decorations;
};

ShapedText shapeText(const QFont& font, const QString& text, bool phonetic, const QPointF& baseline)
{
    ShapedText result;
    qreal width;
    const auto direct = phonetic ? std::nullopt : SfntText::shapeLine(QFont(font, &metricDevice()), text);
    if (direct) {
        result = {direct->runs, baseline, {}};
        width = direct->advance;
    } else {
        QTextLayout layout(text, font, const_cast<QImage*>(&metricDevice()));
        if (phonetic)
            applyPhoneticFaces(layout, font, text);
        layout.beginLayout();
        const QTextLine line = layout.createLine();
        layout.endLayout();
        if (!line.isValid())
            return {};
        result = {layout.glyphRuns(), baseline - QPointF(0, line.ascent()), {}};
        width = line.horizontalAdvance();
    }
    if (!font.underline() && !font.overline() && !font.strikeOut())
        return result;
    auto& outline = result.decorations;
    outline.setFillRule(Qt::WindingFill);
    const QFontMetricsF metrics(font, &metricDevice());
    const qreal thickness = qMax(qreal(.5), metrics.lineWidth());
    if (font.underline()) outline.addRect(QRectF(baseline + QPointF(0, metrics.underlinePos()), QSizeF(width, thickness)));
    if (font.overline()) outline.addRect(QRectF(baseline - QPointF(0, metrics.ascent()), QSizeF(width, thickness)));
    if (font.strikeOut()) outline.addRect(QRectF(baseline - QPointF(0, metrics.strikeOutPos()), QSizeF(width, thickness)));
    return result;
}

QPainterPath textOutline(const ShapedText& shaped, const QFont& font, const QTransform& device = {})
{
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    appendGlyphOutlines(outline, shaped.runs, font, shaped.origin, device, false);
    outline.addPath(shaped.decorations);
    return device.map(outline);
}

// CoreGraphics 26B131's edge-pool path stores points and signed row-area
// deltas on a 12-bit grid. CGSIntegrateDeltaScanline prefix-sums the deltas,
// takes the magnitude and drops the low four bits for an 8-bit mask.
constexpr int coverageShift = 12;
constexpr int coverageUnit = 1 << coverageShift;

struct CoverageEdge {
    qint64 x0, y0, x1, y1;
    int direction;
    int rowStep;
};

qint64 fixedCoordinate(qreal value, int origin)
{
    constexpr qreal limit = 1073737729.;
    const qreal fixed = qBound(-limit, value * coverageUnit + .5, limit);
    return qint64(fixed) - qint64(origin) * coverageUnit;
}

class CoverageEdges
{
public:
    CoverageEdges(const QRect& bounds, qreal toleranceSquared)
        : m_bounds(bounds), m_toleranceSquared(toleranceSquared) {}

    QVector<CoverageEdge> fromPath(const QPainterPath& path)
    {
        QPointF start, cursor;
        const int count = path.elementCount();
        m_edges.reserve(count);
        for (int i = 0; i < count; ++i) {
            const auto element = path.elementAt(i);
            const QPointF point(element.x, element.y);
            switch (element.type) {
            case QPainterPath::MoveToElement:
                line(cursor, start);
                start = cursor = point;
                break;
            case QPainterPath::LineToElement:
                line(cursor, point);
                cursor = point;
                break;
            case QPainterPath::CurveToElement: {
                const auto second = path.elementAt(++i);
                const auto last = path.elementAt(++i);
                const QPointF end(last.x, last.y);
                cubic(cursor, point, QPointF(second.x, second.y), end, 0);
                cursor = end;
                break;
            }
            case QPainterPath::CurveToDataElement:
                break;
            }
        }
        line(cursor, start);
        return std::move(m_edges);
    }

private:
    void line(QPointF from, QPointF to)
    {
        const qint64 y0 = fixedCoordinate(from.y(), m_bounds.top());
        const qint64 y1 = fixedCoordinate(to.y(), m_bounds.top());
        if (y0 == y1 || qMax(y0, y1) <= 0
            || qMin(y0, y1) >= qint64(m_bounds.height()) * coverageUnit)
            return;
        const qint64 x0 = fixedCoordinate(from.x(), m_bounds.left());
        const qint64 x1 = fixedCoordinate(to.x(), m_bounds.left());
        // Wider row spans use the signed change in y over one pixel of x.
        // At most one full pixel of y is needed when a row spans several columns.
        const qint64 dx = qAbs(x1 - x0);
        const int step = !dx ? 0 : int(std::clamp<qint64>(
            ((y1 - y0) * coverageUnit) / dx, -coverageUnit, coverageUnit));
        if (y0 < y1)
            m_edges.append({x0, y0, x1, y1, 1, step});
        else
            m_edges.append({x1, y1, x0, y0, -1, step});
    }

    void cubic(QPointF from, QPointF controlA, QPointF controlB, QPointF to, int depth)
    {
        const qreal top = qMin(qMin(from.y(), to.y()), qMin(controlA.y(), controlB.y()));
        const qreal bottom = qMax(qMax(from.y(), to.y()), qMax(controlA.y(), controlB.y()));
        if (bottom < m_bounds.top() || top > m_bounds.bottom() + 1.)
            return;
        // CoreGraphics 26B131 checks both second differences on each axis.
        const QPointF aDifference = (from + controlB) - 2 * controlA;
        const QPointF bDifference = (controlA + to) - 2 * controlB;
        const auto withinLimit = [this](QPointF difference) {
            return difference.x() * difference.x() <= m_toleranceSquared
                && difference.y() * difference.y() <= m_toleranceSquared;
        };
        if (depth >= 23 || (withinLimit(aDifference) && withinLimit(bDifference))) {
            line(from, to);
            return;
        }
        const QPointF a = (from + controlA) / 2;
        const QPointF b = (controlA + controlB) / 2;
        const QPointF c = (controlB + to) / 2;
        const QPointF d = (a + b) / 2;
        const QPointF e = (b + c) / 2;
        const QPointF middle = (d + e) / 2;
        cubic(from, a, d, middle, depth + 1);
        cubic(middle, e, c, to, depth + 1);
    }

    const QRect& m_bounds;
    const qreal m_toleranceSquared;
    QVector<CoverageEdge> m_edges;
};

qint64 edgeXAt(const CoverageEdge& edge, qint64 y)
{
    if (y == edge.y1)
        return edge.x1;
    return edge.x0 + ((edge.x1 - edge.x0) * (y - edge.y0)) / (edge.y1 - edge.y0);
}

void accumulateEdge(qint32* deltas, int width, qint64 left, qint64 right, int height, int rowStep)
{
    if (left > right)
        std::swap(left, right);
    const int first = int(left >> coverageShift);
    const int last = int(right >> coverageShift);
    if (last < 0) {
        deltas[0] += height;
        return;
    }
    if (first >= width)
        return;

    // Fold contributions left of the crop into its initial prefix sum.
    const auto add = [deltas, width](int column, int delta) {
        if (column < width)
            deltas[qMax(0, column)] += delta;
    };
    const int fromLeft = coverageUnit - int(left & (coverageUnit - 1));
    const int toRight = int(right & (coverageUnit - 1));
    if (first == last) {
        const int area = (height * (fromLeft + coverageUnit - toRight)) >> (coverageShift + 1);
        add(first, area);
        add(first + 1, height - area);
        return;
    }
    if (last == first + 1) {
        // CoreGraphics 26B131: aa_merge_2_pixel_edge.
        const qint64 span = right - left;
        const qint64 firstProduct = qint64(height) * fromLeft;
        const int firstArea = int((firstProduct * fromLeft / span) >> (coverageShift + 1));
        const int lastRemainder = int((qint64(height) * toRight - firstProduct * toRight / span)
                                      >> (coverageShift + 1));
        add(first, firstArea);
        add(last, height - firstArea - lastRemainder);
        add(last + 1, lastRemainder);
        return;
    }

    // CoreGraphics 26B131: aa_merge_scanline_edge. The middle columns
    // repeat one signed delta. Preserve the final residual from rounding.
    const int firstHeight = (fromLeft * rowStep) >> coverageShift;
    const int firstArea = (firstHeight * fromLeft) >> (coverageShift + 1);
    const int afterFirst = firstHeight + (rowStep >> 1);
    const int remainingWidth = coverageUnit - toRight;
    const int lastHeight = (remainingWidth * rowStep) >> coverageShift;
    const int lastArea = (lastHeight * remainingWidth) >> (coverageShift + 1);
    add(first, firstArea);
    add(first + 1, afterFirst - firstArea);
    add(0, qMax(0, -first - 2) * rowStep);
    for (int x = qMax(0, first + 2), end = qMin(last, width); x < end; ++x)
        deltas[x] += rowStep;
    add(last, rowStep - lastArea);
    add(last + 1, height - afterFirst - (last - first - 1) * rowStep + lastArea);
}

qreal outlineToleranceSquared()
{
    const int quality = AppFonts::smoothing();
    constexpr qreal referenceLimitSquared = 0x1.23456789abcdfp-4;
    const qreal toleranceScale = quality >= 5 ? .5 : quality >= 3 ? 1. : quality == 2 ? 2. : 4.;
    return referenceLimitSquared * toleranceScale * toleranceScale;
}

QImage rasterizeOutline(const QPainterPath& outline, const QRect& bounds, bool aliased)
{
    if (bounds.isEmpty())
        return {};
    auto edges = CoverageEdges(bounds, outlineToleranceSquared()).fromPath(outline);
    std::sort(edges.begin(), edges.end(), [](const CoverageEdge& a, const CoverageEdge& b) {
        return a.y0 < b.y0;
    });

    QImage mask(bounds.size(), QImage::Format_Grayscale8);
    if (mask.isNull())
        return {};
    QVector<qint32> deltas(bounds.width());
    QVector<qsizetype> active;
    qsizetype next = 0;
    for (int row = 0; row < bounds.height(); ++row) {
        const qint64 top = qint64(row) * coverageUnit;
        const qint64 bottom = top + coverageUnit;
        while (next < edges.size() && edges[next].y0 < bottom)
            active.append(next++);
        active.erase(std::remove_if(active.begin(), active.end(), [&](qsizetype index) {
            return edges[index].y1 <= top;
        }), active.end());

        for (const qsizetype index : std::as_const(active)) {
            const auto& edge = edges[index];
            const qint64 y0 = qMax(top, edge.y0);
            const qint64 y1 = qMin(bottom, edge.y1);
            accumulateEdge(deltas.data(), bounds.width(), edgeXAt(edge, y0), edgeXAt(edge, y1),
                           int(y1 - y0) * edge.direction, edge.rowStep);
        }
        qint64 coverage = 0;
        auto* pixels = mask.scanLine(row);
        for (int x = 0; x < bounds.width(); ++x) {
            coverage += deltas[x];
            deltas[x] = 0;
            const qint64 area = qAbs(coverage);
            pixels[x] = uchar(aliased ? (area >= coverageUnit / 2 ? 255 : 0)
                                      : qMin<qint64>(255, area >> 4));
        }
    }
    return mask;
}

QImage rasterizeSvgOutline(const QPainterPath& path, const QRect& bounds, bool aliased)
{
    // SVG parity applies to each horizontal interval, before integrating area.
    if (path.fillRule() != Qt::OddEvenFill)
        return rasterizeOutline(path, bounds, aliased);

    if (bounds.isEmpty())
        return {};
    constexpr int samples = 16;
    auto edges = CoverageEdges(bounds, outlineToleranceSquared()).fromPath(path);
    std::sort(edges.begin(), edges.end(), [](const CoverageEdge& a, const CoverageEdge& b) {
        return a.y0 < b.y0;
    });
    QImage mask(bounds.size(), QImage::Format_Grayscale8);
    if (mask.isNull())
        return {};
    QVector<int> rowArea(bounds.width());
    QVector<int> deltas(bounds.width() + 1);
    QVector<qsizetype> active;
    QVector<qint64> intersections;
    qsizetype remainingCrossings = 1024 * 1024;
    const qint64 right = qint64(bounds.width()) * coverageUnit;
    qsizetype next = 0;
    for (int row = 0; row < bounds.height(); ++row) {
        for (int sample = 0; sample < samples; ++sample) {
            const qint64 y = qint64(row) * coverageUnit + (2 * sample + 1) * (coverageUnit / (2 * samples));
            while (next < edges.size() && edges[next].y0 <= y)
                active.append(next++);
            active.erase(std::remove_if(active.begin(), active.end(), [&](qsizetype index) {
                return edges[index].y1 <= y;
            }), active.end());
            remainingCrossings -= active.size();
            if (remainingCrossings < 0)
                return {};
            intersections.clear();
            for (const auto index : std::as_const(active))
                intersections.append(edgeXAt(edges[index], y));
            std::sort(intersections.begin(), intersections.end());
            for (qsizetype i = 1; i < intersections.size(); i += 2) {
                const qint64 start = qBound(qint64(0), intersections[i - 1], right);
                const qint64 end = qBound(qint64(0), intersections[i], right);
                if (start == end)
                    continue;
                const int first = int(start / coverageUnit);
                const int last = int((end - 1) / coverageUnit);
                if (first == last) {
                    rowArea[first] += int(end - start);
                } else {
                    rowArea[first] += coverageUnit - int(start % coverageUnit);
                    rowArea[last] += int(end - qint64(last) * coverageUnit);
                    deltas[first + 1] += coverageUnit;
                    deltas[last] -= coverageUnit;
                }
            }
        }
        auto* pixels = mask.scanLine(row);
        int fullArea = 0;
        for (int x = 0; x < bounds.width(); ++x) {
            fullArea += deltas[x];
            const int area = fullArea + rowArea[x];
            pixels[x] = uchar(aliased ? (area >= samples * coverageUnit / 2 ? 255 : 0)
                                      : qMin(255, area / (samples * 16)));
            rowArea[x] = 0;
            deltas[x] = 0;
        }
    }
    return mask;
}

QFont rasterFont(const QPainter& painter, qreal scale, FontSelection selection)
{
    const QFont font = painter.font();
    QFont result(font);
    if (selection == FontSelection::Application)
        result.setFamily(AppFonts::family());
    result.setHintingPreference(QFont::PreferNoHinting);
    const qreal pixels = font.pixelSize() > 0 ? font.pixelSize()
        : font.pointSizeF() * painter.device()->logicalDpiY() / 72.0;
    // Fractional sizes preserve Qt's advances and keep editor cursors aligned.
    result.setPointSizeF(qMax(qreal(.1), pixels * scale) * 72 / 96);
    if (font.letterSpacingType() == QFont::AbsoluteSpacing)
        result.setLetterSpacing(QFont::AbsoluteSpacing, font.letterSpacing() * scale);
    result.setWordSpacing(font.wordSpacing() * scale);
    return result;
}

QImage tinted(const QImage& mask, const QColor& ink)
{
    QImage pixels(mask.size(), QImage::Format_ARGB32_Premultiplied);
    if (pixels.isNull())
        return {};
    for (int y = 0; y < pixels.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(pixels.scanLine(y));
        const auto* samples = mask.constScanLine(y);
        for (int x = 0; x < pixels.width(); ++x) {
            const int alpha = qRound(samples[x] * ink.alphaF());
            row[x] = qRgba((ink.red() * alpha + 127) / 255, (ink.green() * alpha + 127) / 255,
                           (ink.blue() * alpha + 127) / 255, alpha);
        }
    }
    return pixels;
}

bool paintOutline(QPainter& painter, const QPainterPath& outline, const QTransform& transform,
                  const QRect& deviceBounds, bool aliased)
{
    if (outline.isEmpty())
        return true;
    QRect bounds = outline.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2);
    bounds &= deviceBounds;
    if (painter.hasClipping())
        bounds &= transform.mapRect(painter.clipBoundingRect()).toAlignedRect();
    if (bounds.isEmpty()) return true;
    // Tiles keep allocation bounded even for printing or unusually large text.
    for (int y = bounds.top(); y <= bounds.bottom(); y += 256) {
        for (int x = bounds.left(); x <= bounds.right(); x += 512) {
            const QRect tile = QRect(x, y, 512, 256).intersected(bounds);
            const QImage mask = rasterizeOutline(outline, tile, aliased);
            QImage pixels;
            if (painter.pen().brush().style() == Qt::SolidPattern)
                pixels = tinted(mask, painter.pen().color());
            else {
                pixels = QImage(tile.size(), QImage::Format_ARGB32_Premultiplied);
                pixels.fill(Qt::transparent);
                QPainter brush(&pixels);
                brush.setTransform(transform * QTransform::fromTranslate(-tile.x(), -tile.y()));
                brush.setBrushOrigin(painter.brushOrigin());
                brush.fillRect(transform.inverted().mapRect(QRectF(tile)), painter.pen().brush());
                brush.resetTransform();
                brush.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                brush.drawImage(QPoint(), tinted(mask, Qt::white));
            }
            painter.save();
            painter.setWorldTransform(transform.inverted() * painter.worldTransform());
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            painter.drawImage(tile.topLeft(), pixels);
            painter.restore();
        }
    }
    ++s_rasterDraws;
    return true;
}

struct ColorGlyphKey {
    QRawFont face;
    quint32 glyph;
    QTransform transform;
    QRgb foreground;
    int smoothing;
    bool aliased;
    bool svg;

    bool operator==(const ColorGlyphKey& other) const
    {
        return face == other.face && glyph == other.glyph && transform == other.transform
            && foreground == other.foreground && smoothing == other.smoothing
            && aliased == other.aliased && svg == other.svg;
    }
};

size_t qHash(const ColorGlyphKey& key, size_t seed = 0) noexcept
{
    const auto& t = key.transform;
    return qHashMulti(seed, key.face, key.glyph, t.m11(), t.m12(), t.m21(), t.m22(),
                      t.dx(), t.dy(), key.foreground, key.smoothing, key.aliased, key.svg);
}

FontGlyphImage paintGraphGlyph(const QRawFont& face, quint32 index, const QTransform& device,
                              const QPointF& anchor, const QColor& foreground, bool aliased, bool svg)
{
    const QPointF mapped = device.map(anchor);
    if (!std::isfinite(mapped.x()) || !std::isfinite(mapped.y())
        || std::abs(mapped.x()) >= (1 << 24) || std::abs(mapped.y()) >= (1 << 24))
        return {FontGlyphImage::Unsupported};
    const QPoint origin(qFloor(mapped.x()), qFloor(mapped.y()));
    const QPointF phase = mapped - QPointF(origin);
    const QTransform transform(device.m11(), device.m12(), device.m21(), device.m22(), phase.x(), phase.y());
    const ColorGlyphKey key{face, index, transform, foreground.rgba(), AppFonts::smoothing(), aliased, svg};
    static thread_local QCache<ColorGlyphKey, FontGlyphImage> glyphs(8 * 1024);
    FontGlyphImage result;
    if (const auto* cached = glyphs.object(key)) {
        result = *cached;
    } else {
        struct Tables { QByteArray paint, cpal; };
        static thread_local QCache<QFontEngine::FaceId, Tables> colrFiles(32 * 1024), svgFiles(16 * 1024);
        static thread_local QCache<QRawFont, Tables> colrMemory(16 * 1024), svgMemory(8 * 1024);
        auto& files = svg ? svgFiles : colrFiles;
        auto& memory = svg ? svgMemory : colrMemory;
        const char (&tag)[5] = svg ? "SVG " : "COLR";
        const auto* engine = QRawFontPrivate::get(face)->fontEngine;
        const auto id = engine->faceId();
        const bool fileBacked = QDir::isAbsolutePath(QFile::decodeName(id.filename))
            && !id.filename.startsWith(':');
        const auto* tables = fileBacked ? files.object(id) : memory.object(face);
        if (!tables) {
            const qint64 bytes = qint64(fontTableSize(*engine, tag)) + fontTableSize(*engine, "CPAL");
            const qint64 cost = qMax<qint64>(1, (bytes + 1023) / 1024);
            if (cost > (fileBacked ? files.maxCost() : memory.maxCost()))
                return {FontGlyphImage::Unsupported};
            auto loaded = std::make_unique<Tables>(Tables{face.fontTable(tag), face.fontTable("CPAL")});
            tables = loaded.get();
            if (fileBacked)
                files.insert(id, loaded.release(), cost);
            else
                memory.insert(face, loaded.release(), cost);
        }
        result = svg
            ? SvgGlyph::render(tables->paint, tables->cpal, index, face.unitsPerEm(), face.pixelSize(),
                               transform, foreground, aliased, rasterizeSvgOutline)
            : Colr::renderGlyph(tables->paint, tables->cpal, face, index, transform, foreground, aliased, rasterizeOutline);
        const auto cost = qMax<qsizetype>(1, (result.image.sizeInBytes() + sizeof(ColorGlyphKey) + 1023) / 1024);
        if (cost <= glyphs.maxCost())
            glyphs.insert(key, new FontGlyphImage(result), cost);
    }
    result.offset += origin;
    return result;
}

struct InkLayer {
    QPainterPath outline;
    QImage bitmap;
    QRectF destination;
    bool deviceSpace = false;
};

bool rasterizeColorRuns(const QList<QGlyphRun>& runs, const QFont& font,
                         const QColor& color, const QPointF& origin, const QTransform& device,
                         const QPainterPath& decorations, const QRect* clip, QImage& image, QRect& bounds)
{
    const bool aliased = font.styleStrategy() & QFont::NoAntialias;
    const qreal deviceScale = std::hypot(device.m21(), device.m22());
    const qreal deviceScaleX = std::hypot(device.m11(), device.m12());
    QList<InkLayer> layers;
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    const auto flushOutline = [&] {
        if (!outline.isEmpty()) {
            layers.append({device.map(outline), {}, {}});
            outline = {};
            outline.setFillRule(Qt::WindingFill);
        }
    };
    for (const auto& run : runs) {
        const auto face = run.rawFont();
        const int flags = glyphFaceFlags(face);
        if (!flags) {
            if (!appendGlyphOutlines(outline, {run}, font, origin, device, true))
                return false;
            continue;
        }

        const auto indexes = run.glyphIndexes();
        const auto positions = run.positions();
        if (positions.size() != indexes.size())
            return false;
        QSize ppem;
        if (flags & SbitFaces) {
            const qreal x = face.pixelSize() * deviceScaleX;
            const qreal y = face.pixelSize() * deviceScale;
            if (x > 0 && y > 0 && x <= 65535 && y <= 65535)
                ppem = QSize(qMax(1, qRound(x)), qMax(1, qRound(y)));
        }
        for (qsizetype i = 0; i < indexes.size(); ++i) {
            const QPointF anchor = origin + positions[i];
            bool drawOutline = false;
            if (flags & SbixFace) {
                const auto bitmap = sbixGlyph(face, indexes[i], face.pixelSize() * deviceScale);
                if (bitmap.status == Sbix::Glyph::Unsupported)
                    return false;
                if (bitmap.status == Sbix::Glyph::Decoded) {
                    flushOutline();
                    const qreal scale = face.pixelSize() / bitmap.pixelsPerEm;
                    const QPointF topLeft(bitmap.bottomLeft.x(), -bitmap.bottomLeft.y() - bitmap.image.height());
                    layers.append({{}, bitmap.image,
                                  QRectF(anchor + topLeft * scale, QSizeF(bitmap.image.size()) * scale)});
                    if (!bitmap.drawOutline)
                        continue;
                    drawOutline = true;
                }
            }
            if (!drawOutline && (flags & (ColrFace | SvgFace))) {
                FontGlyphImage glyph;
                if (flags & ColrFace)
                    glyph = paintGraphGlyph(face, indexes[i], device, anchor, color, aliased, false);
                if (glyph.status != FontGlyphImage::Rendered && (flags & SvgFace)) {
                    auto svgGlyph = paintGraphGlyph(face, indexes[i], device, anchor, color, aliased, true);
                    if (svgGlyph.status != FontGlyphImage::Missing)
                        glyph = std::move(svgGlyph);
                }
                if (glyph.status == FontGlyphImage::Unsupported)
                    return false;
                if (glyph.status == FontGlyphImage::Rendered) {
                    if (!glyph.image.isNull()) {
                        flushOutline();
                        layers.append({{}, glyph.image, QRectF(glyph.offset, glyph.image.size()), true});
                    }
                    continue;
                }
            }
            if (!drawOutline && (flags & SbitFaces) && !ppem.isEmpty()) {
                Sbit::Glyph glyph;
                if (flags & ColorSbitFace)
                    glyph = sbitGlyph(face, indexes[i], ppem, true, false);
                if (glyph.status == Sbit::Glyph::Missing && (flags & LegacySbitFace))
                    glyph = sbitGlyph(face, indexes[i], ppem, false, flags & BitmapOnlyFace);
                if (glyph.status == Sbit::Glyph::Unsupported)
                    return false;
                if (glyph.status == Sbit::Glyph::Decoded) {
                    if (!glyph.image.isNull()) {
                        flushOutline();
                        const auto scaling = QTransform::fromScale(face.pixelSize() / glyph.pixelsPerEm.width(),
                                                                   face.pixelSize() / glyph.pixelsPerEm.height());
                        auto image = glyph.image.format() == QImage::Format_Grayscale8 ? tinted(glyph.image, color) : glyph.image;
                        layers.append({{}, std::move(image),
                                       scaling.mapRect(QRectF(glyph.topLeft, glyph.image.size())).translated(anchor)});
                    }
                    continue;
                }
            }
            QGlyphRun single;
            single.setRawFont(face);
            single.setGlyphIndexes({indexes[i]});
            single.setPositions({positions[i]});
            if (!appendGlyphOutlines(outline, {single}, font, origin, device, false))
                return false;
        }
    }

    outline.addPath(decorations);
    flushOutline();
    QRectF inkBounds;
    for (const auto& layer : layers)
        inkBounds |= layer.bitmap.isNull() ? layer.outline.boundingRect()
            : (layer.deviceSpace ? layer.destination : device.mapRect(layer.destination));
    bounds = inkBounds.toAlignedRect();
    if (clip)
        bounds &= *clip;
    if (bounds.isEmpty())
        return true;

    constexpr int maxDimension = 4096;
    constexpr qint64 maxPixels = 4 * 1024 * 1024;
    if (bounds.width() > maxDimension || bounds.height() > maxDimension
        || qint64(bounds.width()) * bounds.height() > maxPixels)
        return false;
    image = QImage(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return false;
    image.fill(Qt::transparent);
    QPainter composite(&image);
    const auto local = QTransform::fromTranslate(-bounds.x(), -bounds.y());
    for (const auto& layer : layers) {
        if (!layer.bitmap.isNull()) {
            composite.setWorldTransform(layer.deviceSpace ? local : device * local);
            composite.setRenderHint(QPainter::SmoothPixmapTransform, !layer.deviceSpace);
            composite.drawImage(layer.destination, layer.bitmap);
        } else {
            const QRect area = bounds.intersected(layer.outline.boundingRect().toAlignedRect());
            if (area.isEmpty())
                continue;
            composite.setWorldTransform(local);
            composite.setRenderHint(QPainter::SmoothPixmapTransform, false);
            composite.drawImage(area.topLeft(), tinted(rasterizeOutline(layer.outline, area, aliased), color));
        }
    }
    composite.end();
    ++s_rasterDraws;
    return true;
}

bool paintColorRuns(QPainter& painter, const QList<QGlyphRun>& runs, const QFont& font,
                     const QPointF& origin, const QPainterPath& decorations, QRect clip)
{
    const auto device = painter.deviceTransform();
    if (!device.isAffine() || painter.pen().brush().style() != Qt::SolidPattern)
        return false;
    if (painter.hasClipping())
        clip &= device.mapRect(painter.clipBoundingRect()).toAlignedRect();
    QImage image;
    QRect bounds;
    if (!rasterizeColorRuns(runs, font, painter.pen().color(), origin, device, decorations, &clip, image, bounds))
        return false;
    if (!image.isNull()) {
        painter.save();
        painter.setWorldTransform(device.inverted() * painter.worldTransform());
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawImage(bounds.topLeft(), image);
        painter.restore();
    }
    return true;
}

bool paintTransformed(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic,
                      FontSelection selection)
{
    const QTransform transform = painter.deviceTransform();
    if (!transform.isInvertible())
        return true;
    const QFont font = rasterFont(painter, 1, selection);
    const auto shaped = shapeText(font, text, phonetic, baseline);
    const auto viewport = transform.mapRect(QRectF(painter.window())).toAlignedRect();
    if (hasSpecialGlyphs(shaped.runs)) {
        if (paintColorRuns(painter, shaped.runs, font, shaped.origin, shaped.decorations, viewport))
            return true;
        for (const auto& run : shaped.runs) {
            if (!drawGlyphRun(painter, shaped.origin, run))
                painter.drawGlyphRun(shaped.origin, run);
        }
        return paintOutline(painter, transform.map(shaped.decorations), transform, viewport,
                            font.styleStrategy() & QFont::NoAntialias);
    }
    return paintOutline(painter, textOutline(shaped, font, transform), transform, viewport,
                        font.styleStrategy() & QFont::NoAntialias);
}

// The integer origin does not enter the mask cache key. Glyphs quantize
// independently, so retain the fractional baseline until after shaping.
struct GlyphPosition {
    QPoint origin;
    QPointF fraction;

    explicit GlyphPosition(const QPointF& nativeBaseline)
        : origin(qFloor(nativeBaseline.x()), qFloor(nativeBaseline.y())),
          fraction(nativeBaseline - QPointF(origin))
    {}

    QString key() const
    {
        return QString::number(fraction.x(), 'g', 17) + QChar(',')
            + QString::number(fraction.y(), 'g', 17);
    }
};

QString coverageKey(const QFont& font, const QString& text, const GlyphPosition& position, bool phonetic)
{
    return font.key() + QChar('|') + QString::number(int(font.styleStrategy())) + QChar('|')
        + QString::number(AppFonts::smoothing()) + QChar('|') + position.key() + (phonetic ? QStringLiteral("|ipa|") : QStringLiteral("||")) + text;
}

QImage positionedCoverage(const QFont& font, const QString& text, const GlyphPosition& position,
                          QPoint* offset, bool phonetic, const QString& key);

bool paintRaster(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic,
                 FontSelection selection)
{
    const auto transform = painter.deviceTransform();
    if (transform.type() > QTransform::TxScale || transform.m11() <= 0
        || !qFuzzyCompare(transform.m11(), transform.m22())
        || painter.pen().brush().style() != Qt::SolidPattern)
        return paintTransformed(painter, baseline, text, phonetic, selection);
    const QFont font = rasterFont(painter, transform.m11(), selection);
    const GlyphPosition position(transform.map(baseline));
    const QColor ink = painter.pen().color();
    const QString maskKey = coverageKey(font, text, position, phonetic);
    const QString key = QString::number(ink.rgba(), 16) + QChar('|') + maskKey;
    struct ColoredMask { QImage image; QPoint offset; };
    static thread_local QCache<QString, ColoredMask> colored(4 * 1024);
    const ColoredMask* entry = colored.object(key);
    std::unique_ptr<ColoredMask> oversized;
    if (!entry) {
        QPoint offset;
        const QImage mask = positionedCoverage(font, text, position, &offset, phonetic, maskKey);
        if (mask.isNull())
            return paintTransformed(painter, baseline, text, phonetic, selection);
        auto created = std::make_unique<ColoredMask>(ColoredMask{tinted(mask, ink), offset});
        entry = created.get();
        const int cost = qMax(1, int((entry->image.sizeInBytes() + key.size() * sizeof(QChar) + 1023) / 1024));
        if (cost > colored.maxCost()) oversized = std::move(created);
        else colored.insert(key, created.release(), cost);
    }
    const QPoint origin = position.origin + entry->offset;
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QRectF(transform.inverted().map(QPointF(origin)), QSizeF(entry->image.size()) / transform.m11()), entry->image);
    painter.restore();
    ++s_rasterDraws;
    return true;
}

QImage positionedCoverage(const QFont& font, const QString& text, const GlyphPosition& position,
                          QPoint* offset, bool phonetic, const QString& key)
{
    struct Glyph { QImage mask; QPoint offset; };
    static thread_local QCache<QString, Glyph> cache(8 * 1024);
    if (const auto* glyph = cache.object(key)) {
        if (offset) *offset = glyph->offset;
        return glyph->mask;
    }
    const auto shaped = shapeText(font, text, phonetic, position.fraction);
    if (hasSpecialGlyphs(shaped.runs)) {
        if (offset)
            *offset = {};
        const auto cost = qMax<qsizetype>(1, (key.size() * sizeof(QChar) + 1023) / 1024);
        if (cost <= cache.maxCost())
            cache.insert(key, new Glyph{}, cost);
        return {};
    }
    const QPainterPath outline = textOutline(shaped, font);
    const QRect bounds = outline.boundingRect().toAlignedRect().adjusted(-2,-2,2,2);
    if (offset)
        *offset = bounds.topLeft();
    if (bounds.isEmpty() || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return {};
    QImage result = rasterizeOutline(outline, bounds, font.styleStrategy() & QFont::NoAntialias);
    const int cost = qMax(1, int((result.sizeInBytes() + key.size() * sizeof(QChar) + 1023) / 1024));
    if (cost <= cache.maxCost())
        cache.insert(key, new Glyph{result, bounds.topLeft()}, cost);
    return result;
}
}

#ifdef QT_TESTLIB_LIB
QImage rasterizeOutlineForTest(const QPainterPath& outline, const QRect& bounds)
{
    return rasterizeOutline(outline, bounds, false);
}
QImage rasterizeSvgOutlineForTest(const QPainterPath& outline, const QRect& bounds, bool aliased)
{
    return rasterizeSvgOutline(outline, bounds, aliased);
}
#endif

bool drawGlyphRun(QPainter& painter, const QPointF& baseline, const QGlyphRun& run)
{
    const QTransform device = painter.deviceTransform();
    if (!device.isInvertible())
        return true;

    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    const QFont font = painter.font();
    const qreal dpr = painter.device()->devicePixelRatioF();
    const auto viewport = QTransform::fromScale(dpr, dpr).mapRect(QRectF(painter.viewport())).toAlignedRect();
    if (glyphFaceFlags(run.rawFont()))
        return paintColorRuns(painter, {run}, font, baseline, {}, viewport);
    if (!appendGlyphOutlines(outline, {run}, font, baseline, device, true))
        return false;
    return paintOutline(painter, device.map(outline), device, viewport, font.styleStrategy() & QFont::NoAntialias);
}

bool rasterizeGlyphRuns(const QList<QGlyphRun>& runs, const QFont& font, const QColor& color,
                       const QPointF& offset, qreal scale, QImage& image, QRect& bounds)
{
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    const QTransform device = QTransform::fromScale(scale, scale);
    if (hasSpecialGlyphs(runs))
        return rasterizeColorRuns(runs, font, color, offset, device, {}, nullptr, image, bounds);
    if (!appendGlyphOutlines(outline, runs, font, offset, device, true))
        return false;
    if (outline.isEmpty())
        return true;

    outline = device.map(outline);
    bounds = outline.boundingRect().toAlignedRect();
    constexpr int maximumDimension = 2048;
    if (bounds.width() > maximumDimension || bounds.height() > maximumDimension
        || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return false;

    const bool aliased = font.styleStrategy() & QFont::NoAntialias;
    const auto mask = rasterizeOutline(outline, bounds, aliased);
    if (mask.isNull())
        return false;
    image = tinted(mask, color);
    if (image.isNull())
        return false;
    ++s_rasterDraws;
    return true;
}

void setEnabled(bool enabled) { s_enabled = enabled; }
bool enabled() { return s_enabled; }

QImage coverage(const QFont& font, const QString& text, QPoint* offset, bool phonetic)
{
    QFont applicationFont(font);
    applicationFont.setFamily(AppFonts::family());
    applicationFont.setHintingPreference(QFont::PreferNoHinting);
    const GlyphPosition origin{QPointF{}};
    return positionedCoverage(applicationFont, text, origin, offset, phonetic,
                              coverageKey(applicationFont, text, origin, phonetic));
}

QRectF phoneticBounds(const QFont& font, const QString& text)
{
    static thread_local QCache<QString, QRectF> cache(128);
    const QString key = font.key() + QChar('|') + text;
    if (const auto* value = cache.object(key)) return *value;
    QTextLayout layout(text, font, const_cast<QImage*>(&metricDevice()));
    if (!applyPhoneticFaces(layout, font, text)) return QFontMetricsF(font).tightBoundingRect(text);
    layout.beginLayout();
    const QTextLine line = layout.createLine();
    layout.endLayout();
    qreal left = 0, top = 0, right = 0, bottom = 0;
    if (line.isValid()) {
        for (const auto& run : layout.glyphRuns()) {
            const auto indexes = run.glyphIndexes();
            const auto positions = run.positions();
            const auto advances = run.rawFont().advancesForGlyphIndexes(indexes);
            for (qsizetype i = 0; i < indexes.size(); ++i) {
                if (advances[i].x() == 0) continue;
                const QRectF glyph = run.rawFont().boundingRect(indexes[i]);
                const QPointF origin = positions[i] - QPointF(0, line.ascent());
                left = qMin(left, origin.x() + glyph.x());
                top = qMin(top, origin.y() + glyph.y());
                // Match Qt's tight metric edge rounding; coverage itself remains fractional.
                right = qMax(right, qCeil(origin.x() + glyph.x()) + glyph.width());
                bottom = qMax(bottom, qCeil(origin.y() + glyph.y()) + glyph.height());
            }
        }
    }
    const QRectF bounds(left, top, right-left, bottom-top);
    const int cost = qMax(1, int((sizeof(QRectF) + key.size()*sizeof(QChar) + 1023)/1024));
    if (cost <= cache.maxCost()) cache.insert(key, new QRectF(bounds), cost);
    return bounds;
}

bool draw(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic,
          FontSelection selection)
{
    if (text.isEmpty() || painter.pen().style() == Qt::NoPen) return true;
    if (auto* device = AppText::PaintDevice::forPainter(painter))
        return device->drawText(painter, baseline, text, phonetic);
    if (enabled() && s_activeRenderer && s_activeRenderer->paint(painter, baseline, text, phonetic, selection))
        return true;
    return paintRaster(painter, baseline, text, phonetic, selection);
}

quint64 rasterDrawCount() { return s_rasterDraws; }

void Renderer::begin(QPaintDevice* device, const QSize& nativeSize)
{
    m_device = device;
    m_nativeSize = nativeSize;
    s_activeRenderer = this;
}

void Renderer::end()
{
    s_activeRenderer = nullptr;
    m_device = nullptr;
}

Renderer::Mask::~Mask()
{
    // LRU removal happens while the owner's GL context is current. A lost
    // context has already released its textures.
    auto* context = QOpenGLContext::currentContext();
    if (texture && context && context == owner)
        context->extraFunctions()->glDeleteTextures(1, &texture);
}

void Renderer::clear()
{
    auto* context = QOpenGLContext::currentContext();
    if (!context)
        return;
    m_masks.clear();
    auto* gl = context->extraFunctions();
    if (m_vertexBuffer)
        gl->glDeleteBuffers(1, &m_vertexBuffer);
    m_vertexBuffer = 0;
    m_shader.reset();
}

bool Renderer::paint(QPainter& painter, const QPointF& baseline, const QString& text, bool phonetic,
                     FontSelection selection)
{
    if (painter.device() != m_device || !QOpenGLContext::currentContext()
        || painter.pen().brush().style() != Qt::SolidPattern
        || painter.compositionMode() != QPainter::CompositionMode_SourceOver
        || (painter.hasClipping() && painter.clipPath().elementCount() > 5))
        return false;
    const auto transform = painter.deviceTransform();
    if (transform.type() > QTransform::TxScale || transform.m11() <= 0
        || !qFuzzyCompare(transform.m11(), transform.m22()))
        return false;
    const QFont font = rasterFont(painter, transform.m11(), selection);
    const GlyphPosition position(transform.map(baseline));
    const QString key = coverageKey(font, text, position, phonetic);
    Mask* mask = m_masks.object(key);
    std::unique_ptr<Mask> newMask;
    qsizetype cost = 0;
    if (!mask) {
        newMask = std::make_unique<Mask>();
        newMask->pixels = positionedCoverage(font, text, position, &newMask->offset, phonetic, key);
        if (newMask->pixels.isNull())
            return false;
        newMask->size = newMask->pixels.size();
        cost = qMax<qsizetype>(1, (newMask->pixels.sizeInBytes() + key.size() * sizeof(QChar) + 1023) / 1024);
        if (cost > m_masks.maxCost())
            return false;
        mask = newMask.get();
    }
    const QPoint origin = position.origin + mask->offset;
    const QRect destination(origin, mask->size);
    QRect clip(QPoint(), m_nativeSize);
    if (painter.hasClipping())
        clip &= transform.mapRect(painter.clipBoundingRect()).toAlignedRect();
    if (!clip.intersects(destination))
        return true;

    const QColor color = painter.pen().color();
    const float opacity = float(color.alphaF() * painter.opacity());
    painter.beginNativePainting();
    auto* context = QOpenGLContext::currentContext();
    auto* gl = context->extraFunctions();
    if (!m_shader) {
        m_shader = std::make_unique<QOpenGLShaderProgram>();
        const char* vertex = R"(
            #version 120
            attribute vec2 position;
            uniform vec2 viewport;
            uniform vec4 rectangle;
            varying vec2 uv;
            void main() {
                uv = position;
                vec2 pixel = rectangle.xy + position * rectangle.zw;
                gl_Position = vec4(pixel.x / viewport.x * 2.0 - 1.0,
                                   1.0 - pixel.y / viewport.y * 2.0, 0, 1);
            }
        )";
        const char* fragment = R"(
            #version 120
            varying vec2 uv;
            uniform sampler2D maskTexture;
            uniform vec4 ink;
            void main() {
                float alpha = texture2D(maskTexture, uv).r * ink.a;
                gl_FragColor = vec4(ink.rgb * alpha, alpha);
            }
        )";
        m_shader->bindAttributeLocation("position", 0);
        if (!m_shader->addCacheableShaderFromSourceCode(QOpenGLShader::Vertex, vertex)
            || !m_shader->addCacheableShaderFromSourceCode(QOpenGLShader::Fragment, fragment)
            || !m_shader->link()) {
            RenderDiagnostics::write("text.grayscale.failed", m_shader->log(), 10000);
            m_shader.reset();
            painter.endNativePainting();
            return false;
        }
        // 链接后缓存位置，避免每个字串和每个颜色通道重复查询驱动。
        m_viewportLocation = m_shader->uniformLocation("viewport");
        m_rectangleLocation = m_shader->uniformLocation("rectangle");
        m_maskTextureLocation = m_shader->uniformLocation("maskTexture");
        m_inkLocation = m_shader->uniformLocation("ink");
        gl->glGenBuffers(1, &m_vertexBuffer);
        gl->glBindBuffer(GL_ARRAY_BUFFER, m_vertexBuffer);
        const float vertices[] = {0,0, 1,0, 0,1, 1,1};
        gl->glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
        gl->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        gl->glEnableVertexAttribArray(0);
    }
    if (newMask) {
        newMask->owner = context;
        // Evict the least recently used textures individually in native mode.
        m_masks.insert(key, newMask.release(), cost);
    }
    gl->glActiveTexture(GL_TEXTURE0);
    if (!mask->texture) {
        gl->glGenTextures(1, &mask->texture);
        gl->glBindTexture(GL_TEXTURE_2D, mask->texture);
        PixelTransferScope transfer(gl, true);
        gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8, mask->pixels.width(), mask->pixels.height(),
                         0, GL_LUMINANCE, GL_UNSIGNED_BYTE, mask->pixels.constBits());
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        // 纹理上传是同步消费客户端像素，后续绘制只保留尺寸和 GPU 纹理。
        mask->pixels = {};
    } else {
        gl->glBindTexture(GL_TEXTURE_2D, mask->texture);
    }
    gl->glBindBuffer(GL_ARRAY_BUFFER, m_vertexBuffer);
    gl->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    gl->glEnableVertexAttribArray(0);
    m_shader->bind();
    m_shader->setUniformValue(m_viewportLocation, QVector2D(m_nativeSize.width(), m_nativeSize.height()));
    m_shader->setUniformValue(m_rectangleLocation, QVector4D(destination.x(), destination.y(), destination.width(), destination.height()));
    m_shader->setUniformValue(m_maskTextureLocation, 0);
    m_shader->setUniformValue(m_inkLocation, QVector4D(color.redF(), color.greenF(), color.blueF(), opacity));
    gl->glViewport(0, 0, m_nativeSize.width(), m_nativeSize.height());
    gl->glDisable(GL_DEPTH_TEST);
    gl->glDisable(GL_STENCIL_TEST);
    gl->glEnable(GL_SCISSOR_TEST);
    gl->glScissor(clip.x(), m_nativeSize.height() - clip.bottom() - 1, clip.width(), clip.height());
    gl->glEnable(GL_BLEND);
    gl->glBlendEquation(GL_FUNC_ADD);
    gl->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // Grayscale coverage uses one premultiplied source-over pass.
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisableVertexAttribArray(0);
    gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
    m_shader->release();
    painter.endNativePainting();
    return true;
}
}
