#include "DcpEncoder.h"
#include "Crc.h"

#include <QtEndian>

namespace dcp {

QByteArray tagItem(const QByteArray &name, const QByteArray &value)
{
    QByteArray item = name + QByteArray(4, 0) + value;
    qToBigEndian(quint32(value.size() * 8), item.data() + 4);
    return item;
}

QByteArray afPacket(const QByteArray &payload, quint16 seq)
{
    QByteArray p("AF\0\0\0\0\0\0\x90T", 10); // CRC used, revision 1.0, TAG payload
    qToBigEndian(quint32(payload.size()), p.data() + 2);
    qToBigEndian(seq, p.data() + 6);
    p += payload;
    const quint16 crc = crc16(bytes(p), p.size());
    p += char(crc >> 8);
    p += char(crc & 0xFF);
    return p;
}

} // namespace dcp
