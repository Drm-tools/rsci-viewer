#pragma once
#include <QByteArray>

namespace dcp {

// CRC-16 of ETSI TS 102 821 annex A: x^16+x^12+x^5+1, preset to ones, inverted.
// The DRM SDC (ETSI ES 201 980) uses the same one.
quint16 crc16(const uchar *data, qsizetype size);

// CRC-8 of the DRM FAC: x^8+x^4+x^3+x^2+1, preset to ones, inverted.
quint8 crc8(const uchar *data, qsizetype size);

inline const uchar *bytes(const QByteArray &a) { return reinterpret_cast<const uchar *>(a.constData()); }

} // namespace dcp
