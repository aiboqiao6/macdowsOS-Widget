#include "rendering/sbitglyph.h"

#include <QBuffer>
#include <QPainter>
#include <QImageReader>
#include <QtEndian>
#include <limits>

namespace Sbit {
namespace {
using Offset = qsizetype;
constexpr int strikeBytes = 48;

bool contains(QByteArrayView bytes, Offset at, Offset length)
{
    return at >= 0 && length >= 0 && at <= bytes.size() && length <= bytes.size() - at;
}

quint8 u8(QByteArrayView bytes, Offset at) { return quint8(bytes[at]); }
qint8 s8(QByteArrayView bytes, Offset at) { return qint8(u8(bytes, at)); }
quint16 u16(QByteArrayView bytes, Offset at) { return qFromBigEndian<quint16>(bytes.data() + at); }
quint32 u32(QByteArrayView bytes, Offset at) { return qFromBigEndian<quint32>(bytes.data() + at); }

Offset lowerGlyph(QByteArrayView table, Offset count, Offset start, int stride, quint16 glyph)
{
    Offset lo = 0;
    Offset hi = count;
    while (lo < hi) {
        const Offset mid = lo + (hi - lo) / 2;
        if (u16(table, start + mid * stride) < glyph)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

struct Record {
    int format = 0;
    QByteArrayView metrics;
    QByteArrayView data;
};

Record findRecord(QByteArrayView index, Offset ranges, QByteArrayView data, quint16 glyph)
{
    const Offset row = lowerGlyph(index, ranges, 2, 8, glyph);
    if (row == ranges || u16(index, 8 * row) > glyph)
        return {};
    const quint16 first = u16(index, 8 * row);
    const quint16 last = u16(index, 8 * row + 2);
    const Offset subtable = u32(index, 8 * row + 4);
    if (subtable < ranges * 8 || !contains(index, subtable, 8))
        return {-1};
    auto sub = index.sliced(subtable);
    const int format = u16(sub, 0);
    const int imageFormat = u16(sub, 2);
    const Offset base = u32(sub, 4);
    const int slot = glyph - first;
    Offset start = 0;
    Offset end = 0;
    QByteArrayView metrics;

    switch (format) {
    case 1:
    case 3: {
        const int width = format == 1 ? 4 : 2;
        if (!contains(sub, 8, Offset(last - first + 2) * width))
            return {-1};
        const Offset at = 8 + slot * width;
        start = width == 4 ? u32(sub, at) : u16(sub, at);
        end = width == 4 ? u32(sub, at + width) : u16(sub, at + width);
        break;
    }
    case 2:
    case 5: {
        if (!contains(sub, 8, format == 2 ? 12 : 16))
            return {-1};
        Offset entry = slot;
        if (format == 5) {
            const Offset length = u32(sub, 20);
            if (length > 65536 || !contains(sub, 24, 2 * length))
                return {-1};
            entry = lowerGlyph(sub, length, 24, 2, glyph);
            if (entry == length || u16(sub, 24 + 2 * entry) != glyph)
                return {};
        }
        const Offset size = u32(sub, 8);
        start = entry * size;
        end = start + size;
        metrics = sub.sliced(12, 8);
        break;
    }
    case 4: {
        if (!contains(sub, 8, 4))
            return {-1};
        const Offset length = u32(sub, 8);
        if (length > 65536 || !contains(sub, 12, 4 * (length + 1)))
            return {-1};
        const Offset entry = lowerGlyph(sub, length, 12, 4, glyph);
        if (entry == length || u16(sub, 12 + 4 * entry) != glyph)
            return {};
        start = u16(sub, 14 + 4 * entry);
        end = u16(sub, 18 + 4 * entry);
        break;
    }
    default:
        return {-1};
    }
    if (end == start)
        return {};
    if (base < 4 || end < start || !contains(data, base, end))
        return {-1};
    return {imageFormat ? imageFormat : -1, metrics, data.sliced(base + start, end - start)};
}

QImage png(QByteArrayView payload, const QSize& size)
{
    if (!contains(payload, 0, 4))
        return {};
    const Offset length = u32(payload, 0);
    if (!length || !contains(payload, 4, length))
        return {};
    QBuffer buffer;
    buffer.setData(QByteArray::fromRawData(payload.data() + 4, length));
    if (!buffer.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&buffer, "png");
    if (reader.size() != size)
        return {};
    return reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage raw(QByteArrayView payload, const QSize& size, int depth, bool byteAligned)
{
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 32)
        return {};
    const int rowBits = size.width() * depth;
    const int stride = byteAligned ? (rowBits + 7) & ~7 : rowBits;
    const Offset total = ((size.height() - 1) * stride + rowBits + 7) / 8;
    if (payload.size() < total)
        return {};

    QImage image(size, depth == 32 ? QImage::Format_ARGB32_Premultiplied : QImage::Format_Grayscale8);
    if (image.isNull())
        return {};
    if (depth == 32) {
        for (int y = 0; y < size.height(); ++y) {
            const auto* source = reinterpret_cast<const uchar*>(payload.data() + y * stride / 8);
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < size.width(); ++x, source += 4) {
                const auto a = source[3];
                row[x] = qRgba(qMin(a, source[2]), qMin(a, source[1]), qMin(a, source[0]), a);
            }
        }
        return image;
    }

    const int mask = (1 << depth) - 1;
    for (int y = 0; y < size.height(); ++y) {
        auto* row = image.scanLine(y);
        for (int x = 0, bit = y * stride; x < size.width(); ++x, bit += depth) {
            const int value = (u8(payload, bit / 8) >> (8 - depth - (bit & 7))) & mask;
            row[x] = uchar(value * (255 / mask));
        }
    }
    return image;
}

struct Strike {
    QByteArrayView index;
    QByteArrayView data;
    Offset ranges = 0;
    QSize ppem;
    int bitDepth = 0;
    int version = 0;
};

QImage decode(const Strike& strike, const Record& record, QPoint& topLeft, bool& blank, int depth, int& remaining);

QImage composite(const Strike& strike, QByteArrayView payload, const QSize& size, int depth, int& remaining)
{
    if (payload.size() < 2 || depth >= 16)
        return {};
    const int count = u16(payload, 0);
    if (!contains(payload, 2, 4 * count) || count > remaining)
        return {};
    const bool color = strike.bitDepth == 32;
    QImage image(size, color ? QImage::Format_ARGB32_Premultiplied : QImage::Format_Grayscale8);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    for (int i = 0; i < count; ++i) {
        const Offset entry = 2 + 4 * i;
        const auto component = findRecord(strike.index, strike.ranges, strike.data, u16(payload, entry));
        QPoint bearing;
        bool blank = false;
        const auto pixels = decode(strike, component, bearing, blank, depth + 1, remaining);
        if (blank)
            continue;
        if (pixels.isNull() || pixels.format() != image.format())
            return {};
        const QPoint offset(s8(payload, entry + 2), s8(payload, entry + 3));
        if (color) {
            QPainter painter(&image);
            painter.drawImage(offset, pixels);
            continue;
        }
        const QRect area = image.rect().intersected(QRect(offset, pixels.size()));
        for (int y = area.top(); y <= area.bottom(); ++y) {
            const auto* source = pixels.constScanLine(y - offset.y());
            auto* row = image.scanLine(y);
            for (int x = area.left(); x <= area.right(); ++x)
                row[x] = qMax(row[x], source[x - offset.x()]);
        }
    }
    return image;
}

QImage decode(const Strike& strike, const Record& record, QPoint& topLeft, bool& blank, int depth, int& remaining)
{
    if (--remaining < 0)
        return {};
    int inlineBytes = 0;
    switch (record.format) {
    case 1: case 2: case 8: case 17:
        inlineBytes = 5;
        break;
    case 6: case 7: case 9: case 18:
        inlineBytes = 8;
        break;
    case 5: case 19:
        break;
    default:
        return {};
    }

    if (record.data.size() < inlineBytes)
        return {};
    const auto metrics = inlineBytes ? record.data.first(inlineBytes) : record.metrics;
    if (metrics.size() < 5)
        return {};
    const QSize size(u8(metrics, 1), u8(metrics, 0));
    topLeft = QPoint(s8(metrics, 2), -s8(metrics, 3));
    if (size.isEmpty()) {
        blank = record.format < 17;
        return {};
    }
    auto payload = record.data.sliced(inlineBytes);
    if (record.format >= 17)
        return strike.version == 3 ? png(payload, size) : QImage{};
    if (record.format == 8) {
        if (payload.isEmpty())
            return {};
        payload = payload.sliced(1);
    }
    if (record.format == 8 || record.format == 9)
        return composite(strike, payload, size, depth, remaining);
    return raw(payload, size, strike.bitDepth, record.format == 1 || record.format == 6);
}

QSize substituteSize(QByteArrayView table, const QSize& target)
{
    if (!contains(table, 0, 8) || u32(table, 0) != 0x00020000)
        return {};
    const Offset count = u32(table, 4);
    if (!contains(table, 8, 28 * count))
        return {};
    for (Offset i = 0; i < count; ++i) {
        const Offset pos = 8 + 28 * i + 24;
        if (target == QSize(u8(table, pos), u8(table, pos + 1)))
            return QSize(u8(table, pos + 2), u8(table, pos + 3));
    }
    return {};
}

struct Rank {
    int group;
    int distance;
    bool operator<(const Rank& b) const
    {
        return group < b.group || (group == b.group && distance < b.distance);
    }
};

Rank rankStrike(const QSize& strike, const QSize& target, const QSize& alias, bool color, bool bitmapOnly)
{
    if (strike == target)
        return {0, 0};
    if (strike == alias)
        return {1, 0};
    if (!color && !bitmapOnly)
        return {std::numeric_limits<int>::max(), 0};
    const int dx = strike.width() - target.width();
    const int dy = strike.height() - target.height();
    if (color)
        return {dx >= 0 && dy >= 0 ? 2 : 3, qAbs(dx) + qAbs(dy)};
    if (strike.width() == 2 * target.width() && strike.height() == 2 * target.height())
        return {2, 0};
    if (target.width() == 2 * strike.width() && target.height() == 2 * strike.height())
        return {3, 0};
    return {4, qAbs(qMin(dx, dy)) * 2 + int(dx <= 0 && dy <= 0)};
}
}

Glyph readGlyph(QByteArrayView location, QByteArrayView data, QByteArrayView scaling,
                quint32 glyph, const QSize& target, bool bitmapOnly)
{
    if (glyph > 65535 || target.isEmpty() || target.width() > 65535 || target.height() > 65535)
        return {};
    if (!contains(location, 0, 8) || !contains(data, 0, 4))
        return {Glyph::Unsupported};
    const auto version = u32(location, 0);
    if ((version != 0x00020000 && version != 0x00030000) || version != u32(data, 0))
        return {Glyph::Unsupported};

    const Offset count = u32(location, 4);
    const Offset firstIndex = 8 + strikeBytes * count;
    if (firstIndex > location.size())
        return {Glyph::Unsupported};
    const bool color = version == 0x00030000;
    const QSize alias = color ? QSize() : substituteSize(scaling, target);
    Rank best{std::numeric_limits<int>::max(), 0};
    Strike selected;
    Record record;
    bool invalid = false;
    for (Offset i = 0; i < count; ++i) {
        const Offset at = 8 + strikeBytes * i;
        const auto size = location.sliced(at, strikeBytes);
        const QSize ppem(u8(size, 44), u8(size, 45));
        if (ppem.isEmpty() || !(u8(size, 47) & 1) || glyph < u16(size, 40) || glyph > u16(size, 42))
            continue;
        const Rank rank = rankStrike(ppem, target, alias, color, bitmapOnly);
        if (!(rank < best))
            continue;
        const Offset start = u32(size, 0);
        const Offset length = u32(size, 4);
        const Offset ranges = u32(size, 8);
        if (start < firstIndex || !contains(location, start, length) || ranges * 8 > length) {
            invalid = true;
            continue;
        }
        const Strike strike{location.sliced(start, length), data, ranges, ppem, u8(size, 46), int(version >> 16)};
        const auto candidate = findRecord(strike.index, ranges, data, quint16(glyph));
        if (candidate.format < 0) {
            invalid = true;
        } else if (candidate.format) {
            record = candidate;
            selected = strike;
            best = rank;
            if (best.group == 0)
                break;
        }
    }
    if (!record.format)
        return {invalid ? Glyph::Unsupported : Glyph::Missing};
    int remaining = 256;
    QPoint topLeft;
    bool blank = false;
    auto pixels = decode(selected, record, topLeft, blank, 0, remaining);
    if (pixels.isNull() && !blank)
        return {Glyph::Unsupported};
    return {Glyph::Decoded, std::move(pixels), topLeft, selected.ppem};
}
}
