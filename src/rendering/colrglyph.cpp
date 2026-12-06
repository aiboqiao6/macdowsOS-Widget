#include "rendering/colrglyph.h"
#include "rendering/sfnttable.h"
#include "rendering/truetypeoutline.h"
#include "rendering/sfntvariation.h"

#include <QCache>
#include <QHash>
#include <QPainter>
#include <private/qfontengine_p.h>
#include <private/qrawfont_p.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace Colr {
namespace {
using Offset = qsizetype;
constexpr qreal pi = 3.14159265358979323846;

using Sfnt::Table;

Offset findGlyphRecord(const Table& table, Offset first, Offset count, int stride,
                       quint16 glyph, int endField = 0)
{
    Offset left = 0;
    Offset right = count;
    while (left < right) {
        const Offset middle = left + (right - left) / 2;
        if (table.u16(first + middle * stride + endField) < glyph)
            left = middle + 1;
        else
            right = middle;
    }
    const Offset at = first + left * stride;
    return left < count && table.u16(at) <= glyph ? at : 0;
}

using SfntVariation::VariationStore;
using SfntVariation::fixedScale;
using SfntVariation::fractionScale;
using SfntVariation::noVariation;
using SfntVariation::readVariationCoordinates;

using Color = std::array<qreal, 4>; // sRGB，颜色与透明度分开插值

Color rgba(const QColor& color, qreal opacity)
{
    const qreal alpha = color.alphaF() * qBound(qreal(0), opacity, qreal(1));
    return {color.redF(), color.greenF(), color.blueF(), alpha};
}

QRgba64 pack(const Color& color, qreal rgbScale, qreal alpha)
{
    return QRgba64::fromRgba64(qRound(color[0] * rgbScale * 65535), qRound(color[1] * rgbScale * 65535),
                              qRound(color[2] * rgbScale * 65535), qRound(alpha * 65535));
}

QRgba64 pixel(const Color& color, qreal coverage)
{
    const qreal alpha = color[3] * coverage;
    return pack(color, alpha, alpha);
}

struct Stop {
    qreal offset;
    Color color;
};

enum class Kind { Empty, Layers, Clip, Solid, Linear, Radial, Sweep, Composite };

struct Paint {
    explicit Paint(Kind kind) : kind(kind) {}
    Kind kind;
    std::optional<QRectF> bounds;
    std::vector<std::unique_ptr<Paint>> children;
    QPainterPath clip;
    Color solid{};
    QList<Stop> stops;
    QTransform inverse;
    QPointF p0;
    QPointF vector;
    QPointF projection;
    qreal start = 0;
    qreal delta = 0;
    int mode = 0;
};

using PaintPtr = std::unique_ptr<Paint>;

PaintPtr empty()
{
    auto result = std::make_unique<Paint>(Kind::Empty);
    result->bounds = QRectF();
    return result;
}

std::optional<QRectF> unite(const std::optional<QRectF>& a, const std::optional<QRectF>& b)
{
    return a && b ? std::optional(*a | *b) : std::nullopt;
}

std::optional<QRectF> intersect(const std::optional<QRectF>& a, const std::optional<QRectF>& b)
{
    return a && b ? std::optional(*a & *b) : (a ? a : b);
}

PaintPtr clipped(PaintPtr child, const QPainterPath& clip)
{
    if (!child)
        return {};
    auto result = std::make_unique<Paint>(Kind::Clip);
    result->bounds = intersect(child->bounds, clip.boundingRect());
    result->children.push_back(std::move(child));
    result->clip = clip;
    return result;
}

bool addLayer(Paint& layers, PaintPtr child)
{
    if (!child)
        return false;
    layers.bounds = unite(layers.bounds, child->bounds);
    layers.children.push_back(std::move(child));
    return true;
}

class Graph
{
public:
    Graph(QByteArrayView colr, QByteArrayView cpal, const QRawFont& font, const QColor& foreground)
        : m_colr{colr}, m_cpal{cpal}, m_font(font), m_foreground(foreground),
          m_unitsToPixels(font.pixelSize() / font.unitsPerEm()) {}

    PaintPtr glyph(quint16 id, const QTransform& transform, bool& found);

private:
    PaintPtr v0(quint16 id, const QTransform& transform, bool& found);
    PaintPtr v1(quint16 id, const QTransform& transform, int depth, bool& found);
    PaintPtr paint(Offset at, const QTransform& transform, int depth);
    PaintPtr layerList(Offset at, const QTransform& transform, int depth);
    PaintPtr gradient(Offset at, Kind kind, const QTransform& transform, bool variable);
    qreal vary(qreal value, quint32 base, quint32 field);
    qreal fraction(Offset at, quint32 base, quint32 field) { return std::round(vary(m_colr.s16(at), base, field)) / fractionScale; }
    QPointF point(Offset at, quint32 base, quint32 field);
    PaintPtr composite(Offset at, const QTransform& transform, int depth);
    PaintPtr transformed(Offset at, int format, const QTransform& transform, int depth);
    PaintPtr applyClipBox(PaintPtr child, quint16 id, const QTransform& transform);
    std::optional<Color> color(quint16 index, qreal opacity) const;
    QPainterPath shape(quint16 glyph, const QTransform& transform) const;
    Offset child(Offset at, int field = 1) const;

    Table m_colr;
    Table m_cpal;
    const QRawFont& m_font;
    QColor m_foreground;
    qreal m_unitsToPixels;
    QList<qreal> m_coordinates;
    std::optional<VariationStore> m_variations;
    int m_remaining = 4096;
};

qreal Graph::vary(qreal value, quint32 base, quint32 field)
{
    if (base == noVariation || field >= noVariation - base)
        return value;
    const Offset store = m_colr.u32(30);
    if (!store)
        return value;
    if (!m_variations) {
        static thread_local QCache<QRawFont, QList<qreal>> coordinates(32 * 1024);
        if (const auto* cached = coordinates.object(m_font)) {
            m_coordinates = *cached;
        } else {
            m_coordinates = readVariationCoordinates(m_font);
            const qsizetype cost = m_coordinates.size() * qsizetype(sizeof(qreal)) + qsizetype(sizeof(QRawFont));
            if (cost <= coordinates.maxCost())
                coordinates.insert(m_font, new QList<qreal>(m_coordinates), cost);
        }
        m_variations.emplace(m_colr, m_colr.u32(26), store, m_coordinates);
    }
    return value + m_variations->delta(base + field);
}

QPointF Graph::point(Offset at, quint32 base, quint32 field)
{
    return {vary(m_colr.s16(at), base, field), vary(m_colr.s16(at + 2), base, field + 1)};
}

Offset Graph::child(Offset at, int field) const
{
    const Offset offset = m_colr.u24(at + field);
    return offset ? at + offset : -1;
}

std::optional<Color> Graph::color(quint16 index, qreal opacity) const
{
    if (index == 0xffff)
        return rgba(m_foreground, opacity);
    if (!m_cpal.contains(0, 14) || !m_cpal.u16(4) || index >= m_cpal.u16(2))
        return {};
    const int record = m_cpal.u16(12) + index;
    const Offset at = Offset(m_cpal.u32(8)) + record * 4;
    if (record >= m_cpal.u16(6) || !m_cpal.contains(at, 4))
        return {};
    return rgba(QColor(m_cpal.u8(at + 2), m_cpal.u8(at + 1),
                                m_cpal.u8(at), m_cpal.u8(at + 3)), opacity);
}

QPainterPath Graph::shape(quint16 glyph, const QTransform& transform) const
{
    auto decoded = TrueTypeOutline::pathForDrawing(m_font, glyph);
    auto path = decoded ? std::move(*decoded) : m_font.pathForGlyph(glyph);
    path.setFillRule(Qt::WindingFill);
    return (QTransform::fromScale(1 / m_unitsToPixels, -1 / m_unitsToPixels) * transform).map(path);
}

PaintPtr Graph::glyph(quint16 id, const QTransform& transform, bool& found)
{
    if (!m_colr.contains(0, 14) || m_colr.u16(0) > 1 || !std::isfinite(m_unitsToPixels) || m_unitsToPixels <= 0) {
        found = true;
        return {};
    }
    const auto design = QTransform::fromScale(m_unitsToPixels, -m_unitsToPixels) * transform;
    if (m_colr.u16(0) == 1) {
        auto result = v1(id, design, 0, found);
        if (found)
            return m_variations && m_variations->exhausted() ? nullptr : std::move(result);
    }
    return v0(id, design, found);
}

PaintPtr Graph::v0(quint16 id, const QTransform& transform, bool& found)
{
    const Offset count = m_colr.u16(2);
    const Offset records = m_colr.u32(4);
    const Offset layers = m_colr.u32(8);
    const Offset layerCount = m_colr.u16(12);
    if (!count)
        return {};
    if (!records || !layers || !m_colr.contains(records, count * 6) || !m_colr.contains(layers, layerCount * 4)) {
        found = true;
        return {};
    }
    const auto at = findGlyphRecord(m_colr, records, count, 6, id);
    if (!at)
        return {};
    found = true;
    const int first = m_colr.u16(at + 2);
    const int length = m_colr.u16(at + 4);
    if (first + length > layerCount || length > m_remaining)
        return {};
    auto result = std::make_unique<Paint>(Kind::Layers);
    result->bounds = QRectF();
    for (int i = first; i < first + length; ++i) {
        const Offset layer = layers + i * 4;
        const auto ink = color(m_colr.u16(layer + 2), 1);
        if (!ink)
            return {};
        auto fill = std::make_unique<Paint>(Kind::Solid);
        fill->solid = *ink;
        addLayer(*result, clipped(std::move(fill), shape(m_colr.u16(layer), transform)));
    }
    return result;
}

PaintPtr Graph::v1(quint16 id, const QTransform& transform, int depth, bool& found)
{
    if (!m_colr.contains(14, 20)) {
        found = true;
        return {};
    }
    const Offset list = m_colr.u32(14);
    if (!list)
        return {};
    if (!m_colr.contains(list, 4) || !m_colr.contains(list + 4, Offset(m_colr.u32(list)) * 6)) {
        found = true;
        return {};
    }
    const auto at = findGlyphRecord(m_colr, list + 4, m_colr.u32(list), 6, id);
    if (!at)
        return {};
    found = true;
    const Offset offset = m_colr.u32(at + 2);
    if (!offset)
        return {};
    return applyClipBox(paint(list + offset, transform, depth), id, transform);
}

PaintPtr Graph::applyClipBox(PaintPtr childPaint, quint16 id, const QTransform& transform)
{
    const Offset list = m_colr.u32(22);
    if (!childPaint || !list)
        return childPaint;
    if (!m_colr.contains(list, 5) || m_colr.u8(list) != 1
        || !m_colr.contains(list + 5, Offset(m_colr.u32(list + 1)) * 7))
        return {};
    const Offset record = findGlyphRecord(m_colr, list + 5, m_colr.u32(list + 1), 7, id, 2);
    if (!record)
        return childPaint;
    const Offset offset = m_colr.u24(record + 4);
    const Offset at = list + offset;
    if (!offset || !m_colr.contains(at, 9))
        return {};
    const int format = m_colr.u8(at);
    if (format != 1 && (format != 2 || !m_colr.contains(at, 13)))
        return {};
    const auto base = format == 2 ? m_colr.u32(at + 9) : noVariation;
    const QRectF rect(point(at + 1, base, 0), point(at + 5, base, 2));
    if (rect.isEmpty())
        return empty();
    QPainterPath clip;
    clip.addRect(rect);
    return clipped(std::move(childPaint), transform.map(clip));
}

PaintPtr Graph::layerList(Offset at, const QTransform& transform, int depth)
{
    const Offset list = m_colr.u32(18);
    if (!list || !m_colr.contains(list, 4) || !m_colr.contains(at, 6))
        return {};
    const Offset first = m_colr.u32(at + 2);
    const Offset length = m_colr.u8(at + 1);
    if (first + length > m_colr.u32(list) || !m_colr.contains(list + 4 + first * 4, length * 4))
        return {};
    auto result = std::make_unique<Paint>(Kind::Layers);
    result->bounds = QRectF();
    for (Offset i = first; i < first + length; ++i) {
        const Offset offset = m_colr.u32(list + 4 + i * 4);
        if (!offset || !addLayer(*result, paint(list + offset, transform, depth + 1)))
            return {};
    }
    return result;
}

PaintPtr Graph::gradient(Offset at, Kind kind, const QTransform& transform, bool variable)
{
    const int length = kind == Kind::Sweep ? 12 : 16;
    if (!m_colr.contains(at, length + (variable ? 4 : 0)))
        return {};
    const auto base = variable ? m_colr.u32(at + length) : noVariation;
    const int stride = variable ? 10 : 6;
    const Offset line = child(at);
    if (!m_colr.contains(line, 3))
        return {};
    const int count = m_colr.u16(line + 1);
    const int extend = m_colr.u8(line);
    if (extend > 2 || count > m_remaining || !m_colr.contains(line + 3, count * stride))
        return {};
    if (!count)
        return empty();
    m_remaining -= count;
    auto result = std::make_unique<Paint>(kind);
    result->mode = extend;
    result->stops.reserve(count);
    for (Offset stop = line + 3; stop < line + 3 + count * stride; stop += stride) {
        const auto stopBase = variable ? m_colr.u32(stop + 6) : noVariation;
        const auto ink = color(m_colr.u16(stop + 2), fraction(stop + 4, stopBase, 1));
        if (!ink)
            return {};
        result->stops.append({fraction(stop, stopBase, 0), *ink});
    }
    std::stable_sort(result->stops.begin(), result->stops.end(), [](const Stop& a, const Stop& b) {
        return a.offset < b.offset;
    });
    if (extend && count > 1 && result->stops.front().offset == result->stops.back().offset)
        return empty();

    bool invertible = false;
    result->inverse = transform.inverted(&invertible);
    if (!invertible)
        return empty();
    result->p0 = point(at + 4, base, 0);
    if (kind == Kind::Linear) {
        const auto vector = point(at + 8, base, 2) - result->p0;
        const auto rotation = point(at + 12, base, 4) - result->p0;
        const QPointF normal(rotation.y(), -rotation.x());
        const qreal projection = QPointF::dotProduct(vector, normal);
        if (qFuzzyIsNull(projection))
            return empty();
        result->projection = normal / projection;
    } else if (kind == Kind::Radial) {
        result->vector = point(at + 10, base, 3) - result->p0;
        result->start = vary(m_colr.u16(at + 8), base, 2);
        result->delta = vary(m_colr.u16(at + 14), base, 5) - result->start;
        if ((result->vector.isNull() && result->delta == 0) || (result->start == 0 && result->delta == 0))
            return empty();
    } else {
        result->start = (1 + fraction(at + 8, base, 2)) * pi;
        result->delta = (fraction(at + 10, base, 3) - fraction(at + 8, base, 2)) * pi;
        if (result->delta == 0 && extend)
            return empty();
    }
    return result;
}

PaintPtr Graph::composite(Offset at, const QTransform& transform, int depth)
{
    if (!m_colr.contains(at, 8))
        return {};
    const int mode = m_colr.u8(at + 4);
    if (mode == 0 || mode > 27)
        return empty();
    auto source = paint(child(at), transform, depth + 1);
    auto backdrop = paint(child(at, 5), transform, depth + 1);
    if (!source || !backdrop)
        return {};
    auto result = std::make_unique<Paint>(Kind::Composite);
    result->mode = mode;
    switch (mode) {
    case 1: return source;
    case 2: return backdrop;
    case 5: case 6:
        result->bounds = intersect(source->bounds, backdrop->bounds);
        break;
    case 7: case 10:
        result->bounds = source->bounds;
        break;
    case 8: case 9:
        result->bounds = backdrop->bounds;
        break;
    default:
        result->bounds = unite(source->bounds, backdrop->bounds);
        break;
    }
    result->children.push_back(std::move(backdrop));
    result->children.push_back(std::move(source));
    return result;
}

PaintPtr Graph::transformed(Offset at, int format, const QTransform& transform, int depth)
{
    // 长度按非可变 Paint 格式排列。
    static constexpr std::array lengths{7, 8, 8, 12, 6, 10, 6, 10, 8, 12};
    const bool variable = format % 2;
    format -= variable;
    const int length = lengths[(format - 12) / 2];
    const bool inlineBase = variable && format != 12;
    if (!m_colr.contains(at, length + (inlineBase ? 4 : 0)))
        return {};
    const auto base = inlineBase ? m_colr.u32(at + length) : noVariation;
    QTransform local;
    QPointF center;
    switch (format) {
    case 12: {
        const Offset matrix = child(at, 4);
        if (!m_colr.contains(matrix, variable ? 28 : 24))
            return {};
        const auto matrixBase = variable ? m_colr.u32(matrix + 24) : noVariation;
        const auto fixed = [&](quint32 field) {
            return std::round(vary(m_colr.s32(matrix + field * 4), matrixBase, field)) / fixedScale;
        };
        local = QTransform(fixed(0), fixed(1), fixed(2), fixed(3), fixed(4), fixed(5));
        break;
    }
    case 14:
        local.translate(vary(m_colr.s16(at + 4), base, 0), vary(m_colr.s16(at + 6), base, 1));
        break;
    case 18:
        center = point(at + 8, base, 2);
        [[fallthrough]];
    case 16:
        local.scale(fraction(at + 4, base, 0), fraction(at + 6, base, 1));
        break;
    case 22:
        center = point(at + 6, base, 1);
        [[fallthrough]];
    case 20:
        local.scale(fraction(at + 4, base, 0), fraction(at + 4, base, 0));
        break;
    case 26:
        center = point(at + 6, base, 1);
        [[fallthrough]];
    case 24:
        local.rotateRadians(fraction(at + 4, base, 0) * pi);
        break;
    case 30:
        center = point(at + 8, base, 2);
        [[fallthrough]];
    case 28:
        local.shear(-std::tan(fraction(at + 4, base, 0) * pi),
                     std::tan(fraction(at + 6, base, 1) * pi));
        break;
    }
    const auto shift = center - (local.map(center) - local.map(QPointF()));
    return paint(child(at), local * QTransform::fromTranslate(shift.x(), shift.y()) * transform, depth + 1);
}

PaintPtr Graph::paint(Offset at, const QTransform& transform, int depth)
{
    if (depth >= 48 || --m_remaining < 0 || !m_colr.contains(at, 1))
        return {};
    if (!std::isfinite(transform.determinant()) || !std::isfinite(transform.dx()) || !std::isfinite(transform.dy()))
        return {};
    const int format = m_colr.u8(at);
    switch (format) {
    case 1:
        return layerList(at, transform, depth);
    case 2: case 3: {
        if (!m_colr.contains(at, format == 3 ? 9 : 5))
            return {};
        const auto base = format == 3 ? m_colr.u32(at + 5) : noVariation;
        const auto ink = color(m_colr.u16(at + 1), fraction(at + 3, base, 0));
        if (!ink)
            return {};
        auto result = std::make_unique<Paint>(Kind::Solid);
        result->solid = *ink;
        return result;
    }
    case 4: case 5: return gradient(at, Kind::Linear, transform, format == 5);
    case 6: case 7: return gradient(at, Kind::Radial, transform, format == 7);
    case 8: case 9: return gradient(at, Kind::Sweep, transform, format == 9);
    case 10:
        if (!m_colr.contains(at, 6))
            return {};
        return clipped(paint(child(at), transform, depth + 1), shape(m_colr.u16(at + 4), transform));
    case 11: {
        if (!m_colr.contains(at, 3))
            return {};
        bool found = false;
        return v1(m_colr.u16(at + 1), transform, depth + 1, found);
    }
    case 32:
        return composite(at, transform, depth);
    default:
        return format >= 12 && format <= 31 ? transformed(at, format, transform, depth) : nullptr;
    }
}

Color sample(const Paint& paint, qreal value)
{
    const auto& stops = paint.stops;
    if (stops.size() == 1)
        return stops.front().color;
    const qreal first = stops.front().offset;
    const qreal last = stops.back().offset;
    if (paint.mode && (value < first || value >= last)) {
        const qreal range = last - first;
        const qreal period = paint.mode == 2 ? 2 * range : range;
        qreal remainder = std::fmod(value - first, period);
        if (remainder < 0)
            remainder += period;
        value = first + (remainder > range ? period - remainder : remainder);
    }
    const auto right = std::upper_bound(stops.cbegin(), stops.cend(), value, [](qreal value, const Stop& stop) {
        return value < stop.offset;
    });
    if (right == stops.cbegin())
        return stops.front().color;
    if (right == stops.cend())
        return stops.back().color;
    const auto& left = *(right - 1);
    const qreal t = (value - left.offset) / (right->offset - left.offset);
    Color result;
    for (int i = 0; i < 4; ++i)
        result[i] = left.color[i] + (right->color[i] - left.color[i]) * t;
    return result;
}

class Shader
{
public:
    explicit Shader(const Paint& paint)
        : m_paint(paint), m_a(QPointF::dotProduct(paint.vector, paint.vector) - paint.delta * paint.delta) {}
    Color at(const QPointF& pixel) const;

private:
    const Paint& m_paint;
    qreal m_a;
};

Color Shader::at(const QPointF& pixel) const
{
    const auto& p = m_paint;
    const auto point = p.inverse.map(pixel) - p.p0;
    if (p.kind == Kind::Linear)
        return sample(p, QPointF::dotProduct(point, p.projection));
    if (p.kind == Kind::Sweep) {
        qreal angle = std::atan2(point.y(), point.x());
        if (angle < 0)
            angle += 2 * pi;
        if (p.delta == 0)
            return angle < p.start ? p.stops.front().color : p.stops.back().color;
        return sample(p, (angle - p.start) / p.delta);
    }

    // 取所有正半径交点中参数最大的圆。
    const qreal b = -2 * (QPointF::dotProduct(point, p.vector) + p.start * p.delta);
    const qreal c = QPointF::dotProduct(point, point) - p.start * p.start;
    if (m_a == 0) {
        const qreal t = b == 0 ? 0 : -c / b;
        return b != 0 && p.start + t * p.delta > 0 ? sample(p, t) : Color{};
    }
    const qreal discriminant = b * b - 4 * m_a * c;
    if (discriminant < 0)
        return {};
    const qreal root = std::sqrt(discriminant);
    const qreal q = -.5 * (b + std::copysign(root, b));
    const qreal t0 = q / m_a;
    const qreal t1 = q == 0 ? t0 : c / q;
    const qreal outer = qMax(t0, t1);
    if (p.start + outer * p.delta > 0)
        return sample(p, outer);
    const qreal inner = qMin(t0, t1);
    return p.start + inner * p.delta > 0 ? sample(p, inner) : Color{};
}

using Rgb = std::array<qreal, 3>;

qreal luminosity(const Rgb& color)
{
    return .3 * color[0] + .59 * color[1] + .11 * color[2];
}

qreal saturation(const Rgb& color)
{
    const auto [lo, hi] = std::minmax_element(color.begin(), color.end());
    return *hi - *lo;
}

Rgb setLuminosity(Rgb color, qreal target)
{
    const qreal delta = target - luminosity(color);
    for (auto& x : color)
        x += delta;
    const qreal lo = *std::min_element(color.begin(), color.end());
    const qreal hi = *std::max_element(color.begin(), color.end());
    for (auto& x : color) {
        if (lo < 0)
            x = target + (x - target) * target / (target - lo);
        if (hi > 1)
            x = target + (x - target) * (1 - target) / (hi - target);
    }
    return color;
}

Rgb setSaturation(Rgb color, qreal target)
{
    const qreal lo = *std::min_element(color.begin(), color.end());
    const qreal range = saturation(color);
    for (auto& x : color)
        x = range > 0 ? (x - lo) * target / range : 0;
    return color;
}

QRgba64 blendHsl(QRgba64 s, QRgba64 b, int mode)
{
    if (!s.alpha())
        return b;
    if (!b.alpha())
        return s;
    const Rgb source{s.red() / qreal(s.alpha()), s.green() / qreal(s.alpha()), s.blue() / qreal(s.alpha())};
    const Rgb backdrop{b.red() / qreal(b.alpha()), b.green() / qreal(b.alpha()), b.blue() / qreal(b.alpha())};
    Rgb mixed;
    switch (mode) {
    case 24: mixed = setLuminosity(setSaturation(source, saturation(backdrop)), luminosity(backdrop)); break;
    case 25: mixed = setLuminosity(setSaturation(backdrop, saturation(source)), luminosity(backdrop)); break;
    case 26: mixed = setLuminosity(source, luminosity(backdrop)); break;
    default: mixed = setLuminosity(backdrop, luminosity(source)); break;
    }
    const qreal sa = s.alpha() / 65535.0;
    const qreal ba = b.alpha() / 65535.0;
    const qreal alpha = sa + ba * (1 - sa);
    Color result{0, 0, 0, alpha};
    for (int i = 0; i < 3; ++i) {
        const qreal value = sa * (1 - ba) * source[i] + ba * (1 - sa) * backdrop[i] + sa * ba * mixed[i];
        result[i] = qBound(qreal(0), value, alpha);
    }
    return pack(result, 1, alpha);
}

class Renderer
{
public:
    Renderer(bool aliased, ScanOutline scan) : m_scan(scan), m_aliased(aliased) {}
    QImage draw(const Paint& paint, const QRect& bounds);
    bool succeeded() const { return m_succeeded; }

private:
    QImage surface(const QRect& bounds);
    QImage fill(const Paint& paint, const QRect& bounds, const QImage& mask = {});
    void composite(QImage& backdrop, const QImage& source, int mode);
    void drawInto(QImage& target, const QRect& bounds, const Paint& paint);
    ScanOutline m_scan;
    bool m_aliased;
    bool m_succeeded = true;
    qint64 m_pixels = 16 * 1024 * 1024;
};

QImage Renderer::surface(const QRect& bounds)
{
    m_pixels -= qint64(bounds.width()) * bounds.height();
    if (m_pixels < 0) {
        m_succeeded = false;
        return {};
    }
    QImage result(bounds.size(), QImage::Format_RGBA64_Premultiplied);
    m_succeeded &= !result.isNull();
    return result;
}

QImage Renderer::fill(const Paint& paint, const QRect& bounds, const QImage& mask)
{
    QImage result = surface(bounds);
    if (result.isNull())
        return {};
    if (paint.kind == Kind::Solid) {
        const auto solid = pixel(paint.solid, 1);
        for (int y = 0; y < bounds.height(); ++y) {
            auto* dest = reinterpret_cast<QRgba64*>(result.scanLine(y));
            if (mask.isNull()) {
                std::fill_n(dest, bounds.width(), solid);
            } else {
                const auto* coverage = mask.constScanLine(y);
                std::transform(coverage, coverage + bounds.width(), dest, [&](uchar alpha) {
                    if (alpha == 255)
                        return solid;
                    return alpha ? pixel(paint.solid, alpha / 255.0) : QRgba64{};
                });
            }
        }
        return result;
    }

    const Shader shader(paint);
    for (int y = 0; y < bounds.height(); ++y) {
        auto* dest = reinterpret_cast<QRgba64*>(result.scanLine(y));
        const auto* coverage = mask.isNull() ? nullptr : mask.constScanLine(y);
        for (int x = 0; x < bounds.width(); ++x) {
            const int alpha = coverage ? coverage[x] : 255;
            dest[x] = alpha ? pixel(shader.at(QPointF(bounds.x() + x + .5, bounds.y() + y + .5)),
                                    alpha / 255.0) : QRgba64{};
        }
    }
    return result;
}

void Renderer::composite(QImage& backdrop, const QImage& source, int mode)
{
    static constexpr std::array modes{
        QPainter::CompositionMode_Clear, QPainter::CompositionMode_Source,
        QPainter::CompositionMode_Destination, QPainter::CompositionMode_SourceOver,
        QPainter::CompositionMode_DestinationOver, QPainter::CompositionMode_SourceIn,
        QPainter::CompositionMode_DestinationIn, QPainter::CompositionMode_SourceOut,
        QPainter::CompositionMode_DestinationOut, QPainter::CompositionMode_SourceAtop,
        QPainter::CompositionMode_DestinationAtop, QPainter::CompositionMode_Xor,
        QPainter::CompositionMode_Plus, QPainter::CompositionMode_Screen,
        QPainter::CompositionMode_Overlay, QPainter::CompositionMode_Darken,
        QPainter::CompositionMode_Lighten, QPainter::CompositionMode_ColorDodge,
        QPainter::CompositionMode_ColorBurn, QPainter::CompositionMode_HardLight,
        QPainter::CompositionMode_SoftLight, QPainter::CompositionMode_Difference,
        QPainter::CompositionMode_Exclusion, QPainter::CompositionMode_Multiply
    };
    if (mode < int(modes.size())) {
        QPainter blend(&backdrop);
        blend.setCompositionMode(modes[mode]);
        blend.drawImage(0, 0, source);
        return;
    }
    for (int y = 0; y < backdrop.height(); ++y) {
        auto* dest = reinterpret_cast<QRgba64*>(backdrop.scanLine(y));
        const auto* src = reinterpret_cast<const QRgba64*>(source.constScanLine(y));
        for (int x = 0; x < backdrop.width(); ++x)
            dest[x] = blendHsl(src[x], dest[x], mode);
    }
}

void Renderer::drawInto(QImage& target, const QRect& bounds, const Paint& paint)
{
    if (!m_succeeded || paint.kind == Kind::Empty)
        return;
    if (paint.kind == Kind::Layers) {
        for (const auto& child : paint.children)
            drawInto(target, bounds, *child);
        return;
    }
    // Intersect in floating point before converting untrusted outline bounds to pixels.
    const QRect area = paint.bounds ? (QRectF(bounds) & *paint.bounds).toAlignedRect() : bounds;
    if (area.isEmpty())
        return;
    const auto layer = draw(paint, area);
    if (!layer.isNull()) {
        QPainter output(&target);
        output.drawImage(area.topLeft() - bounds.topLeft(), layer);
    }
}

QImage Renderer::draw(const Paint& paint, const QRect& bounds)
{
    if (bounds.isEmpty())
        return {};
    if (paint.kind == Kind::Clip) {
        const auto& child = *paint.children.front();
        const QImage mask = m_scan(paint.clip, bounds, m_aliased);
        if (mask.isNull()) {
            m_succeeded = false;
            return {};
        }
        if (child.kind == Kind::Solid || child.kind == Kind::Linear
            || child.kind == Kind::Radial || child.kind == Kind::Sweep)
            return fill(child, bounds, mask);
        QImage result = surface(bounds);
        if (result.isNull())
            return {};
        result.fill(Qt::transparent);
        drawInto(result, bounds, child);
        for (int y = 0; y < bounds.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(result.scanLine(y));
            const auto* coverage = mask.constScanLine(y);
            for (int x = 0; x < bounds.width(); ++x) {
                const int alpha = coverage[x];
                const auto color = row[x];
                row[x] = QRgba64::fromRgba64((color.red() * alpha + 127) / 255, (color.green() * alpha + 127) / 255,
                                            (color.blue() * alpha + 127) / 255, (color.alpha() * alpha + 127) / 255);
            }
        }
        return result;
    }
    if (paint.kind == Kind::Solid || paint.kind == Kind::Linear
        || paint.kind == Kind::Radial || paint.kind == Kind::Sweep)
        return fill(paint, bounds);

    QImage result = surface(bounds);
    if (result.isNull())
        return {};
    result.fill(Qt::transparent);
    if (paint.kind == Kind::Layers) {
        drawInto(result, bounds, paint);
    } else if (paint.kind == Kind::Composite) {
        QImage source = surface(bounds);
        if (source.isNull())
            return {};
        source.fill(Qt::transparent);
        drawInto(result, bounds, *paint.children[0]);
        drawInto(source, bounds, *paint.children[1]);
        composite(result, source, paint.mode);
    }
    return result;
}
}

Glyph renderGlyph(const QByteArray& colr, const QByteArray& cpal, const QRawFont& font,
                  quint32 glyph, const QTransform& transform, const QColor& foreground,
                  bool aliased, ScanOutline scan)
{
    if (glyph > 0xffff || cpal.isEmpty() || !transform.isAffine())
        return {Glyph::Unsupported};
    bool found = false;
    Graph graph(colr, cpal, font, foreground);
    const auto paint = graph.glyph(quint16(glyph), transform, found);
    if (!found)
        return {};
    if (!paint || !paint->bounds)
        return {Glyph::Unsupported};
    const QRectF area = *paint->bounds;
    if (area.isEmpty())
        return {Glyph::Rendered};
    constexpr int maxCoordinate = 1 << 24;
    if (!(area.left() >= -maxCoordinate && area.top() >= -maxCoordinate
          && area.right() <= maxCoordinate && area.bottom() <= maxCoordinate))
        return {Glyph::Unsupported};
    const QRect bounds = area.toAlignedRect();
    if (bounds.width() > 4096 || bounds.height() > 4096 || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return {Glyph::Unsupported};
    Renderer renderer(aliased, scan);
    auto surface = renderer.draw(*paint, bounds);
    if (!renderer.succeeded() || surface.isNull())
        return {Glyph::Unsupported};
    auto image = std::move(surface).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {Glyph::Unsupported};
    return {Glyph::Rendered, std::move(image), bounds.topLeft()};
}
}
