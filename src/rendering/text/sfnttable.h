#pragma once

#include <QByteArrayView>
#include <QtEndian>

namespace Sfnt {

struct Table {
    QByteArrayView bytes;

    bool contains(qsizetype at, qsizetype size) const
    {
        return at >= 0 && size >= 0 && at <= bytes.size() && size <= bytes.size() - at;
    }

    // The caller checks the table's bounds before reading a field.
    quint8 u8(qsizetype at) const { return quint8(bytes[at]); }
    quint16 u16(qsizetype at) const { return qFromBigEndian<quint16>(bytes.data() + at); }
    quint32 u24(qsizetype at) const { return (quint32(u16(at)) << 8) | u8(at + 2); }
    quint32 u32(qsizetype at) const { return qFromBigEndian<quint32>(bytes.data() + at); }
    qint16 s16(qsizetype at) const { return qFromBigEndian<qint16>(bytes.data() + at); }
    qint32 s32(qsizetype at) const { return qFromBigEndian<qint32>(bytes.data() + at); }
};

}
