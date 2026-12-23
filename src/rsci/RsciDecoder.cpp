#include "RsciDecoder.h"
#include "BitReader.h"
#include "dcp/Crc.h"

#include <QByteArrayList>
#include <QStringList>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>

namespace rsci {
namespace {

constexpr int NewestMajor = 5; // V4.1.1 to V4.2.1 of TS 102 349

QString num(double v, int digits = 1) { return QString::number(v, 'f', digits); }
QString ascii(const QByteArray &a)
{
    QString s;
    for (char c : a)
        s += (c >= 32 && c < 127) ? QLatin1Char(c) : QLatin1Char('.');
    return s;
}
QString hex(const QByteArray &a, int max = 24)
{
    return QString::fromLatin1(a.left(max).toHex(' ').toUpper()) + (a.size() > max ? QStringLiteral(" …") : QString());
}

QDateTime utcDateTime(const QDate &d, const QTime &t) { return QDateTime(d, t, Qt::UTC); }

// `signedMagnitude`: up to RSCI 3.1 the minutes were subtracted from negative degrees.
std::optional<Gps> decodeGps(const QByteArray &v, bool signedMagnitude)
{
    if (v.size() < 26)
        return std::nullopt;
    BitReader r(v);
    Gps g;
    g.source = int(r.u(8));
    const int satellites = int(r.u(8));
    if (satellites != 0xFF)
        g.satellites = satellites;
    const auto angle = [&r, signedMagnitude]() -> std::optional<double> {
        const int degrees = r.s16();
        const quint32 minutes = r.u(8);
        const quint32 fraction = r.u(16);
        if (minutes == 0xFF)
            return std::nullopt;
        const double part = (minutes + fraction / 65536.0) / 60.0;
        return signedMagnitude && degrees < 0 ? degrees - part : degrees + part;
    };
    g.latitude = angle();
    g.longitude = angle();
    const quint32 altitude = r.u(24);
    if (altitude != 0xFFFFFF)
        g.altitude = qint16(altitude >> 8) + (altitude & 0xFF) / 256.0;
    const int h = int(r.u(8)), m = int(r.u(8)), s = int(r.u(8));
    const int year = int(r.u(16)), month = int(r.u(8)), day = int(r.u(8));
    if (QTime::isValid(h, m, s) && QDate::isValid(year, month, day))
        g.time = utcDateTime(QDate(year, month, day), QTime(h, m, s));
    const quint32 speed = r.u(16);
    if (speed != 0xFFFF)
        g.speed = speed / 10.0;
    const quint32 heading = r.u(16);
    if (heading != 0xFFFF)
        g.heading = int(heading);
    return g;
}

QString gpsText(const Gps &g)
{
    QStringList s;
    s << (g.source == 1 ? QStringLiteral("GPS") : g.source == 2 ? QStringLiteral("DGPS") : g.source == 3 ? QStringLiteral("manual")
          : g.source == 0 ? QStringLiteral("invalid") : QStringLiteral("source n/a"));
    if (g.latitude && g.longitude)
        s << QStringLiteral("%1°, %2°").arg(num(*g.latitude, 5), num(*g.longitude, 5));
    if (g.altitude)
        s << num(*g.altitude, 0) + QStringLiteral(" m");
    if (g.satellites)
        s << QStringLiteral("%1 satellites").arg(*g.satellites);
    if (g.speed)
        s << num(*g.speed) + QStringLiteral(" m/s");
    if (g.heading)
        s << QStringLiteral("heading %1°").arg(*g.heading);
    if (g.time.isValid())
        s << g.time.toString(Qt::ISODate);
    return s.join(QStringLiteral(", "));
}

std::vector<PilotSymbol> decodePilots(const QByteArray &v)
{
    std::vector<PilotSymbol> out;
    BitReader r(v);
    const int symbols = int(r.u(8));
    r.skip(24); // symbol repetition, rfu
    for (int i = 0; i < symbols && r.left() >= 32; ++i) {
        PilotSymbol p;
        const int count = int(r.u(8));
        p.offset = int(r.u(8));
        const double scale = std::ldexp(1.0, std::clamp(r.s16(), -200, 200)) / 32768.0;
        for (int k = 0; k < count && r.left() >= 32; ++k) {
            const double re = r.s16() * scale;
            const double im = r.s16() * scale;
            p.cells.emplace_back(re, im);
        }
        out.push_back(std::move(p));
    }
    return out;
}

// The x??? tags: number of statistics N (8), NFRAMES (16), then N times { statistic (8), value }.
// The figures of the standard put N first, but the text describes NFRAMES first, so that
// order is accepted too if only it makes sense.
QString statisticsText(const Tag &t)
{
    const bool twoBytes = QByteArrayList{"xdbv", "xwmf", "xwmm", "xmer", "xdop"}.contains(t.name);
    for (const bool countFirst : {true, false}) {
        BitReader r(t.value, t.bits);
        const quint32 first = r.u(countFirst ? 8 : 16);
        const quint32 second = r.u(countFirst ? 16 : 8);
        const quint32 count = countFirst ? first : second;
        const quint32 frames = countFirst ? second : first;
        if (t.bits <= 24 || count == 0 || (t.bits - 24) % count != 0)
            continue;
        const int bits = int((t.bits - 24) / count) - 8;
        if (bits <= 0 || bits % 8 != 0 || (twoBytes && bits != 16))
            continue;
        QStringList s{QStringLiteral("over %1 frames").arg(frames)};
        bool plausible = true;
        for (quint32 i = 0; i < count; ++i) {
            const int which = int(r.u(8));
            plausible = plausible && which <= 102;
            const QString name = which == 0 ? QStringLiteral("min") : which == 100 ? QStringLiteral("max")
                : which == 101 ? QStringLiteral("mean") : which == 102 ? QStringLiteral("std. dev.")
                : QStringLiteral("%1 %").arg(which);
            if (bits == 16) {
                s << QStringLiteral("%1 %2").arg(name, num(r.fixedS(), 2));
            } else {
                r.skip(bits);
                s << QStringLiteral("%1 (%2 bytes)").arg(name).arg(bits / 8);
            }
        }
        if (plausible)
            return s.join(QStringLiteral(", "));
    }
    return QStringLiteral("statistics, ") + hex(t.value);
}

std::vector<Tag> splitTags(const QByteArray &payload, QStringList &problems)
{
    std::vector<Tag> tags;
    qsizetype pos = 0;
    while (payload.size() - pos >= 8) { // up to 7 trailing bytes are padding
        Tag t;
        t.name = payload.mid(pos, 4);
        t.bits = qFromBigEndian<quint32>(dcp::bytes(payload) + pos + 4);
        const qint64 size = (qint64(t.bits) + 7) / 8;
        if (size > payload.size() - pos - 8) {
            problems << QStringLiteral("Tag \"%1\" claims %2 bytes but only %3 are left")
                            .arg(ascii(t.name)).arg(size).arg(payload.size() - pos - 8);
            break;
        }
        t.value = payload.mid(pos + 8, size);
        pos += 8 + size;
        tags.push_back(std::move(t));
    }
    return tags;
}

} // namespace

double Frame::maxLevel() const
{
    return level.empty() ? std::numeric_limits<double>::quiet_NaN() : *std::max_element(level.begin(), level.end());
}

Frame RsciDecoder::decode(const dcp::AfPacket &packet, qint64 nowMs)
{
    Frame f;
    f.receivedMs = nowMs;
    f.afSeq = packet.seq;
    f.lostBefore = packet.lostBefore;
    f.tags = splitTags(packet.payload, f.problems);

    // The tags changed over time, so the revision has to be known first. V1.1.1 also
    // sends *ptr of the MDI ("DMDI") in profiles A and D; RSCI is the one that counts.
    for (const Tag &t : f.tags) {
        if (t.name == "*ptr" && t.bits >= 64 && (f.protocol.isEmpty() || t.value.startsWith("RSCI"))) {
            f.protocol = ascii(t.value.left(4));
            f.major = qFromBigEndian<quint16>(dcp::bytes(t.value) + 4);
            f.minor = qFromBigEndian<quint16>(dcp::bytes(t.value) + 6);
        }
    }
    const bool rsci = f.protocol == QLatin1String("RSCI");
    const std::pair<int, int> revision = rsci ? std::pair(f.major, f.minor) : std::pair(NewestMajor, 0);
    if (f.major > NewestMajor && rsci)
        f.problems << QStringLiteral("RSCI revision %1.%2 is newer than this program knows; values may be wrong").arg(f.major).arg(f.minor);

    // These change how other tags are read, and the order of tags is not fixed.
    for (const Tag &t : f.tags) {
        if (t.name == "robm" && t.bits == 8 && uchar(t.value[0]) <= 4)
            f.robustness = uchar(t.value[0]);
        if (t.name == "fac_" && !t.value.isEmpty()) {
            f.fac = decodeFac(t.value);
            if (f.fac->crcOk)
                m_hierarchical = f.fac->hierarchical();
        }
    }

    for (Tag &t : f.tags) {
        const QByteArray &n = t.name;
        const QByteArray &v = t.value;
        QString &out = t.summary;
        if (t.bits == 0) {
            out = QStringLiteral("not available");
            continue;
        }
        BitReader r(v, t.bits);
        bool good = true;
        const auto need = [&](quint32 bits) { return good = t.bits >= bits; };
        const auto value = [&](std::optional<double> &target, const char *unit, bool isUnsigned = false) {
            if ((good = t.bits == 16)) {
                target = isUnsigned ? r.fixedU() : r.fixedS();
                out = num(*target, 2) + QLatin1Char(' ') + QLatin1String(unit);
            }
        };

        if (n == "*ptr") {
            if (need(64)) {
                r.skip(32);
                const int major = int(r.u(16));
                out = QStringLiteral("%1 %2.%3").arg(ascii(v.left(4))).arg(major).arg(r.u(16));
            }
        } else if (n == "dlfc") {
            if (need(32)) {
                f.frameCount = r.u(32);
                out = QString::number(*f.frameCount);
            }
        } else if (n == "rpro") {
            if (need(8)) {
                f.profile = QLatin1Char(v[0]);
                out = ascii(v);
            }
        } else if (n == "fmjd") {
            if (need(64)) {
                const quint32 mjd = r.u(32);
                const quint32 tenths = r.u(32); // units of 0.1 ms
                f.utc = utcDateTime(QDate(1858, 11, 17).addDays(mjd), QTime(0, 0)).addMSecs(tenths / 10);
                out = f.utc.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz 'UTC'"));
            }
        } else if (n == "time") {
            out = ascii(v);
            if (!f.utc.isValid()) {
                f.utc = QDateTime::fromString(QString::fromLatin1(v.left(23)), QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz"));
                f.utc.setTimeSpec(Qt::UTC);
            }
        } else if (n == "rgps") {
            if ((good = bool(f.gps = decodeGps(v, revision < std::pair(3, 2)))))
                out = gpsText(*f.gps);
        } else if (n == "ralc") {
            static const char *commands[] = {"cact", "cfre", "cdmo", "cbws", "cbwg", "cser", "crec", "cpro"};
            QStringList l;
            for (const char *command : commands)
                if (r.u(1))
                    l << QLatin1String(command);
            out = l.isEmpty() ? QStringLiteral("none") : l.join(QStringLiteral(", "));
            if (v.size() > 1)
                out += QStringLiteral(", further flags ") + hex(v.mid(1));
        } else if (n == "rdmo") {
            f.demodulation = out = ascii(v);
        } else if (n == "rfre") {
            if (need(32)) {
                f.frequencyHz = r.u(32);
                out = QStringLiteral("%1 kHz").arg(num(*f.frequencyHz / 1000.0, 3));
            }
        } else if (n == "rdbv") {
            QStringList s;
            while (r.left() >= 16) {
                f.level.push_back(r.fixedS());
                s << num(f.level.back());
            }
            out = s.join(QStringLiteral(", ")) + QStringLiteral(" dBµV");
        } else if (n == "rsnr") {
            value(f.snr, "dB");
        } else if (n == "rinf") {
            f.info = out = ascii(v);
        } else if (n == "ract") {
            f.activated = QLatin1Char(v[0]);
            out = v[0] == '1' ? QStringLiteral("activated") : v[0] == '0' ? QStringLiteral("deactivated") : ascii(v);
        } else if (n == "rsta") {
            if (need(32)) {
                std::array<int, 4> s{};
                for (int &x : s)
                    x = int(r.u(8));
                f.status = s;
                static const char *names[] = {"sync", "FAC", "SDC", "audio"};
                QStringList l;
                for (size_t i = 0; i < 4; ++i)
                    l << QStringLiteral("%1 %2").arg(QLatin1String(names[i]), s[i] == 0 ? QStringLiteral("OK") : QStringLiteral("error (%1)").arg(s[i]));
                out = l.join(QStringLiteral(", "));
            }
        } else if (n == "rbw_") {
            value(f.bandwidthKhz, "kHz", true);
        } else if (n == "rser") {
            f.selectedService = r.s8();
            out = *f.selectedService < 0 ? QStringLiteral("none") : QStringLiteral("short Id %1").arg(*f.selectedService);
        } else if (n == "rtty") {
            if (need(32)) {
                QStringList l;
                for (int i = 0; i < 4; ++i) {
                    static const char *names[] = {"n/a", "no test content", "synchronous PRBS", "asynchronous PRBS"};
                    const quint32 x = r.u(8);
                    l << QStringLiteral("stream %1: %2").arg(i).arg(x < 4 ? QLatin1String(names[x]) : QLatin1String("reserved"));
                }
                out = l.join(QStringLiteral(", "));
            }
        } else if (n == "rafs") {
            if (need(48)) {
                int units = int(r.u(8));
                // Since 5.0, 17 is added if some xHE-AAC units are unknown. Before, CELP
                // and HVXC had up to 40 units, and all numbers are meant literally.
                const bool partial = revision.first >= 5 && units >= 17 && units <= 33;
                if (partial)
                    units -= 17;
                units = std::min(units, 40);
                f.haveAudio = units > 0;
                f.audioUnits = units;
                for (int i = 0; i < units; ++i)
                    f.audioUnitErrors += int(r.u(1));
                out = QStringLiteral("%1 of %2 audio units corrupted").arg(f.audioUnitErrors).arg(units);
                if (partial)
                    out += QStringLiteral(" (some unknown)");
            }
        } else if (n == "reas") {
            int bad = 0, partly = 0;
            for (char c : v) {
                bad += uchar(c) >= 0x10;
                partly += c != 0 && uchar(c) < 0x10;
            }
            out = QStringLiteral("%1 units: %2 corrupted, %3 only in the less sensitive part").arg(v.size()).arg(bad).arg(partly);
        } else if (n == "robm") {
            if ((good = f.robustness.has_value()))
                out = QStringLiteral("mode ") + robustnessName(*f.robustness);
        } else if (n == "fac_") {
            const Fac &c = *f.fac;
            if (v.size() != 9 && v.size() != 15)
                good = false;
            else if (!c.crcOk)
                out = QStringLiteral("CRC error, ") + hex(v);
            else
                out = QStringLiteral("%1, %2, MSC %3, %4").arg(c.identityText(), c.bandwidthText(), c.mscText(), c.servicesText());
        } else if (n == "sdc_") {
            f.sdc = decodeSdc(v, m_hierarchical);
            out = f.sdc->crcOk ? QStringLiteral("AFS index %1, %2 data entities").arg(f.sdc->afsIndex).arg(f.sdc->entities.size())
                               : QStringLiteral("CRC error, ") + hex(v);
        } else if (n == "sdci") {
            f.multiplex = decodeMultiplex(v, m_hierarchical);
            QStringList l{QStringLiteral("protection A=%1 B=%2").arg(f.multiplex->protectionA).arg(f.multiplex->protectionB)};
            for (size_t i = 0; i < f.multiplex->streams.size(); ++i)
                l << QStringLiteral("stream %1: %2+%3 bytes").arg(i).arg(f.multiplex->streams[i].lengthA).arg(f.multiplex->streams[i].lengthB);
            out = l.join(QStringLiteral(", "));
        } else if (n.startsWith("str") && n[3] >= '0' && n[3] <= '3') {
            f.streamBytes[size_t(n[3] - '0')] = int(v.size());
            out = QStringLiteral("MSC stream %1, %2 bytes (not decoded)").arg(QLatin1Char(n[3])).arg(v.size());
        } else if (n == "rpil") {
            f.pilots = decodePilots(v);
            size_t cells = 0;
            for (const PilotSymbol &p : f.pilots)
                cells += p.cells.size();
            out = QStringLiteral("%1 symbols, %2 pilots").arg(f.pilots.size()).arg(cells);
        } else if (n == "rwmf") {
            value(f.wmerFac, "dB");
        } else if (n == "rwmm") {
            value(f.wmerMsc, "dB");
        } else if (n == "rmer") {
            value(f.mer, "dB");
        } else if (n == "rdop") {
            value(f.doppler, "Hz", true);
        } else if (n.startsWith("rbp") && n[3] >= '0' && n[3] <= '3') {
            if (need(32)) {
                Ber b;
                b.errors = int(r.u(16));
                b.bits = int(r.u(16));
                f.ber[size_t(n[3] - '0')] = b;
                out = QStringLiteral("%1 errors in %2 bits").arg(b.errors).arg(b.bits);
            }
        } else if (n == "rdel") {
            QStringList l;
            while (r.left() >= 24) {
                DelayWindow w;
                w.percent = int(r.u(8));
                w.length = r.fixedU();
                f.delay.push_back(w);
                l << QStringLiteral("%1 %: %2").arg(w.percent).arg(num(w.length, 2));
            }
            out = l.join(QStringLiteral(", ")) + (f.modeE() ? QStringLiteral(" µs") : QStringLiteral(" ms"));
        } else if (n == "rpsd") {
            Spectrum s;
            // 85 bins: -42..42, 139 bins: -42..96 at 187.5 Hz; 101 bins: -50..50 at 1.5 kHz.
            const bool wide = v.size() == 101;
            s.stepKhz = wide ? 1.5 : 0.1875;
            s.firstKhz = (wide ? -50 : -42) * s.stepKhz;
            double peak = -200;
            for (char c : v) {
                const bool valid = uchar(c) != 0xFF;
                s.db.push_back(valid ? -uchar(c) / 2.0 : std::numeric_limits<double>::quiet_NaN());
                if (valid)
                    peak = std::max(peak, s.db.back());
            }
            out = QStringLiteral("%1 bins, peak %2 dB").arg(v.size()).arg(num(peak));
            f.spectrum = std::move(s);
        } else if (n == "rpir") {
            if (need(48)) {
                ImpulseResponse p;
                p.start = r.fixedS();
                p.end = r.fixedS();
                while (r.left() >= 8)
                    p.db.push_back(-double(r.u(8)) / 2.0);
                out = QStringLiteral("%1 values from %2 to %3 %4").arg(p.db.size()).arg(num(p.start, 2), num(p.end, 2),
                                     f.modeE() ? QStringLiteral("µs") : QStringLiteral("ms"));
                f.impulse = std::move(p);
            }
        } else if (n == "rnip" || n == "rnic") {
            if ((good = t.bits == (n == "rnip" ? 40u : 56u))) {
                const int hertz = r.s16();
                out = QStringLiteral("interferer at %1 Hz").arg(num(hertz + r.u(8) / 256.0));
                if (n == "rnip") {
                    out += QStringLiteral(", ISR %1 dB").arg(num(r.fixedS()));
                } else {
                    const double inr = r.fixedU();
                    out += QStringLiteral(", INR %1 dB, ICR %2 dB").arg(num(inr), num(r.fixedS()));
                }
            }
        } else if (n == "rsst") {
            if (need(64)) {
                const quint32 total = r.u(16), sync = r.u(16), fac = r.u(16), sdc = r.u(16);
                out = QStringLiteral("%1 frames, %2 synchronised, %3 FAC OK, %4 SDC OK").arg(total).arg(sync).arg(fac).arg(sdc);
            }
        } else if (n == "rast") {
            if (need(32)) {
                const quint32 total = r.u(16), correct = r.u(16);
                out = QStringLiteral("%1 of %2 audio frames correct").arg(correct).arg(total);
            }
        } else if (n == "rama") {
            out = QStringLiteral("analogue mode audio, %1 bytes (not decoded)").arg(v.size());
        } else if (n == "info") {
            out = QString::fromUtf8(v);
        } else if (n == "*dmy") {
            out = QStringLiteral("padding");
        } else if (n.startsWith('x')) {
            out = statisticsText(t);
        } else {
            out = QStringLiteral("unknown tag, ") + hex(v);
        }

        if (!good) {
            out = QStringLiteral("unexpected length, ") + hex(v);
            f.problems << QStringLiteral("Tag \"%1\" has an unexpected length of %2 bits").arg(ascii(n)).arg(t.bits);
        }
    }
    if (f.fac && !f.fac->crcOk)
        f.problems << QStringLiteral("FAC CRC error");
    if (f.sdc && !f.sdc->crcOk)
        f.problems << QStringLiteral("SDC CRC error");
    if (f.tags.empty())
        f.problems << QStringLiteral("Packet has no tags");
    return f;
}

} // namespace rsci
