#pragma once
#include <QByteArray>

namespace dcp {

// `name` has four characters; the value is a whole number of bytes.
QByteArray tagItem(const QByteArray &name, const QByteArray &value);
// Wraps a TAG packet into an AF packet with CRC (ETSI TS 102 821 clause 6.1).
QByteArray afPacket(const QByteArray &payload, quint16 seq);

} // namespace dcp
