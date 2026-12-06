#include "rendering/truetypeoutline.h"
#include "rendering/sbixglyph.h"
#include "rendering/sfnttable.h"
#include "rendering/sfntvariation.h"

#include <QCache>
#include <QDir>
#include <QRawFont>
#include <QVarLengthArray>
#include <QtEndian>
#include <private/qfontengine_p.h>
#include <private/qrawfont_p.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace TrueTypeOutline {
namespace {

using Sfnt::Table;

struct FaceTables {
    QByteArray loca, hmtx, memoryGlyphs, gvar;
    QList<qreal> coordinates;
    qsizetype variationStart = 0, sharedTuples = 0;
    int sharedTupleCount = 0, variationOffsetSize = 0;
    bool hasActiveVariations = false, hasHvar = false, hasHinting = false;
    std::unique_ptr<Sbix::MappedTable> mappedGlyphs;
    QRawFont emFont;
    QByteArray compatibility;
    int count = 0, units = 0, metricsCount = 0;
    bool longOffsets = false;

    QByteArrayView glyf() const { return mappedGlyphs ? mappedGlyphs->data() : QByteArrayView(memoryGlyphs); }

    quint32 offset(quint32 glyph) const
    {
        const Table table{loca};
        return longOffsets ? table.u32(glyph * 4) : quint32(table.u16(glyph * 2)) * 2;
    }

    quint32 variationOffset(quint32 glyph) const
    {
        const Table table{gvar};
        const auto at = 20 + glyph * variationOffsetSize;
        return variationOffsetSize == 4 ? table.u32(at) : quint32(table.u16(at)) * 2;
    }

    int advance(quint32 glyph) const
    {
        return Table{hmtx}.u16(qMin(glyph, quint32(metricsCount - 1)) * 4);
    }

    int bearing(quint32 glyph) const
    {
        const Table table{hmtx};
        const auto longCount = quint32(metricsCount);
        return table.s16(glyph < longCount ? glyph * 4 + 2 : longCount * 4 + (glyph - longCount) * 2);
    }
};

std::unique_ptr<FaceTables> loadTables(const QRawFont& font, const QFontEngine& engine,
                                       const QFontEngine::FaceId& id)
{
    const auto size = [&engine](const char (&tag)[5]) {
        uint length = 0;
        return engine.getSfntTableData(qFromBigEndian<quint32>(tag), nullptr, &length) ? length : 0;
    };
    auto data = std::make_unique<FaceTables>();
    const uint glyfSize = size("glyf");
    const uint gvarSize = size("gvar");
    const uint fvarSize = size("fvar");
    data->hasHinting = size("fpgm") || size("prep");
    if (!glyfSize || (data->hasHinting && !gvarSize) || gvarSize > 24 * 1024 * 1024 || fvarSize > 1024 * 1024
        || size("avar") > 1024 * 1024 || size("loca") > 256 * 1024 || size("hmtx") > 256 * 1024)
        return data;

    const auto head = font.fontTable("head");
    const auto hhea = font.fontTable("hhea");
    const auto maxp = font.fontTable("maxp");
    const Table header{head}, horizontal{hhea}, profile{maxp};
    if (!header.contains(0, 54) || !horizontal.contains(0, 36) || !profile.contains(0, 6)
        || profile.u32(0) != 0x00010000 || header.u32(12) != 0x5f0f3cf5 || header.s16(52))
        return data;
    const int format = header.s16(50);
    const int units = header.u16(18);
    const int count = profile.u16(4);
    const int metricsCount = horizontal.u16(34);
    if (format < 0 || format > 1 || units < 16 || units > 16384 || !count
        || !metricsCount || metricsCount > count)
        return data;

    data->loca = font.fontTable("loca");
    data->hmtx = font.fontTable("hmtx");
    if (data->loca.size() < (count + 1) * (format ? 4 : 2)
        || data->hmtx.size() < metricsCount * 4 + (count - metricsCount) * 2)
        return std::make_unique<FaceTables>();
    data->longOffsets = format == 1;
    if (data->offset(count) > glyfSize)
        return std::make_unique<FaceTables>();

    const QString filename = QFile::decodeName(id.filename);
    if (QDir::isAbsolutePath(filename) && !filename.startsWith(QLatin1Char(':'))) {
        auto mapping = std::make_unique<Sbix::MappedTable>(filename, id.index, "glyf");
        if (mapping->data().size() == glyfSize)
            data->mappedGlyphs = std::move(mapping);
    }
    if (!data->mappedGlyphs) {
        if (glyfSize > 24 * 1024 * 1024)
            return std::make_unique<FaceTables>();
        data->memoryGlyphs = font.fontTable("glyf");
        if (data->memoryGlyphs.size() != glyfSize)
            return std::make_unique<FaceTables>();
    }
    data->hasHvar = size("HVAR");
    if (gvarSize || fvarSize) {
        data->gvar = font.fontTable("gvar");
        data->coordinates = SfntVariation::readVariationCoordinates(font);
        const Table gvar{data->gvar};
        const auto axes = data->coordinates.size();
        if (!axes || axes > 64 || !gvar.contains(0, 20) || gvar.u32(0) != 0x00010000
            || gvar.u16(4) != axes || gvar.u16(12) != count || (gvar.u16(14) & ~1))
            return std::make_unique<FaceTables>();
        data->variationStart = gvar.u32(16);
        data->variationOffsetSize = (gvar.u16(14) & 1) ? 4 : 2;
        data->sharedTupleCount = gvar.u16(6);
        data->sharedTuples = gvar.u32(8);
        const auto offsetsEnd = 20 + (count + 1) * data->variationOffsetSize;
        if (!gvar.contains(0, offsetsEnd) || data->variationStart < offsetsEnd
            || !gvar.contains(data->variationStart, data->variationOffset(count))
            || (data->sharedTupleCount && (data->sharedTuples < offsetsEnd
                || !gvar.contains(data->sharedTuples, data->sharedTupleCount * axes * 2)
                || data->sharedTuples + data->sharedTupleCount * axes * 2 > data->variationStart)))
            return std::make_unique<FaceTables>();
        data->hasActiveVariations = std::any_of(data->coordinates.cbegin(), data->coordinates.cend(),
                                                [](qreal value) { return value != 0; });
    }
    data->count = count;
    data->units = units;
    data->metricsCount = metricsCount;
    return data;
}

struct Point {
    qint32 x = 0, y = 0;
    bool onCurve = false;
};

struct Outline {
    QVarLengthArray<Point, 128> points;
    QVarLengthArray<int, 16> ends;
    int componentsLeft = 1024;
    qint64 variationWorkLeft = 1024 * 1024;
};

constexpr int pointLimit = 16384;
constexpr qint32 coordinateLimit = 1 << 26;

// Preserve the 26.6 coordinates used by the existing unhinted Qt layout.
// Signed multiply rounding is also used for composite matrices.
qint64 fixedMultiply(qint64 coordinate, qint64 scale)
{
    const qint64 value = coordinate * scale;
    return (value + 32768 - (value < 0)) >> 16;
}

bool decodeAxis(Table glyph, qsizetype& at, Outline& outline, qsizetype first,
                const QVarLengthArray<quint8, 128>& flags, bool vertical)
{
    const int shortFlag = vertical ? 4 : 2;
    const int positiveOrSame = vertical ? 32 : 16;
    qint32 coordinate = 0;
    for (qsizetype i = 0; i < flags.size(); ++i) {
        const auto flag = flags.at(i);
        if (flag & shortFlag) {
            if (!glyph.contains(at, 1))
                return false;
            const int magnitude = glyph.u8(at++);
            coordinate += flag & positiveOrSame ? magnitude : -magnitude;
        } else if (!(flag & positiveOrSame)) {
            if (!glyph.contains(at, 2))
                return false;
            coordinate += glyph.s16(at);
            at += 2;
        }
        if (coordinate < -32768 || coordinate > 32767)
            return false;
        auto& point = outline.points[first + i];
        (vertical ? point.y : point.x) = coordinate * 64;
    }
    return true;
}

bool simpleGlyph(Table glyph, int contourCount, Outline& outline)
{
    if (!contourCount)
        return true;
    const int first = int(outline.points.size());
    const int instructions = 10 + 2 * contourCount;
    if (!glyph.contains(10, 2 * contourCount + 2) || glyph.u16(instructions))
        return false;
    int last = -1;
    for (int i = 0; i < contourCount; ++i) {
        const int end = glyph.u16(10 + 2 * i);
        if (end <= last || end >= pointLimit - first)
            return false;
        outline.ends.append(first + end);
        last = end;
    }
    QVarLengthArray<quint8, 128> flags;
    const int count = last + 1;
    flags.reserve(count);
    qsizetype at = instructions + 2;
    while (flags.size() < count) {
        if (!glyph.contains(at, 1))
            return false;
        const auto flag = glyph.u8(at++);
        int repeat = 1;
        if (flag & 8) {
            if (!glyph.contains(at, 1))
                return false;
            repeat += glyph.u8(at++);
        }
        if (repeat > count - flags.size())
            return false;
        for (int i = 0; i < repeat; ++i)
            flags.append(flag);
    }
    outline.points.resize(first + count);
    for (int i = 0; i < count; ++i)
        outline.points[first + i].onCurve = flags.at(i) & 1;
    return decodeAxis(glyph, at, outline, first, flags, false)
        && decodeAxis(glyph, at, outline, first, flags, true);
}

enum ComponentFlag {
    WordArguments = 0x0001, XYArguments = 0x0002, GridOffset = 0x0004,
    UniformScale = 0x0008, MoreComponents = 0x0020, SeparateScale = 0x0040,
    MatrixScale = 0x0080, HasInstructions = 0x0100, UseMetrics = 0x0200,
    ScaledOffset = 0x0800, UnscaledOffset = 0x1000
};

struct Component {
    int flags = 0;
    quint16 glyph = 0;
    int x = 0, y = 0;
    int xx = 65536, xy = 0, yx = 0, yy = 65536;
};

std::optional<Component> readComponent(Table glyph, qsizetype& at)
{
    if (!glyph.contains(at, 4))
        return {};
    Component part;
    part.flags = glyph.u16(at);
    part.glyph = glyph.u16(at + 2);
    at += 4;
    const bool words = part.flags & WordArguments;
    const bool offsets = part.flags & XYArguments;
    const int width = words ? 2 : 1;
    if (!glyph.contains(at, width * 2))
        return {};
    const auto argument = [&](qsizetype offset) -> int {
        if (words) return offsets ? glyph.s16(offset) : glyph.u16(offset);
        return offsets ? qint8(glyph.u8(offset)) : glyph.u8(offset);
    };
    part.x = argument(at);
    part.y = argument(at + width);
    at += width * 2;

    const int transform = part.flags & (UniformScale | SeparateScale | MatrixScale);
    if (!transform)
        return part;
    const int length = transform == UniformScale ? 2 : transform == SeparateScale ? 4
                     : transform == MatrixScale ? 8 : 0;
    if (!length || !glyph.contains(at, length))
        return {};
    part.xx = glyph.s16(at) * 4;
    part.yy = transform == UniformScale ? part.xx : glyph.s16(at + length - 2) * 4;
    if (transform == MatrixScale) {
        part.yx = glyph.s16(at + 2) * 4;
        part.xy = glyph.s16(at + 4) * 4;
    }
    at += length;
    return part;
}

bool placeComponent(Outline& outline, int parent, int first, const Component& part)
{
    for (qsizetype i = first; i < outline.points.size(); ++i) {
        auto& point = outline.points[i];
        const auto x = fixedMultiply(point.x, part.xx) + fixedMultiply(point.y, part.xy);
        const auto y = fixedMultiply(point.x, part.yx) + fixedMultiply(point.y, part.yy);
        if (std::abs(x) > coordinateLimit || std::abs(y) > coordinateLimit)
            return false;
        point.x = qint32(x);
        point.y = qint32(y);
    }

    qint64 dx = qint64(part.x) * 64;
    qint64 dy = qint64(part.y) * 64;
    if (!(part.flags & XYArguments)) {
        if (part.x >= first - parent || part.y >= outline.points.size() - first)
            return false;
        const auto& base = outline.points.at(parent + part.x);
        const auto& attached = outline.points.at(first + part.y);
        dx = qint64(base.x) - attached.x;
        dy = qint64(base.y) - attached.y;
    } else if (part.flags & ScaledOffset) {
        if (part.flags & UnscaledOffset)
            return false;
        dx = fixedMultiply(dx, qRound64(std::hypot(part.xx, part.xy)));
        dy = fixedMultiply(dy, qRound64(std::hypot(part.yy, part.yx)));
    }
    if ((part.flags & (XYArguments | GridOffset)) == (XYArguments | GridOffset)
        && (dx % 64 || dy % 64))
        return false;

    for (qsizetype i = first; i < outline.points.size(); ++i) {
        auto& point = outline.points[i];
        const qint64 x = point.x + dx, y = point.y + dy;
        if (std::abs(x) > coordinateLimit || std::abs(y) > coordinateLimit)
            return false;
        point.x = qint32(x);
        point.y = qint32(y);
    }
    return true;
}

using PointNumbers = QVarLengthArray<int, 128>;
using PointDeltas = QVarLengthArray<QPointF, 128>;

bool readPointNumbers(Table bytes, qsizetype& offset, int limit, PointNumbers& points)
{
    if (!bytes.contains(offset, 1))
        return false;
    int count = bytes.u8(offset++);
    if (count & 0x80) {
        if (!bytes.contains(offset, 1))
            return false;
        count = ((count & 0x7f) << 8) | bytes.u8(offset++);
    }
    if (count > limit)
        return false;
    points.reserve(count);
    int point = 0;
    while (points.size() < count) {
        if (!bytes.contains(offset, 1))
            return false;
        const auto control = bytes.u8(offset++);
        const int run = (control & 0x7f) + 1;
        const int width = (control & 0x80) ? 2 : 1;
        if (run > count - points.size() || !bytes.contains(offset, run * width))
            return false;
        for (int i = 0; i < run; ++i) {
            const int step = width == 2 ? bytes.u16(offset) : bytes.u8(offset);
            point += step;
            if (point >= limit || (!step && !points.isEmpty()))
                return false;
            points.append(point);
            offset += width;
        }
    }
    return true;
}

bool readPointDeltas(Table bytes, qsizetype& offset, PointDeltas& deltas,
                     const PointNumbers& points, bool vertical)
{
    const auto count = points.isEmpty() ? deltas.size() : points.size();
    for (qsizetype index = 0; index < count;) {
        if (!bytes.contains(offset, 1))
            return false;
        const auto control = bytes.u8(offset++);
        const int run = (control & 0x3f) + 1;
        const int width = (control & 0x80) ? 0 : (control & 0x40) ? 2 : 1;
        if (run > count - index || !bytes.contains(offset, run * width))
            return false;
        if (!width) {
            index += run;
            continue;
        }
        for (int i = 0; i < run; ++i, ++index) {
            const int value = width == 2 ? bytes.s16(offset) : qint8(bytes.u8(offset));
            auto& delta = deltas[points.isEmpty() ? index : points.at(index)];
            (vertical ? delta.ry() : delta.rx()) = value;
            offset += width;
        }
    }
    return true;
}

qreal tupleScalar(const QList<qreal>& coordinates, Table peaks, qsizetype peakOffset,
                  Table tuple, qsizetype bounds)
{
    const qsizetype axisBytes = coordinates.size() * 2;
    qreal scalar = 1;
    for (qsizetype i = 0; i < coordinates.size(); ++i) {
        const auto coordinate = coordinates.at(i);
        const int peak = peaks.s16(peakOffset + 2 * i);
        if (!peak || coordinate == peak)
            continue;
        if (bounds) {
            const int lower = tuple.s16(bounds + 2 * i);
            const int upper = tuple.s16(bounds + axisBytes + 2 * i);
            if (lower > peak || peak > upper || (lower < 0 && upper > 0))
                continue;
            if (coordinate <= lower || coordinate >= upper)
                return 0;
            const int edge = coordinate < peak ? lower : upper;
            scalar *= (coordinate - edge) / (peak - edge);
        } else {
            if (!coordinate || (coordinate < 0) != (peak < 0) || qAbs(coordinate) > qAbs(peak))
                return 0;
            scalar *= coordinate / peak;
        }
    }
    return scalar;
}

qreal inferDelta(qint32 coordinate, qint32 a, qint32 b, qreal first, qreal last)
{
    if (a == b)
        return first == last ? first : 0;
    const auto fraction = qBound(0.0, qreal(coordinate - a) / (b - a), 1.0);
    return first + fraction * (last - first);
}

void interpolateDeltas(PointDeltas& deltas, const PointNumbers& touched,
                       const Outline& outline, int first, int firstContour)
{
    qsizetype index = 0;
    int start = 0;
    for (qsizetype contour = firstContour; contour < outline.ends.size(); ++contour) {
        const int end = outline.ends.at(contour) - first;
        const auto firstTouch = index;
        while (index < touched.size() && touched.at(index) <= end)
            ++index;
        if (index > firstTouch) {
            for (auto j = firstTouch; j < index; ++j) {
                const int a = touched.at(j), b = touched.at(j + 1 == index ? firstTouch : j + 1);
                const auto& pa = outline.points.at(first + a);
                const auto& pb = outline.points.at(first + b);
                const auto da = deltas.at(a), db = deltas.at(b);
                const auto next = [start, end](int point) { return point == end ? start : point + 1; };
                for (int p = next(a); p != b; p = next(p)) {
                    const auto& point = outline.points.at(first + p);
                    deltas[p] = QPointF(inferDelta(point.x, pa.x, pb.x, da.x(), db.x()),
                                        inferDelta(point.y, pa.y, pb.y, da.y(), db.y()));
                }
            }
        }
        start = end + 1;
    }
}

std::optional<PointDeltas> glyphDeltas(const FaceTables& tables, quint32 id, int pointCount,
                                       qint64& workLeft, const Outline* outline = nullptr,
                                       int first = 0, int firstContour = 0)
{
    if (!tables.hasActiveVariations)
        return PointDeltas{};
    const auto begin = tables.variationOffset(id), end = tables.variationOffset(id + 1);
    const Table gvar{tables.gvar};
    if (end < begin || !gvar.contains(tables.variationStart + begin, end - begin))
        return {};
    if (begin == end)
        return PointDeltas{};
    const auto count = pointCount + 4;
    const Table glyph{gvar.bytes.sliced(tables.variationStart + begin, end - begin)};
    if (!glyph.contains(0, 4) || !glyph.contains(glyph.u16(2), 0) || glyph.u16(2) < 4)
        return {};
    const auto tupleData = glyph.u16(2);
    const Table headers{glyph.bytes.first(tupleData)};
    qsizetype data = tupleData, header = 4;
    const int tupleCount = glyph.u16(0) & 0x0fff;
    const bool shared = glyph.u16(0) & 0x8000;
    PointNumbers sharedPoints;
    if (shared && !readPointNumbers(glyph, data, count, sharedPoints))
        return {};

    PointDeltas result;
    const qsizetype axisBytes = 2 * tables.coordinates.size();
    for (int tuple = 0; tuple < tupleCount; ++tuple) {
        if (!headers.contains(header, 4))
            return {};
        const int length = headers.u16(header);
        const int flags = headers.u16(header + 2);
        const bool embedded = flags & 0x8000, intermediate = flags & 0x4000;
        const bool privatePoints = flags & 0x2000;
        header += 4;
        const auto headerSize = axisBytes * (int(embedded) + 2 * int(intermediate));
        if (!headers.contains(header, headerSize) || !glyph.contains(data, length))
            return {};
        const int sharedIndex = flags & 0x0fff;
        if (!embedded && sharedIndex >= tables.sharedTupleCount)
            return {};
        const auto scalar = tupleScalar(tables.coordinates, embedded ? headers : gvar,
            embedded ? header : tables.sharedTuples + sharedIndex * axisBytes,
            headers, intermediate ? header + int(embedded) * axisBytes : 0);
        header += headerSize;
        const Table serialized{glyph.bytes.sliced(data, length)};
        data += length;
        if (scalar == 0)
            continue;
        workLeft -= count;
        if (workLeft < 0)
            return {};

        qsizetype offset = 0;
        PointNumbers localPoints;
        if (privatePoints && !readPointNumbers(serialized, offset, count, localPoints))
            return {};
        const auto& points = privatePoints ? localPoints : sharedPoints;
        PointDeltas deltas(count, QPointF{});
        if (!readPointDeltas(serialized, offset, deltas, points, false)
            || !readPointDeltas(serialized, offset, deltas, points, true))
            return {};
        if (outline && !points.isEmpty())
            interpolateDeltas(deltas, points, *outline, first, firstContour);
        if (result.isEmpty()) {
            result.resize(count);
            std::fill(result.begin(), result.end(), QPointF{});
        }
        for (int i = 0; i < count; ++i)
            result[i] += deltas.at(i) * scalar;
    }
    return result;
}

std::optional<Table> glyphBytes(const FaceTables& tables, quint32 id)
{
    if (id >= quint32(tables.count))
        return {};
    const quint32 begin = tables.offset(id), end = tables.offset(id + 1);
    const auto all = tables.glyf();
    if (end < begin || end > quint32(all.size()) || (end != begin && end - begin < 10))
        return {};
    return Table{all.sliced(begin, end - begin)};
}

bool readComponents(Table glyph, QVarLengthArray<Component, 8>& components, qsizetype& at)
{
    do {
        const auto part = readComponent(glyph, at);
        if (!part || components.size() >= 1024)
            return false;
        components.append(*part);
    } while (components.last().flags & MoreComponents);
    return true;
}

std::optional<int> variedAdvance(const FaceTables& tables, quint32 id, int depth, qint64& workLeft)
{
    const auto glyph = glyphBytes(tables, id);
    if (!glyph || depth > 16)
        return {};
    const int contours = glyph->bytes.isEmpty() ? 0 : glyph->s16(0);
    int pointCount = 0;
    if (contours == -1) {
        QVarLengthArray<Component, 8> parts;
        qsizetype at = 10;
        if (!readComponents(*glyph, parts, at))
            return {};
        for (auto i = parts.size(); i > 0; --i) {
            const auto& part = parts.at(i - 1);
            if (part.flags & UseMetrics)
                return variedAdvance(tables, part.glyph, depth + 1, workLeft);
        }
        pointCount = int(parts.size());
    } else if (contours > 0 && glyph->contains(10, contours * 2)) {
        pointCount = glyph->u16(8 + contours * 2) + 1;
    } else if (contours != 0) {
        return {};
    }
    if (pointCount > pointLimit)
        return {};
    const auto deltas = glyphDeltas(tables, id, pointCount, workLeft);
    if (!deltas)
        return {};
    const int base = tables.advance(id);
    if (deltas->isEmpty())
        return base;
    // The existing layout uses the device-independent advance rounded to design units.
    const auto left = std::floor(deltas->at(pointCount).x() * 64 + 0.5);
    const auto right = std::floor(deltas->at(pointCount + 1).x() * 64 + 0.5);
    const auto width = base + std::floor((right - left) / 64 + 0.5);
    if (width < 0 || width > 65535)
        return {};
    return int(width);
}

bool readGlyph(const FaceTables& tables, quint32 id, Outline& outline, int depth, int& origin)
{
    if (depth > 16 || --outline.componentsLeft < 0)
        return false;
    const auto data = glyphBytes(tables, id);
    if (!data)
        return false;
    const Table glyph = *data;
    origin = glyph.bytes.isEmpty() ? 0 : (glyph.s16(2) - tables.bearing(id)) * 64;
    const int contours = glyph.bytes.isEmpty() ? 0 : glyph.s16(0);
    const int first = int(outline.points.size());
    const int firstContour = int(outline.ends.size());
    QVarLengthArray<Component, 8> parts;
    qsizetype at = 10;
    if (contours >= 0) {
        if (!simpleGlyph(glyph, contours, outline))
            return false;
    } else if (contours != -1 || !readComponents(glyph, parts, at)) {
        return false;
    }
    const int count = parts.isEmpty() ? int(outline.points.size()) - first : int(parts.size());
    const auto deltas = glyphDeltas(tables, id, count, outline.variationWorkLeft,
                                   contours > 0 ? &outline : nullptr, first, firstContour);
    if (!deltas)
        return false;
    if (!deltas->isEmpty() && !tables.hasHvar) {
        const auto x = origin + qint64(std::floor(deltas->at(count).x() + 0.5)) * 64;
        if (qAbs(x) > coordinateLimit)
            return false;
        origin = int(x);
    }
    if (parts.isEmpty()) {
        if (!deltas->isEmpty()) {
            for (int i = 0; i < count; ++i) {
                auto& point = outline.points[first + i];
                const auto x = point.x + qint64(std::floor(deltas->at(i).x() + 0.5)) * 64;
                const auto y = point.y + qint64(std::floor(deltas->at(i).y() + 0.5)) * 64;
                if (qAbs(x) > coordinateLimit || qAbs(y) > coordinateLimit)
                    return false;
                point.x = qint32(x);
                point.y = qint32(y);
            }
        }
        return true;
    }

    bool instructions = false;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        auto part = parts.at(i);
        if (!deltas->isEmpty() && (part.flags & XYArguments)) {
            part.x += int(std::floor(deltas->at(i).x() + 0.5));
            part.y += int(std::floor(deltas->at(i).y() + 0.5));
        }
        const int childFirst = int(outline.points.size());
        int childOrigin = 0;
        if (!readGlyph(tables, part.glyph, outline, depth + 1, childOrigin)
            || (childFirst != outline.points.size() && !placeComponent(outline, first, childFirst, part)))
            return false;
        if (part.flags & UseMetrics)
            origin = childOrigin;
        instructions = instructions || (part.flags & HasInstructions);
    }
    return !instructions || (glyph.contains(at, 2) && !glyph.u16(at));
}

QPainterPath makePath(const Outline& outline, int origin, int scale)
{
    const auto position = [&](int i) {
        const auto& point = outline.points.at(i);
        return QPointF(qreal(fixedMultiply(point.x - origin, scale)) / 64,
                       -qreal(fixedMultiply(point.y, scale)) / 64);
    };
    QPainterPath path;
    int first = 0;
    for (const int last : outline.ends) {
        const bool firstOn = outline.points.at(first).onCurve;
        const bool lastOn = outline.points.at(last).onCurve;
        const QPointF start = firstOn ? position(first) : lastOn ? position(last)
                                                            : (position(first) + position(last)) / 2;
        path.moveTo(start);
        bool haveControl = false;
        QPointF control;
        for (int i = first + int(firstOn); i <= last; ++i) {
            const auto next = position(i);
            if (outline.points.at(i).onCurve) {
                if (haveControl)
                    path.quadTo(control, next);
                else
                    path.lineTo(next);
                haveControl = false;
            } else {
                if (haveControl)
                    path.quadTo(control, (control + next) / 2);
                control = next;
                haveControl = true;
            }
        }
        if (haveControl)
            path.quadTo(control, start);
        else
            path.closeSubpath();
        first = last + 1;
    }
    return path;
}

bool matchesExistingOutline(FaceTables& tables, const QRawFont& font, quint32 glyph,
                            const Outline& outline, int origin)
{
    if (tables.compatibility.isEmpty())
        tables.compatibility.resize(tables.count, 0);
    const auto known = tables.compatibility.at(glyph);
    if (known)
        return known == 1;
    if (!tables.emFont.isValid()) {
        tables.emFont = font;
        tables.emFont.setPixelSize(tables.units);
    }
    if (!tables.emFont.isValid() || tables.emFont.pixelSize() != tables.units)
        return false;

    // Qt's outline loader may apply FreeType autohinting before it scales
    // points from em space. Cache which glyphs are unaffected by that step.
    const auto reference = tables.emFont.pathForGlyph(glyph);
    const auto design = makePath(outline, origin, 65536);
    bool match = design.elementCount() == reference.elementCount();
    for (int i = 0; match && i < design.elementCount(); ++i) {
        const auto a = design.elementAt(i);
        const auto b = reference.elementAt(i);
        match = a.type == b.type && qAbs(a.x - b.x) < 1e-9 && qAbs(a.y - b.y) < 1e-9;
    }
    tables.compatibility[glyph] = match ? char(1) : char(2);
    return match;
}

FaceTables* tablesFor(const QRawFont& font)
{
    const auto* engine = QRawFontPrivate::get(font)->fontEngine;
    if (engine->type() != QFontEngine::Freetype)
        return nullptr;
    const auto id = engine->faceId();
    // Application fonts loaded from bytes can reuse Qt's synthetic face ID
    // after removal. Keep the engine alive in the key for those faces.
    const auto filename = QFile::decodeName(id.filename);
    const bool identified = filename.startsWith(QLatin1StringView(":/"))
        || (!filename.startsWith(QLatin1Char(':')) && QDir::isAbsolutePath(filename));
    static thread_local QCache<QFontEngine::FaceId, FaceTables> shared(48 * 1024);
    static thread_local QCache<QRawFont, FaceTables> anonymous(26 * 1024);
    auto* tables = identified ? shared.object(id) : anonymous.object(font);
    if (!tables) {
        auto loaded = loadTables(font, *engine, id);
        tables = loaded.get();
        const auto bytes = loaded->memoryGlyphs.size() + loaded->loca.size() + loaded->hmtx.size()
            + loaded->gvar.size() + loaded->count;
        // A minimum cost also bounds the number of live memory mappings.
        const auto cost = qMax<qsizetype>(1024, (bytes + 1023) / 1024);
        if (cost > (identified ? shared.maxCost() : anonymous.maxCost()))
            return nullptr;
        if (identified)
            shared.insert(id, loaded.release(), cost);
        else
            anonymous.insert(font, loaded.release(), cost);
    }
    return tables;
}

std::optional<QPainterPath> loadPath(const QRawFont& font, quint32 glyph, bool preserveExisting)
{
    if (!font.isValid() || !std::isfinite(font.pixelSize()) || font.pixelSize() < 1 || font.pixelSize() > 4096)
        return {};
    if (QRawFontPrivate::get(font)->fontEngine->synthesized())
        return {};
    auto* tables = tablesFor(font);
    if (!tables || tables->hasHinting || glyph >= quint32(tables->count))
        return {};
    if (preserveExisting && !tables->compatibility.isEmpty() && tables->compatibility.at(glyph) == 2)
        return {};
    Outline outline;
    int origin = 0;
    if (!readGlyph(*tables, glyph, outline, 0, origin))
        return {};
    if (preserveExisting && !outline.points.isEmpty() && !matchesExistingOutline(*tables, font, glyph, outline, origin))
        return {};
    const qint64 pixels = qRound(font.pixelSize() * 64);
    const int scale = int((pixels * 1024 + tables->units / 2) / tables->units);
    return makePath(outline, origin, scale);
}

} // namespace

std::optional<int> variationAdvance(const QRawFont& font, quint32 glyph)
{
    const auto* tables = font.isValid() ? tablesFor(font) : nullptr;
    if (!tables || tables->hasHvar || tables->gvar.isEmpty())
        return {};
    qint64 workLeft = 1024 * 1024;
    return variedAdvance(*tables, glyph, 0, workLeft);
}

std::optional<QPainterPath> path(const QRawFont& font, quint32 glyph)
{
    return loadPath(font, glyph, false);
}

std::optional<QPainterPath> pathForDrawing(const QRawFont& font, quint32 glyph)
{
    return loadPath(font, glyph, true);
}

}
