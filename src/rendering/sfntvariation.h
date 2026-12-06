#pragma once

#include "rendering/sfnttable.h"

#include <QHash>
#include <QRawFont>
#include <private/qfontengine_p.h>
#include <private/qrawfont_p.h>
#include <cmath>

namespace SfntVariation {

using Offset = qsizetype;

constexpr quint32 noVariation = 0xffffffff;
constexpr qreal fractionScale = 16384;
constexpr qreal fixedScale = 65536;

class VariationStore
{
public:
    VariationStore(const Sfnt::Table& table, Offset map, Offset store, const QList<qreal>& coordinates)
        : m_table(table), m_map(map), m_store(store), m_coordinates(coordinates) {}

    qreal delta(quint32 index);
    bool exhausted() const { return m_remaining < 0; }
    bool invalid() const { return m_invalid; }

private:
    quint32 mapIndex(quint32 index);
    qreal scalar(Offset axes, int region, int axisCount);

    Sfnt::Table m_table;
    Offset m_map;
    Offset m_store;
    const QList<qreal>& m_coordinates;
    QHash<int, qreal> m_scalars;
    QHash<quint32, qreal> m_deltas;
    bool m_invalid = false;
    qint64 m_remaining = 1024 * 1024;
};

inline quint32 VariationStore::mapIndex(quint32 index)
{
    if (!m_map)
        return index;
    if (!m_table.contains(m_map, 4)) {
        m_invalid = true;
        return index;
    }
    const int format = m_table.u8(m_map);
    if (format > 1 || !m_table.contains(m_map, format ? 6 : 4)) {
        m_invalid = true;
        return index;
    }
    const quint32 count = format ? m_table.u32(m_map + 2) : m_table.u16(m_map + 2);
    const int entry = m_table.u8(m_map + 1);
    const int width = ((entry >> 4) & 3) + 1;
    const int bits = (entry & 15) + 1;
    const Offset first = m_map + (format ? 6 : 4);
    if (!count || bits > width * 8 || !m_table.contains(first, Offset(count) * width)) {
        m_invalid = true;
        return index;
    }
    const Offset at = first + Offset(qMin(index, count - 1)) * width;
    quint32 value = 0;
    for (int i = 0; i < width; ++i)
        value = (value << 8) | m_table.u8(at + i);
    const auto outer = value >> bits;
    if (outer > 0xffff) {
        m_invalid = true;
        return index;
    }
    return (outer << 16) | (value & ((1u << bits) - 1));
}

inline qreal VariationStore::scalar(Offset axes, int region, int axisCount)
{
    const auto cached = m_scalars.constFind(region);
    if (cached != m_scalars.cend())
        return *cached;
    const int count = int(qMin<qsizetype>(axisCount, m_coordinates.size()));
    m_remaining -= count;
    if (exhausted())
        return 0;

    qreal result = 1;
    for (int axis = 0; axis < count; ++axis, axes += 6) {
        const qreal start = m_table.s16(axes);
        const qreal peak = m_table.s16(axes + 2);
        const qreal end = m_table.s16(axes + 4);
        if (peak == 0 || start > peak || peak > end || (start < 0 && end > 0))
            continue;
        const qreal coordinate = m_coordinates[axis];
        if (coordinate < start || coordinate > end) {
            result = 0;
            break;
        }
        if (coordinate < peak)
            result *= (coordinate - start) / (peak - start);
        else if (coordinate > peak)
            result *= (end - coordinate) / (end - peak);
    }
    m_scalars.insert(region, result);
    return result;
}

inline qreal VariationStore::delta(quint32 index)
{
    if (index == noVariation || exhausted())
        return 0;
    if (!m_store || !m_table.contains(m_store, 8) || m_table.u16(m_store) != 1) {
        m_invalid = true;
        return 0;
    }
    index = mapIndex(index);
    if (index == noVariation)
        return 0;
    const auto cached = m_deltas.constFind(index);
    if (cached != m_deltas.cend())
        return *cached;

    const int outer = index >> 16;
    const int inner = index & 0xffff;
    const Offset offset = m_store + 8 + outer * 4;
    if (outer >= m_table.u16(m_store + 6) || !m_table.contains(offset, 4)) {
        m_invalid = true;
        return 0;
    }
    const Offset data = m_store + m_table.u32(offset);
    const Offset regions = m_store + m_table.u32(m_store + 2);
    if (data == m_store || regions == m_store || !m_table.contains(data, 6)
        || !m_table.contains(regions, 4) || inner >= m_table.u16(data)) {
        m_invalid = true;
        return 0;
    }

    const int flags = m_table.u16(data + 2);
    const int wideCount = flags & 0x7fff;
    const int regionCount = m_table.u16(data + 4);
    const int axisCount = m_table.u16(regions);
    const int availableRegions = m_table.u16(regions + 2);
    const Offset indices = data + 6;
    const Offset axes = regions + 4;
    if (wideCount > regionCount || !m_table.contains(indices, regionCount * 2)
        || !m_table.contains(axes, Offset(axisCount) * availableRegions * 6)) {
        m_invalid = true;
        return 0;
    }

    const int narrow = (flags & 0x8000) ? 2 : 1;
    const int stride = (regionCount + wideCount) * narrow;
    Offset entry = indices + regionCount * 2 + Offset(inner) * stride;
    if (!m_table.contains(entry, stride)) {
        m_invalid = true;
        return 0;
    }

    m_remaining -= regionCount;
    qreal result = 0;
    for (int i = 0; i < regionCount && !exhausted(); ++i) {
        const int width = i < wideCount ? narrow * 2 : narrow;
        const int region = m_table.u16(indices + i * 2);
        if (region < availableRegions) {
            const qreal weight = scalar(axes + Offset(region) * axisCount * 6, region, axisCount);
            const auto value = width == 4 ? m_table.s32(entry)
                : (width == 2 ? m_table.s16(entry) : qint8(m_table.u8(entry)));
            result = std::fma(weight, value, result);
        } else {
            m_invalid = true;
        }
        entry += width;
    }
    m_deltas.insert(index, result);
    return result;
}

inline QList<qreal> remapCoordinates(const Sfnt::Table& avar, QList<qreal> coordinates)
{
    if (!avar.contains(0, 8) || avar.u16(2) != 0)
        return coordinates;
    const auto version = avar.u16(0);
    const int count = avar.u16(6);
    if ((version != 1 && version != 2)
        || (count != coordinates.size() && !(version == 2 && count == 0)))
        return coordinates;

    auto mapped = coordinates;
    Offset at = 8;
    for (int axis = 0; axis < count; ++axis) {
        if (!avar.contains(at, 2))
            return coordinates;
        const int pairs = avar.u16(at);
        at += 2;
        if (!avar.contains(at, pairs * 4))
            return coordinates;
        const qreal input = coordinates[axis];
        if (pairs && input == avar.s16(at))
            mapped[axis] = avar.s16(at + 2);
        for (int i = 1; i < pairs; ++i) {
            const Offset right = at + i * 4;
            const qreal lo = avar.s16(right - 4);
            const qreal hi = avar.s16(right);
            if (lo < input && input <= hi) {
                const qreal from = avar.s16(right - 2);
                const qreal to = avar.s16(right + 2);
                mapped[axis] = std::round(from + (to - from) * (input - lo) / (hi - lo));
                break;
            }
        }
        at += pairs * 4;
    }

    if (version == 2 && avar.contains(at, 8)) {
        const auto input = mapped;
        VariationStore adjustment(avar, avar.u32(at), avar.u32(at + 4), input);
        for (qsizetype axis = 0; axis < mapped.size(); ++axis) {
            mapped[axis] = qBound(-fractionScale, input[axis] + std::round(adjustment.delta(quint32(axis))),
                                  fractionScale);
        }
        if (adjustment.exhausted())
            return input;
    }
    return mapped;
}

inline QList<qreal> readVariationCoordinates(const QRawFont& font)
{
    const auto fvarBytes = font.fontTable("fvar");
    const Sfnt::Table fvar{fvarBytes};
    if (!fvar.contains(0, 16) || fvar.u16(0) != 1)
        return {};
    const Offset axes = fvar.u16(4);
    const Offset count = fvar.u16(8);
    const Offset axisSize = fvar.u16(10);
    const Offset instanceCount = fvar.u16(12);
    const Offset instanceSize = fvar.u16(14);
    if (axisSize < 20 || !fvar.contains(axes, count * axisSize))
        return {};
    const auto id = QRawFontPrivate::get(font)->fontEngine->faceId();
    const Offset instance = axes + count * axisSize + id.instanceIndex * instanceSize;
    const bool named = id.instanceIndex >= 0 && id.instanceIndex < instanceCount
        && instanceSize >= 4 + count * 4 && fvar.contains(instance, instanceSize);
    QList<qreal> coordinates;
    coordinates.reserve(count);
    for (Offset axis = 0; axis < count; ++axis) {
        const Offset record = axes + axis * axisSize;
        const auto tag = QFont::Tag::fromValue(fvar.u32(record));
        const qreal minimum = fvar.s32(record + 4) / fixedScale;
        const qreal initial = fvar.s32(record + 8) / fixedScale;
        const qreal maximum = fvar.s32(record + 12) / fixedScale;
        qreal user = named ? fvar.s32(instance + 4 + axis * 4) / fixedScale : initial;
        if (tag) {
            const auto explicitValue = id.variableAxes.constFind(*tag);
            if (explicitValue != id.variableAxes.cend())
                user = *explicitValue;
        }
        qreal coordinate = 0;
        if (minimum <= initial && initial <= maximum && std::isfinite(user)) {
            user = qBound(minimum, user, maximum);
            if (user < initial)
                coordinate = (user - initial) / (initial - minimum);
            else if (user > initial)
                coordinate = (user - initial) / (maximum - initial);
        }
        coordinates.append(std::round(coordinate * fractionScale));
    }
    const auto avar = font.fontTable("avar");
    return remapCoordinates(Sfnt::Table{avar}, std::move(coordinates));
}

} // namespace SfntVariation
