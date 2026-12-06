#pragma once

#include <QByteArrayView>
#include <QImage>
#include <QPoint>
#include <QSize>

namespace Sbit {
struct Glyph {
    enum Status { Missing, Unsupported, Decoded };
    Status status = Missing;
    // 灰阶图保存覆盖率，彩色图使用预乘 ARGB。
    QImage image;
    QPoint topLeft;
    QSize pixelsPerEm;
};

// location / data 对应 CBLC / CBDT 或 EBLC / EBDT。
Glyph readGlyph(QByteArrayView location, QByteArrayView data, QByteArrayView scaling,
                quint32 glyph, const QSize& target, bool bitmapOnly = false);
}
