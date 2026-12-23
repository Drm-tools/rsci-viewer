#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <vector>

namespace dcp {

struct AfPacket {
    quint16 seq = 0;
    int major = 0;
    int minor = 0;
    bool hasCrc = false;
    bool viaPft = false;
    int fragmentsRepaired = 0; // fragments rebuilt by FEC
    int lostBefore = 0;        // AF packets missing before this one
    QByteArray payload;        // TAG packet
};

struct DcpStats {
    quint64 datagrams = 0;
    quint64 bytes = 0;
    quint64 afPackets = 0;
    quint64 afLost = 0;        // from gaps in the AF sequence number
    quint64 afErrors = 0;      // bad CRC or length
    quint64 afLate = 0;        // duplicate or out of order, dropped
    quint64 pftFragments = 0;
    quint64 pftErrors = 0;     // bad header
    quint64 pftIncomplete = 0; // given up on
    quint64 fecRepaired = 0;   // fragments rebuilt
    quint64 notDcp = 0;
    QString lastError;
};

// Decodes the AF and PFT layers of ETSI TS 102 821 for one sender.
class DcpDecoder
{
public:
    std::vector<AfPacket> feed(const QByteArray &datagram, qint64 nowMs);
    const DcpStats &stats() const { return m_stats; }

private:
    struct Assembly {
        quint32 fcount = 0;
        int plen = 0; // size of every fragment but, without FEC, the last
        bool fec = false;
        int rsK = 0;
        int rsZ = 0;
        qint64 firstMs = 0;
        quint64 order = 0;
        bool done = false;
        QHash<quint32, QByteArray> fragments;
    };

    qsizetype parseAf(const uchar *p, qsizetype size, bool viaPft, int repaired,
                      std::vector<AfPacket> &out);
    qsizetype parsePft(const uchar *p, qsizetype size, qint64 nowMs, std::vector<AfPacket> &out);
    void tryAssemble(Assembly &a, std::vector<AfPacket> &out);
    void expire(qint64 nowMs);
    bool acceptSequence(quint16 seq, int &lostBefore);
    void error(quint64 &counter, const QString &text);

    DcpStats m_stats;
    QHash<quint64, Assembly> m_assemblies;
    quint64 m_order = 0;
    bool m_haveSeq = false;
    quint16 m_lastSeq = 0;
};

} // namespace dcp
