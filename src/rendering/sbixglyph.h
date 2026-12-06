#pragma once

#include <QByteArrayView>
#include <QImage>
#include <QFile>
#include <QPoint>

namespace Sbix {
struct Glyph {
    enum Status { Missing, Unsupported, Decoded };
    Status status = Missing;
    QImage image;
    QPoint bottomLeft;
    qreal pixelsPerEm = 0;
    bool drawOutline = false;
};

class MappedTable final
{
public:
    MappedTable(const QString& file, int faceIndex, QByteArrayView tag = "sbix");
    ~MappedTable();
    QByteArrayView data() const { return m_bytes; }

private:
    QFile m_file;
    QByteArrayView m_bytes;
    uchar* m_mapping = nullptr;
};

Glyph readGlyph(QByteArrayView table, quint16 glyphCount, quint32 glyph, qreal devicePixelsPerEm);
}
