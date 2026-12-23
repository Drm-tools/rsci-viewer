#include "DrmChannels.h"
#include "BitReader.h"
#include "dcp/Crc.h"

#include <QDate>
#include <QStringList>
#include <QTime>

namespace rsci {
namespace {

QString pick(const QStringList &list, int i)
{
    return i >= 0 && i < list.size() ? list.at(i) : QStringLiteral("reserved (%1)").arg(i);
}

QString hex(const QByteArray &a) { return QString::fromLatin1(a.toHex(' ').toUpper()); }

QString frequency(BitReader &r)
{
    const bool times10 = r.u(1);
    const quint32 v = r.u(15);
    return QStringLiteral("%1 kHz").arg(times10 ? v * 10 : v);
}

QString hhmm(int minutes)
{
    return QStringLiteral("%1:%2").arg(minutes / 60, 2, 10, QLatin1Char('0')).arg(minutes % 60, 2, 10, QLatin1Char('0'));
}

QString shortIdFlags(int flags)
{
    QStringList ids;
    for (int i = 0; i < 4; ++i)
        if (flags & (8 >> i))
            ids << QString::number(i);
    return ids.isEmpty() ? QStringLiteral("none") : ids.join(QLatin1Char(','));
}

QString audioInfo(BitReader &r, int &shortId)
{
    shortId = int(r.u(2));
    const int stream = int(r.u(2));
    const int coding = int(r.u(2));
    const bool sbr = r.u(1);
    const int mode = int(r.u(2));
    const int rate = int(r.u(3));
    const bool text = r.u(1);
    const bool enhancement = r.u(1);
    QStringList s;
    if (coding == 3) {
        s << QStringLiteral("xHE-AAC")
          << (mode == 0 ? QStringLiteral("mono") : mode == 2 ? QStringLiteral("stereo") : QStringLiteral("reserved mode"))
          << pick({"9.6 kHz", "12 kHz", "16 kHz", "19.2 kHz", "24 kHz", "32 kHz", "38.4 kHz", "48 kHz"}, rate);
    } else if (coding == 0) {
        s << (sbr ? QStringLiteral("AAC + SBR") : QStringLiteral("AAC"))
          << pick({"mono", "parametric stereo", "stereo", "reserved mode"}, mode)
          << (rate == 1 ? QStringLiteral("12 kHz") : rate == 3 ? QStringLiteral("24 kHz")
                  : rate == 5 ? QStringLiteral("48 kHz") : QStringLiteral("reserved rate"));
    } else {
        // Removed from the DRM standard in 2013, and with it from RSCI 5.0.
        s << (coding == 1 ? QStringLiteral("CELP (reserved since ES 201 980 V4.1.1)")
                          : QStringLiteral("HVXC (reserved since ES 201 980 V4.1.1)"));
    }
    s << QStringLiteral("stream %1").arg(stream);
    if (text)
        s << QStringLiteral("text messages");
    if (enhancement)
        s << QStringLiteral("enhancement");
    return s.join(QStringLiteral(", "));
}

QString applicationInfo(BitReader &r, int &shortId)
{
    shortId = int(r.u(2));
    QStringList s{QStringLiteral("stream %1").arg(r.u(2))};
    const bool packet = r.u(1);
    int domain = 0;
    if (packet) {
        const bool units = r.u(1);
        s << QStringLiteral("packet mode, id %1").arg(r.u(2));
        r.skip(1);
        domain = int(r.u(3));
        s << QStringLiteral("%1 byte packets").arg(r.u(8)) << (units ? QStringLiteral("data units") : QStringLiteral("single packets"));
    } else {
        s << QStringLiteral("synchronous stream");
        r.skip(4);
        domain = int(r.u(3));
    }
    if (domain == 1 && r.left() >= 16) {
        r.skip(5);
        const int app = int(r.u(11));
        const QString name = app == 0x002 ? QStringLiteral("MOT Slideshow") : app == 0x003 ? QStringLiteral("MOT Broadcast Website")
            : app == 0x007 ? QStringLiteral("SPI/EPG") : app == 0x44A ? QStringLiteral("Journaline")
            : QStringLiteral("DAB application 0x%1").arg(app, 3, 16, QLatin1Char('0'));
        s.prepend(name);
    } else {
        s.prepend(QStringLiteral("application domain %1").arg(domain));
    }
    return s.join(QStringLiteral(", "));
}

QString describe(SdcEntity &e, bool hierarchical)
{
    // Byte 0 holds the 4 bits that precede the body proper; its high nibble is padding.
    BitReader r(e.body);
    r.skip(4);
    QStringList s;
    switch (e.type) {
    case 0: {
        const Multiplex m = decodeMultiplex(e.body, hierarchical);
        s << QStringLiteral("protection A=%1 B=%2").arg(m.protectionA).arg(m.protectionB);
        for (size_t i = 0; i < m.streams.size(); ++i)
            s << QStringLiteral("stream %1: %2+%3 bytes").arg(i).arg(m.streams[i].lengthA).arg(m.streams[i].lengthB);
        break;
    }
    case 1:
        e.shortId = int(r.u(2));
        s << QString::fromUtf8(e.body.mid(1));
        break;
    case 3: {
        const bool sync = r.u(1);
        const bool enhancement = r.u(1);
        const bool restricted = r.u(1);
        const bool region = r.u(1);
        if (restricted) {
            s << QStringLiteral("services %1").arg(shortIdFlags(int(r.u(4))));
            r.skip(4);
        }
        if (region) {
            const int regionId = int(r.u(4));
            s << QStringLiteral("region %1, schedule %2").arg(regionId).arg(r.u(4));
        }
        while (r.left() >= 16)
            s << frequency(r);
        s << (sync ? QStringLiteral("synchronous") : QStringLiteral("not synchronous"));
        if (enhancement)
            s << QStringLiteral("enhancement layer");
        break;
    }
    case 4: {
        const int id = int(r.u(4));
        const int days = int(r.u(7));
        const int start = int(r.u(11));
        const int duration = int(r.u(14));
        static const char *names[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
        QString d;
        for (int i = 0; i < 7; ++i)
            if (days & (64 >> i))
                d += QLatin1String(names[i]);
        s << QStringLiteral("schedule %1").arg(id) << d << QStringLiteral("from %1 UTC").arg(hhmm(start))
          << QStringLiteral("for %1 min").arg(duration);
        break;
    }
    case 5:
        s << applicationInfo(r, e.shortId);
        break;
    case 6: {
        s << QStringLiteral("services %1").arg(shortIdFlags(int(r.u(4))));
        const bool same = r.u(1);
        const int id = int(r.u(2));
        r.skip(1);
        s << (same ? QStringLiteral("this multiplex, short Id %1") : QStringLiteral("other multiplex, announcement Id %1")).arg(id);
        s << QStringLiteral("support 0x%1").arg(r.u(10), 3, 16, QLatin1Char('0'));
        s << QStringLiteral("switching 0x%1").arg(r.u(10), 3, 16, QLatin1Char('0'));
        break;
    }
    case 7: {
        s << QStringLiteral("region %1").arg(r.u(4));
        const int lat = qint8(r.u(8));
        const int raw = int(r.u(9));
        const int lon = raw >= 256 ? raw - 512 : raw;
        const int latExtent = int(r.u(7));
        const int lonExtent = int(r.u(8));
        s << QStringLiteral("lat %1°, +%2°").arg(lat).arg(latExtent) << QStringLiteral("lon %1°, +%2°").arg(lon).arg(lonExtent);
        break;
    }
    case 8: {
        const QDate date = QDate(1858, 11, 17).addDays(r.u(17));
        const int hours = int(r.u(5));
        const int minutes = int(r.u(6));
        s << date.toString(Qt::ISODate) + QLatin1Char(' ') + hhmm(hours * 60 + minutes) + QStringLiteral(" UTC");
        if (r.left() >= 8) {
            r.skip(2);
            const bool behind = r.u(1);
            const int half = int(r.u(5));
            s << QStringLiteral("local time UTC%1%2").arg(behind ? QLatin1Char('-') : QLatin1Char('+')).arg(hhmm(half * 30));
        }
        break;
    }
    case 9:
        s << audioInfo(r, e.shortId);
        break;
    case 10: {
        const bool enhancement = r.u(1);
        const int mode = int(r.u(2));
        Fac f;
        f.modeE = r.u(1);
        f.occupancy = int(r.u(3));
        f.interleaver = int(r.u(1));
        f.mscMode = int(r.u(2));
        f.sdcMode = int(r.u(1));
        f.serviceCode = int(r.u(4));
        s << QStringLiteral("next: mode %1").arg(f.modeE ? QStringLiteral("E") : robustnessName(mode)) << f.bandwidthText()
          << QStringLiteral("MSC ") + f.mscText() << QStringLiteral("SDC ") + f.sdcText() << f.servicesText();
        if (enhancement)
            s << QStringLiteral("enhancement layer");
        break;
    }
    case 12: {
        e.shortId = int(r.u(2));
        const QString language = QString::fromLatin1(e.body.mid(1, 3));
        const QString country = QString::fromLatin1(e.body.mid(4, 2));
        s << QStringLiteral("language \"%1\"").arg(language) << QStringLiteral("country \"%1\"").arg(country);
        break;
    }
    case 14: {
        s << QStringLiteral("stream %1").arg(r.u(2));
        r.skip(2);
        const int rows = int(r.u(8));
        const int columns = int(r.u(8));
        s << QStringLiteral("R=%1 C=%2").arg(rows).arg(columns) << QStringLiteral("%1 byte packets").arg(r.u(8));
        break;
    }
    default:
        return hex(e.body.mid(1));
    }
    if (!r.ok())
        return QStringLiteral("truncated: ") + hex(e.body.mid(1));
    return s.join(QStringLiteral(", "));
}

} // namespace

QString FacService::languageName() const
{
    return pick({"not specified", "Arabic", "Bengali", "Chinese (Mandarin)", "Dutch", "English", "French", "German",
                 "Hindi", "Japanese", "Javanese", "Korean", "Portuguese", "Russian", "Spanish", "other"}, language);
}

QString FacService::typeName() const
{
    if (isData)
        return QStringLiteral("data application %1").arg(descriptor);
    return pick({"no programme type", "News", "Current Affairs", "Information", "Sport", "Education", "Drama", "Culture",
                 "Science", "Varied", "Pop Music", "Rock Music", "Easy Listening", "Light Classical", "Serious Classical",
                 "Other Music", "Weather", "Finance/Business", "Children's Programmes", "Social Affairs", "Religion",
                 "Phone In", "Travel", "Leisure", "Jazz Music", "Country Music", "National Music", "Oldies Music",
                 "Folk Music", "Documentary", "not used", "not used (skip)"}, descriptor);
}

QString Fac::identityText() const
{
    return pick({"first frame, AFS index valid", "intermediate frame", "last frame", "first frame, AFS index invalid"}, identity);
}

QString Fac::bandwidthText() const
{
    if (modeE)
        return occupancy == 0 ? QStringLiteral("100 kHz") : QStringLiteral("reserved (%1)").arg(occupancy);
    return pick({"4.5 kHz", "5 kHz", "9 kHz", "10 kHz", "18 kHz", "20 kHz"}, occupancy);
}

QString Fac::interleaverText() const
{
    if (modeE)
        return interleaver == 0 ? QStringLiteral("600 ms") : QStringLiteral("reserved");
    return interleaver == 0 ? QStringLiteral("long, 2 s") : QStringLiteral("short, 400 ms");
}

QString Fac::mscText() const
{
    return modeE ? pick({"16-QAM", "reserved", "reserved", "4-QAM"}, mscMode)
                 : pick({"64-QAM", "64-QAM, hierarchical on I", "64-QAM, hierarchical on I and Q", "16-QAM"}, mscMode);
}

QString Fac::sdcText() const
{
    return modeE ? pick({"4-QAM, rate 0.5", "4-QAM, rate 0.25"}, sdcMode) : pick({"16-QAM, rate 0.5", "4-QAM, rate 0.5"}, sdcMode);
}

QString Fac::servicesText() const
{
    return pick({"4 audio", "1 data", "2 data", "3 data", "1 audio", "1 audio + 1 data", "1 audio + 2 data",
                 "1 audio + 3 data", "2 audio", "2 audio + 1 data", "2 audio + 2 data", "reserved", "3 audio",
                 "3 audio + 1 data", "reserved", "4 data"}, serviceCode);
}

std::optional<std::pair<double, double>> Fac::nominalChannel() const
{
    if (modeE)
        return occupancy == 0 ? std::optional(std::pair(-50.0, 50.0)) : std::nullopt;
    static const std::pair<double, double> edges[] = {{0, 4.5}, {0, 5}, {-4.5, 4.5}, {-5, 5}, {-4.5, 13.5}, {-5, 15}};
    if (occupancy > 5)
        return std::nullopt;
    return edges[occupancy];
}

Fac decodeFac(const QByteArray &data)
{
    Fac f;
    if (data.size() != 9 && data.size() != 15)
        return f;
    f.crcOk = dcp::crc8(dcp::bytes(data), data.size() - 1) == quint8(data.back());
    BitReader r(data);
    f.enhancement = r.u(1);
    f.identity = int(r.u(2));
    f.modeE = r.u(1);
    f.occupancy = int(r.u(3));
    f.interleaver = int(r.u(1));
    f.mscMode = int(r.u(2));
    f.sdcMode = int(r.u(1));
    f.serviceCode = int(r.u(4));
    f.reconfiguration = int(r.u(3));
    r.skip(2); // toggle flag, rfu
    for (int i = 0; i < (data.size() == 15 ? 2 : 1); ++i) {
        FacService s;
        s.id = r.u(24);
        s.shortId = int(r.u(2));
        s.audioCa = r.u(1);
        s.language = int(r.u(4));
        s.isData = r.u(1);
        s.descriptor = int(r.u(5));
        s.dataCa = r.u(1);
        r.skip(6);
        f.services.push_back(s);
    }
    return f;
}

Multiplex decodeMultiplex(const QByteArray &data, bool hierarchical)
{
    Multiplex m;
    BitReader r(data);
    r.skip(4);
    m.protectionA = int(r.u(2));
    m.protectionB = int(r.u(2));
    while (r.left() >= 24 && m.streams.size() < 4) {
        StreamInfo s;
        if (hierarchical && m.streams.empty()) {
            s.hierarchical = true;
            s.hierarchicalProtection = int(r.u(2));
            r.skip(10);
            s.lengthB = int(r.u(12));
        } else {
            s.lengthA = int(r.u(12));
            s.lengthB = int(r.u(12));
        }
        m.streams.push_back(s);
    }
    return m;
}

QString SdcEntity::key() const
{
    switch (type) {
    case 0: case 8: case 10:
        return QStringLiteral("%1").arg(type, 2);
    case 1: case 5: case 9: case 12:
        return QStringLiteral("%1/%2").arg(type, 2).arg(shortId);
    default: // the list types: every different body is an entry of its own
        return QStringLiteral("%1/").arg(type, 2) + QString::fromLatin1(body.toHex());
    }
}

Sdc decodeSdc(const QByteArray &data, bool hierarchical)
{
    Sdc sdc;
    if (data.size() < 3)
        return sdc;
    const uchar *p = dcp::bytes(data);
    const qsizetype end = data.size() - 2;
    sdc.crcOk = dcp::crc16(p, end) == quint16(p[end] << 8 | p[end + 1]);
    sdc.afsIndex = p[0] & 15;
    if (!sdc.crcOk)
        return sdc;

    static const char *names[] = {"Multiplex description", "Label", "Conditional access", "Alternative frequencies",
                                  "Frequency schedule", "Application information", "Announcements", "Region definition",
                                  "Time and date", "Audio information", "FAC channel parameters", "Other services",
                                  "Language and country", "Detailed region", "Packet stream FEC", "Extension"};
    for (qsizetype pos = 1; pos + 2 <= end;) {
        // 7 bits length, 1 bit version, 4 bits type, 4 bits of body, then `length` bytes
        const int length = p[pos] >> 1;
        const int type = p[pos + 1] >> 4;
        if (length == 0 && type == 0)
            break; // padding
        if (pos + 2 + length > end)
            break;
        SdcEntity e;
        e.type = type;
        e.version = p[pos] & 1;
        e.name = QString::fromLatin1(names[type]);
        e.body = data.mid(pos + 1, 1 + length);
        e.body[0] = char(e.body[0] & 15);
        e.text = describe(e, hierarchical);
        sdc.entities.push_back(e);
        pos += 2 + length;
    }
    return sdc;
}

QString robustnessName(int mode) { return mode >= 0 && mode <= 4 ? QString(QLatin1Char(char('A' + mode))) : QStringLiteral("?"); }
double framePeriod(int mode) { return mode == 4 ? 0.1 : 0.4; }
double guardInterval(int mode)
{
    static const double g[] = {2.66, 5.33, 5.33, 7.33, 250.0};
    return mode >= 0 && mode <= 4 ? g[mode] : 0;
}
int pilotCarrierSpacing(int mode)
{
    static const int s[] = {20, 6, 4, 3, 16};
    return mode >= 0 && mode <= 4 ? s[mode] : 1;
}

} // namespace rsci
