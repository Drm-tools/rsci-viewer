#include "RsciControl.h"
#include "dcp/DcpEncoder.h"

#include <QtEndian>
#include <cmath>

namespace rsci::control {
namespace {
template <typename T> QByteArray bigEndian(T v)
{
    QByteArray a(sizeof(T), 0);
    qToBigEndian(v, a.data());
    return a;
}
} // namespace

Command activate(bool on) { return {"cact", on ? "1" : "0"}; }
Command frequency(quint32 hz) { return {"cfre", bigEndian(hz)}; }
Command demodulation(const QByteArray &type) { return {"cdmo", type.leftJustified(4, '_', true)}; }
Command bandwidth(double khz, bool atLeast)
{
    // Byte1 (signed) + Byte2 / 256
    return {atLeast ? "cbwg" : "cbws", bigEndian(qint16(std::lround(qBound(0.0, khz * 256, 32767.0))))};
}
Command service(int shortId) { return {"cser", QByteArray(1, char(shortId))}; }
Command recordIq(bool start) { return {"crec", start ? "iq_1" : "iq_0"}; }
Command recordProfile(char profile, bool start)
{
    return {"crec", QByteArray("st") + QChar::fromLatin1(profile).toLower().toLatin1() + (start ? '1' : '0')};
}
Command profile(char profile) { return {"cpro", QByteArray(1, profile)}; }

std::pair<int, int> definedSince(const Command &c)
{
    if (c.tag == "cpro")
        return {3, 2};
    if (c.tag == "crec" && c.value.startsWith("str"))
        return {3, 1};
    if (c.tag == "cdmo" && c.value != "drm_" && c.value != "am__")
        return c.value == "drm+" ? std::pair(4, 0) : std::pair(3, 2);
    return {3, 0};
}

QByteArray packet(const Command &command, quint16 seq, int major, int minor)
{
    return dcp::afPacket(dcp::tagItem("*ptr", "RSCI" + bigEndian(quint16(major)) + bigEndian(quint16(minor)))
                             + dcp::tagItem(command.tag, command.value), seq);
}

} // namespace rsci::control
