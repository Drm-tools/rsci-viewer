#pragma once
#include <QByteArray>

namespace rsci {

// MSb-first reader. Reading past the end gives zeros and clears ok().
class BitReader
{
public:
    explicit BitReader(const QByteArray &data, qsizetype bits = -1)
        : m_data(data), m_bits(bits < 0 ? data.size() * 8 : qMin(bits, data.size() * 8)) {}

    quint32 u(int count)
    {
        quint32 v = 0;
        for (int i = 0; i < count; ++i) {
            v <<= 1;
            if (m_pos < m_bits)
                v |= (uchar(m_data.at(m_pos / 8)) >> (7 - m_pos % 8)) & 1;
            else
                m_ok = false;
            ++m_pos;
        }
        return v;
    }
    int s8() { return qint8(u(8)); }
    int s16() { return qint16(u(16)); }
    double fixedS() { return s16() / 256.0; }     // Byte1 signed + Byte2/256
    double fixedU() { return int(u(16)) / 256.0; } // Byte1 unsigned + Byte2/256
    void skip(qsizetype count)
    {
        m_pos += count;
        if (m_pos > m_bits)
            m_ok = false;
    }
    qsizetype left() const { return qMax<qsizetype>(0, m_bits - m_pos); }
    bool ok() const { return m_ok; }

private:
    QByteArray m_data;
    qsizetype m_bits;
    qsizetype m_pos = 0;
    bool m_ok = true;
};

} // namespace rsci
