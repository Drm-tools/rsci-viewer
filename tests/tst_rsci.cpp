#include "dcp/Crc.h"
#include "dcp/DcpDecoder.h"
#include "dcp/DcpEncoder.h"
#include "rsci/RsciControl.h"
#include "rsci/RsciDecoder.h"
#include "rsci/TagInfo.h"

#include <QFile>
#include <QtEndian>
#include <QtTest>
#include <cmath>
#include <random>

using dcp::DcpDecoder;

static QList<QByteArray> load(const QString &name)
{
    QFile f(QStringLiteral(TEST_DATA_DIR "/%1.bin").arg(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray all = f.readAll();
    QList<QByteArray> out;
    for (qsizetype p = 0; p + 4 <= all.size();) {
        const auto n = qFromBigEndian<quint32>(all.constData() + p);
        out << all.mid(p + 4, n);
        p += 4 + n;
    }
    return out;
}

static QByteArray tag(const char *name, const QByteArray &hex)
{
    const QByteArray v = QByteArray::fromHex(hex);
    QByteArray n(4, 0);
    qToBigEndian<quint32>(quint32(v.size() * 8), n.data());
    return QByteArray(name) + n + v;
}

static rsci::Frame decode(const QByteArray &payload)
{
    dcp::AfPacket p;
    p.payload = payload;
    return rsci::RsciDecoder().decode(p, 0);
}

static QByteArray afPacket(quint16 seq)
{
    QByteArray p("AF\0\0\0\0\0\0\x90T", 10);
    qToBigEndian(seq, p.data() + 6);
    const quint16 crc = dcp::crc16(dcp::bytes(p), p.size());
    p += char(crc >> 8);
    p += char(crc);
    return p;
}

class TestRsci : public QObject
{
    Q_OBJECT
private slots:
    void crcCatalogueValues()
    {
        const QByteArray check("123456789");
        QCOMPARE(int(dcp::crc16(dcp::bytes(check), 9)), 0xD64E); // CRC-16/GENIBUS
        QCOMPARE(int(dcp::crc8(dcp::bytes(check), 9)), 0x4B);    // CRC-8/SAE-J1850
    }

    void crcErrorIsRejected()
    {
        QByteArray p = load("af_B").value(0);
        QVERIFY(!p.isEmpty());
        p[100] = char(p[100] ^ 1);
        DcpDecoder d;
        QVERIFY(d.feed(p, 0).empty());
        QCOMPARE(d.stats().afErrors, quint64(1));
    }

    void sequenceGaps()
    {
        DcpDecoder d;
        QCOMPARE(d.feed(afPacket(0xFFFE), 0).size(), size_t(1));
        QCOMPARE(d.feed(afPacket(1), 0).at(0).lostBefore, 2); // FFFF and 0000
        QCOMPARE(d.stats().afLost, quint64(2));
        QVERIFY(d.feed(afPacket(1), 0).empty()); // duplicate
        QCOMPARE(d.stats().afLost, quint64(2));
        QVERIFY(d.feed(afPacket(0), 0).empty()); // late
        QCOMPARE(d.stats().afLost, quint64(1));
        QCOMPARE(d.feed(afPacket(30000), 0).size(), size_t(1)); // restarted sender
        QCOMPARE(d.stats().afLost, quint64(1));
    }

    void severalPacketsInOneDatagram()
    {
        DcpDecoder d;
        QCOMPARE(d.feed(afPacket(1) + afPacket(2), 0).size(), size_t(2));
    }

    void fragments()
    {
        const QByteArray af = load("af_B").value(0);
        auto parts = load("pft_B");
        std::shuffle(parts.begin(), parts.end(), std::mt19937(1));
        DcpDecoder d;
        for (int i = 0; i < parts.size() - 1; ++i)
            QVERIFY(d.feed(parts[i], 0).empty());
        const auto out = d.feed(parts.last(), 0);
        QCOMPARE(out.size(), size_t(1));
        QCOMPARE(out[0].payload, af.mid(10, af.size() - 12));
    }

    void fecRepairsEveryLossOfThree()
    {
        const QByteArray af = load("af_B").value(0);
        const auto parts = load("fec_B");
        QVERIFY(parts.size() > 5);
        const int n = int(parts.size());
        for (int a = 0; a < n; ++a)
            for (int b = a + 1; b < n; ++b) {
                const int c = (b + 5) % n; // a sample of the third positions
                DcpDecoder d;
                std::vector<dcp::AfPacket> got;
                for (int i = 0; i < n; ++i)
                    if (i != a && i != b && i != c)
                        for (auto &p : d.feed(parts[i], 0))
                            got.push_back(p);
                QCOMPARE(got.size(), size_t(1));
                QCOMPARE(got[0].payload, af.mid(10, af.size() - 12));
            }
    }

    void tooManyLossesTimeOut()
    {
        const auto parts = load("fec_B");
        DcpDecoder d;
        for (int i = 6; i < parts.size(); ++i)
            QVERIFY(d.feed(parts[i], 0).empty());
        d.feed(afPacket(0), 10000);
        QCOMPARE(d.stats().pftIncomplete, quint64(1));
    }

    void numberFormats()
    {
        const auto f = decode(tag("rmer", "FF80") + tag("rwmf", "1E80") + tag("rdbv", "FE401000") + tag("rdop", "C080")
                              + tag("rdel", "5A0140630280") + tag("rfre", "005D0098") + tag("rwmm", ""));
        QCOMPARE(*f.mer, -0.5);
        QCOMPARE(*f.wmerFac, 30.5);
        QCOMPARE(f.level, (std::vector<double>{-1.75, 16}));
        QCOMPARE(*f.doppler, 192.5); // unsigned
        QCOMPARE(f.delay.size(), size_t(2));
        QCOMPARE(f.delay[1].percent, 99);
        QCOMPARE(f.delay[1].length, 2.5);
        QCOMPARE(*f.frequencyHz, 6095000u);
        QVERIFY(!f.wmerMsc);
        QVERIFY(f.problems.isEmpty());
    }

    void spectrumAxis_data()
    {
        QTest::addColumn<int>("bins");
        QTest::addColumn<double>("first");
        QTest::addColumn<double>("last");
        QTest::newRow("up to 10 kHz") << 85 << -7.875 << 7.875;
        QTest::newRow("18/20 kHz") << 139 << -7.875 << 18.0;
        QTest::newRow("mode E") << 101 << -75.0 << 75.0;
    }
    void spectrumAxis()
    {
        QFETCH(int, bins);
        QFETCH(double, first);
        QFETCH(double, last);
        const auto f = decode(tag("rpsd", QByteArray(bins, '\x15').toHex()));
        QCOMPARE(f.spectrum->firstKhz, first);
        QCOMPARE(f.spectrum->firstKhz + (bins - 1) * f.spectrum->stepKhz, last);
        QCOMPARE(f.spectrum->db[0], -10.5);
    }

    void gpsNorthAndWest()
    {
        // Example of TS 102 349: 002F 04 3F92 is 47 deg 4.24832 min. The minutes add to negative degrees too.
        const auto f = decode(tag("rgps", "0109002F043F92FFFF1E0000006E8007E80C170E0B002A0168FFFF"));
        QVERIFY(f.gps); // longer than needed is accepted
        QVERIFY(std::abs(*f.gps->latitude - (47 + 4.24832 / 60)) < 1e-6);
        QCOMPARE(*f.gps->longitude, -0.5);
        QCOMPARE(*f.gps->altitude, 110.5);
    }

    void interferers()
    {
        QVERIFY(decode(tag("rnip", "03E880F680")).tags[0].summary.contains("1000.5 Hz, ISR -9.5 dB"));
        QVERIFY(decode(tag("rnic", "FC188006001580")).tags[0].summary.contains("-999.5 Hz, INR 6.0 dB, ICR 21.5 dB"));
        QCOMPARE(decode(tag("rnip", "03E8F680")).problems.size(), 1); // ETSI: 40 bits
    }

    void commands_data()
    {
        QTest::addColumn<QByteArray>("tag");
        QTest::addColumn<QByteArray>("value");
        QTest::addColumn<QByteArray>("expected");
        namespace c = rsci::control;
        const auto row = [](const char *name, const c::Command &command, const char *expected) {
            QTest::newRow(name) << command.tag << command.value << QByteArray::fromHex(expected);
        };
        row("on", c::activate(true), "63616374 00000008 31");
        row("6095 kHz", c::frequency(6095000), "63667265 00000020 005D0098");
        row("top frequency", c::frequency(0xFFFFFFFF), "63667265 00000020 FFFFFFFF");
        row("DRM+", c::demodulation("drm+"), "63646D6F 00000020 64726D2B");
        row("10.5 kHz at most", c::bandwidth(10.5, false), "63627773 00000010 0A80");
        row("20 kHz at least", c::bandwidth(20, true), "63627767 00000010 1400");
        row("service 3", c::service(3), "63736572 00000008 03");
        row("IQ start", c::recordIq(true), "63726563 00000020 69715F31");
        row("record D stop", c::recordProfile('D', false), "63726563 00000020 73746430");
        row("no output", c::profile('0'), "6370726F 00000008 30");
    }
    void commands()
    {
        QFETCH(QByteArray, tag);
        QFETCH(QByteArray, value);
        QFETCH(QByteArray, expected);
        QCOMPARE(dcp::tagItem(tag, value), expected);
        DcpDecoder d;
        const auto out = d.feed(rsci::control::packet({tag, value}, 9, 5, 0), 0);
        QCOMPARE(out.size(), size_t(1));
        QCOMPARE(int(out[0].seq), 9);
        QCOMPARE(out[0].payload, QByteArray::fromHex("2A707472 00000040 52534349 0005 0000") + expected);
    }

    void everyTagHasADescription()
    {
        for (const auto &t : decode(load("af_B").value(0).mid(10)).tags)
            QVERIFY2(!rsci::tagDescription(t.name).isEmpty(), t.name.constData());
        QCOMPARE(rsci::tagDescription("rdel"), QString("Delay window"));
        QVERIFY(rsci::tagDescription("????").isEmpty());
    }

    void wholeFrame_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::addColumn<QString>("bandwidth");
        QTest::addColumn<int>("symbols");
        QTest::newRow("B") << "B" << "10 kHz" << 15;
        QTest::newRow("D") << "D" << "10 kHz" << 24;
        QTest::newRow("E") << "E" << "100 kHz" << 40;
    }
    void wholeFrame()
    {
        QFETCH(QString, mode);
        QFETCH(QString, bandwidth);
        QFETCH(int, symbols);
        DcpDecoder d;
        const auto out = d.feed(load("af_" + mode).value(0), 0);
        QCOMPARE(out.size(), size_t(1));
        const auto f = rsci::RsciDecoder().decode(out[0], 0);
        QVERIFY2(f.problems.isEmpty(), qPrintable(f.problems.join("; ")));
        QCOMPARE(f.protocol, QString("RSCI"));
        QCOMPARE(rsci::robustnessName(*f.robustness), mode);
        QVERIFY(f.fac->crcOk);
        QCOMPARE(f.fac->bandwidthText(), bandwidth);
        QCOMPARE(f.fac->services.size(), size_t(mode == "E" ? 2 : 1));
        QCOMPARE(f.fac->services[0].id, 0xE1C221u);
        QCOMPARE(f.fac->services[0].languageName(), QString("English"));
        QVERIFY(f.sdc->crcOk);
        QCOMPARE(f.sdc->entities.size(), size_t(4));
        QCOMPARE(f.sdc->entities[1].text, QString::fromUtf8("Test Rádió"));
        QCOMPARE(f.sdc->entities[2].text, QString("AAC + SBR, parametric stereo, 24 kHz, stream 0"));
        QVERIFY(f.sdc->entities[3].text.endsWith("local time UTC+01:00"));
        QCOMPARE(f.multiplex->streams[0].lengthB, 1155);
        QCOMPARE(f.streamBytes[0], 1155);
        QCOMPARE(int(f.pilots.size()), symbols);
    }

    // One packet per RSCI revision, i.e. for all seven published versions of TS 102 349.
    void revisions_data()
    {
        QTest::addColumn<int>("major");
        QTest::addColumn<int>("minor");
        QTest::addColumn<int>("audioUnits");
        QTest::newRow("3.0") << 3 << 0 << 10;
        QTest::newRow("3.1") << 3 << 1 << 10;
        QTest::newRow("3.2") << 3 << 2 << 10;
        QTest::newRow("4.0") << 4 << 0 << 20;
        QTest::newRow("5.0") << 5 << 0 << 6;
    }
    void revisions()
    {
        QFETCH(int, major);
        QFETCH(int, minor);
        QFETCH(int, audioUnits);
        const QString name = QStringLiteral("rev_%1.%2").arg(major).arg(minor);
        QStringList files{name};
        const bool since32 = major > 3 || minor >= 2;
        if (since32)
            files << name + "_G";
        for (const QString &file : files) {
            DcpDecoder d;
            const auto out = d.feed(load(file).value(0), 0);
            QCOMPARE(out.size(), size_t(1));
            const auto f = rsci::RsciDecoder().decode(out[0], 0);
            QVERIFY2(f.problems.isEmpty(), qPrintable(f.problems.join("; ")));
            QCOMPARE(f.protocol, QString("RSCI")); // 3.0 also sends *ptr of the MDI
            QCOMPARE(f.major, major);
            QCOMPARE(f.minor, minor);
            for (const auto &t : f.tags)
                QVERIFY2(!t.summary.isEmpty() && !t.summary.startsWith("unknown"), qPrintable(t.name + ": " + t.summary));
            QVERIFY(f.fac->crcOk);
            QVERIFY(f.sdc->crcOk);
            QCOMPARE(f.spectrum->db.size(), size_t(85));
            QCOMPARE(f.impulse.has_value(), since32);
            QCOMPARE(f.snr.has_value(), major >= 4);
            if (file.endsWith("_G")) {
                const auto summary = [&f](const char *tag) {
                    for (const auto &t : f.tags)
                        if (t.name == tag)
                            return t.summary;
                    return QString();
                };
                QCOMPARE(summary("xdbv"), QString("over 25 frames, min 30.00, mean 35.50, max 40.00"));
                QCOMPARE(summary("xpsd"), QString("over 25 frames, min (85 bytes), mean (85 bytes), max (85 bytes)"));
                QCOMPARE(summary("rsst"), QString("25 frames, 24 synchronised, 23 FAC OK, 8 SDC OK"));
            } else {
                QCOMPARE(f.audioUnits, audioUnits);
                QVERIFY(std::abs(*f.gps->latitude + 33.25) < 1e-6);
                QVERIFY(std::abs(*f.gps->longitude + 70.75) < 1e-6);
            }
        }
    }

    void negativeGpsByRevision()
    {
        const QByteArray old = tag("*ptr", "5253434900030000");
        const QByteArray gps = tag("rgps", "FFFF" "FFDE2D0000" "FFB90F0000" "FFFFFF" "FFFFFFFFFFFFFF" "FFFFFFFF"); // -34, 45' and -71, 15'
        QCOMPARE(*decode(old + gps).gps->latitude, -34.75);
        QCOMPARE(*decode(tag("*ptr", "5253434900030002") + gps).gps->latitude, -33.25);
        QCOMPARE(*decode(gps).gps->longitude, -70.75); // without *ptr: as in the newest revision
    }

    void statisticsHeaderInBothOrders()
    {
        const QString expected = "over 25 frames, min 30.00, max 40.00";
        QCOMPARE(decode(tag("xmer", "020019" "001E00" "642800")).tags[0].summary, expected);
        QCOMPARE(decode(tag("xmer", "001902" "001E00" "642800")).tags[0].summary, expected);
        QVERIFY(decode(tag("xmer", "030019" "001E00" "642800")).tags[0].summary.startsWith("statistics"));
    }

    void newerRevisionIsReported()
    {
        const auto f = decode(tag("*ptr", "5253434900060000"));
        QCOMPARE(f.problems.size(), 1);
        QVERIFY(f.problems[0].contains("newer"));
    }

    void commandsByRevision()
    {
        namespace c = rsci::control;
        QCOMPARE(c::definedSince(c::frequency(1)), std::pair(3, 0));
        QCOMPARE(c::definedSince(c::demodulation("am__")), std::pair(3, 0));
        QCOMPARE(c::definedSince(c::recordProfile('R', true)), std::pair(3, 1));
        QCOMPARE(c::definedSince(c::demodulation("usb_")), std::pair(3, 2));
        QCOMPARE(c::definedSince(c::profile('G')), std::pair(3, 2));
        QCOMPARE(c::definedSince(c::demodulation("drm+")), std::pair(4, 0));
    }

    // Input comes from the network: whatever arrives must not crash. Run with sanitizers.
    void damagedInput()
    {
        std::mt19937 random(42);
        for (const char *name : {"af_B", "af_E", "fec_D", "pft_E", "rev_3.0", "rev_3.2_G", "rev_4.0"}) {
            const auto packets = load(name);
            DcpDecoder d;
            rsci::RsciDecoder r;
            for (int round = 0; round < 300; ++round)
                for (QByteArray p : packets) {
                    const int changes = int(random() % 4);
                    for (int i = 0; i < changes; ++i)
                        p[qsizetype(random() % size_t(p.size()))] = char(random());
                    if (random() % 10 == 0)
                        p.truncate(qsizetype(random() % size_t(p.size())));
                    for (const auto &packet : d.feed(p, round * 400))
                        r.decode(packet, 0);
                    // Past the CRC as well
                    if (p.size() > 12 && p.startsWith("AF")) {
                        dcp::AfPacket direct;
                        direct.payload = p.mid(10);
                        r.decode(direct, 0);
                    }
                }
        }
        for (int i = 0; i < 20000; ++i) {
            QByteArray noise(qsizetype(random() % 90), 0);
            for (char &c : noise)
                c = char(random());
            rsci::decodeSdc(noise, i & 1);
            rsci::decodeFac(noise);
            // A valid CRC, so that the entities get parsed
            const quint16 crc = dcp::crc16(dcp::bytes(noise), noise.size());
            noise += char(crc >> 8);
            noise += char(crc);
            rsci::decodeSdc(noise, i & 1);
            for (const char *t : {"rpil", "rpir", "rpsd", "rgps", "rafs", "xmer", "xpsd", "ralc", "*ptr", "rdel", "sdci", "time", "fmjd", "rinf"})
                decode(tag(t, noise.toHex()));
        }
    }
};

QTEST_GUILESS_MAIN(TestRsci)
#include "tst_rsci.moc"
