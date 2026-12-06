#include "rendering/sbixglyph.h"

#include <QBuffer>
#include <QImageReader>
#include <QtEndian>
#include <cmath>

namespace Sbix {
namespace {
quint16 u16(QByteArrayView bytes, qsizetype index)
{
    return qFromBigEndian<quint16>(bytes.data() + index);
}

quint32 u32(QByteArrayView bytes, qsizetype index)
{
    return qFromBigEndian<quint32>(bytes.data() + index);
}

QByteArrayView record(QByteArrayView strike, quint16 glyphCount, quint32 glyph)
{
    if (glyph >= glyphCount)
        return {};
    const qsizetype index = 4 + 4 * qsizetype(glyph);
    const qint64 start = u32(strike, index);
    const qint64 end = u32(strike, index + 4);
    if (start < 4 + 4 * (qint64(glyphCount) + 1) || end > strike.size() || end - start < 8)
        return {};
    return strike.sliced(start, end - start);
}
}

MappedTable::MappedTable(const QString& file, int faceIndex, QByteArrayView tag) : m_file(file)
{
    if (file.isEmpty() || faceIndex < 0 || !m_file.open(QIODevice::ReadOnly))
        return;

    auto header = m_file.read(12);
    if (header.size() != 12)
        return;
    if (header.first(4) == "ttcf") {
        const qint64 count = u32(header, 8);
        if (faceIndex >= count || !m_file.seek(12 + 4 * qint64(faceIndex)))
            return;
        const auto offset = m_file.read(4);
        if (offset.size() != 4 || !m_file.seek(u32(offset, 0)))
            return;
        header = m_file.read(12);
        if (header.size() != 12)
            return;
    } else if (faceIndex != 0) {
        return;
    }

    const qsizetype count = u16(header, 4);
    const auto directory = m_file.read(count * 16);
    if (directory.size() != count * 16)
        return;
    for (qsizetype i = 0; i < directory.size(); i += 16) {
        if (QByteArrayView(directory).sliced(i, 4) != tag)
            continue;
        const qint64 offset = u32(directory, i + 8);
        const qint64 size = u32(directory, i + 12);
        if (size > 0 && size <= m_file.size() - offset)
            m_mapping = m_file.map(offset, size);
        if (m_mapping)
            m_bytes = QByteArrayView(reinterpret_cast<const char*>(m_mapping), size);
        return;
    }
}

MappedTable::~MappedTable()
{
    if (m_mapping)
        m_file.unmap(m_mapping);
}

Glyph readGlyph(QByteArrayView table, quint16 glyphCount, quint32 glyph, qreal devicePixelsPerEm)
{
    if (table.size() < 8 || u16(table, 0) != 1 || !(u16(table, 2) & 1)
        || glyph >= glyphCount || !std::isfinite(devicePixelsPerEm) || devicePixelsPerEm <= 0)
        return {};

    const qint64 strikeCount = u32(table, 4);
    const qint64 headerSize = 8 + 4 * strikeCount;
    if (headerSize > table.size())
        return {};

    QByteArrayView selected;
    qreal selectedPixels = 0;
    bool mirrored = false;
    // CoreText 26B131 uses the first strike with image data at or above
    // round(device size), otherwise the last available smaller strike.
    const qreal target = std::round(devicePixelsPerEm);
    for (qsizetype i = 0; i < strikeCount; ++i) {
        const qint64 start = u32(table, 8 + 4 * i);
        if (start < headerSize || table.size() - start < 4 + 4 * (qint64(glyphCount) + 1))
            continue;
        const auto strike = table.sliced(start);
        const qreal pixels = qreal(u16(strike, 0)) * u16(strike, 2) / 72;
        auto candidate = record(strike, glyphCount, glyph);
        if (candidate.isEmpty() || pixels <= 0)
            continue;
        const auto tag = candidate.sliced(4, 4);
        const bool flip = tag == QByteArrayView("flip");
        if (flip || tag == QByteArrayView("dupe")) {
            if (candidate.size() < 10)
                continue;
            candidate = record(strike, glyphCount, u16(candidate, 8));
            if (candidate.isEmpty())
                continue;
        }
        selected = candidate;
        selectedPixels = pixels;
        mirrored = flip;
        if (pixels >= target)
            break;
    }
    if (selected.isEmpty())
        return {};

    const auto tag = selected.sliced(4, 4);
    QByteArray format;
    if (tag == QByteArrayView("png "))
        format = "png";
    else if (tag == QByteArrayView("jpg "))
        format = "jpeg";
    else if (tag == QByteArrayView("tiff"))
        format = "tiff";
    else
        return {Glyph::Unsupported};

    QBuffer buffer;
    buffer.setData(QByteArray::fromRawData(selected.data() + 8, selected.size() - 8));
    if (!buffer.open(QIODevice::ReadOnly))
        return {Glyph::Unsupported};
    QImageReader reader(&buffer, format);
    const QSize size = reader.size();
    constexpr int maxDimension = 4096;
    constexpr qint64 maxPixels = 4 * 1024 * 1024;
    if (size.isEmpty() || size.width() > maxDimension || size.height() > maxDimension
        || qint64(size.width()) * size.height() > maxPixels)
        return {Glyph::Unsupported};
    QImage image = reader.read();
    if (image.isNull())
        return {Glyph::Unsupported};
    if (mirrored)
        image = image.flipped(Qt::Horizontal);
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {Glyph::Unsupported};

    Glyph result;
    result.status = Glyph::Decoded;
    result.image = image;
    result.bottomLeft = QPoint(qint16(u16(selected, 0)), qint16(u16(selected, 2)));
    result.pixelsPerEm = selectedPixels;
    result.drawOutline = u16(table, 2) & 2;
    return result;
}
}
