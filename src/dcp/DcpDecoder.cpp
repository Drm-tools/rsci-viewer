#include "DcpDecoder.h"
#include "Crc.h"
#include "ReedSolomon.h"

#include <QtEndian>
#include <algorithm>

namespace dcp {
namespace {
constexpr qsizetype AfOverhead = 12;       // 10 byte header + CRC
constexpr qint64 MaxPacket = 1 << 20;      // input is untrusted: bound the memory use
constexpr int MaxAssemblies = 32;
constexpr qint64 AssemblyTimeoutMs = 3000; // several frames, even at 400 ms each
} // namespace

void DcpDecoder::error(quint64 &counter, const QString &text)
{
    ++counter;
    m_stats.lastError = text;
}

std::vector<AfPacket> DcpDecoder::feed(const QByteArray &datagram, qint64 nowMs)
{
    std::vector<AfPacket> out;
    ++m_stats.datagrams;
    m_stats.bytes += quint64(datagram.size());
    expire(nowMs);

    const uchar *p = bytes(datagram);
    qsizetype left = datagram.size();
    // Normally one packet per datagram, but several are allowed.
    while (left >= 2) {
        qsizetype used = 0;
        if (p[0] == 'A' && p[1] == 'F') {
            used = parseAf(p, left, false, 0, out);
        } else if (p[0] == 'P' && p[1] == 'F') {
            used = parsePft(p, left, nowMs, out);
        } else {
            if (left == datagram.size())
                error(m_stats.notDcp, QStringLiteral("Datagram is neither an AF nor a PFT packet"));
            break;
        }
        if (used <= 0)
            break;
        p += used;
        left -= used;
    }
    return out;
}

qsizetype DcpDecoder::parseAf(const uchar *p, qsizetype size, bool viaPft, int repaired,
                              std::vector<AfPacket> &out)
{
    if (size < AfOverhead || p[0] != 'A' || p[1] != 'F') {
        error(m_stats.afErrors, QStringLiteral("AF packet too short or without sync"));
        return -1;
    }
    const qint64 total = qint64(qFromBigEndian<quint32>(p + 2)) + AfOverhead;
    if (total > size) {
        error(m_stats.afErrors, QStringLiteral("AF length %1 exceeds the %2 bytes received").arg(total).arg(size));
        return -1;
    }
    AfPacket packet;
    packet.seq = qFromBigEndian<quint16>(p + 6);
    packet.hasCrc = p[8] & 0x80;
    packet.major = (p[8] >> 4) & 7;
    packet.minor = p[8] & 15;
    packet.viaPft = viaPft;
    packet.fragmentsRepaired = repaired;
    if (packet.hasCrc && crc16(p, total - 2) != qFromBigEndian<quint16>(p + total - 2)) {
        error(m_stats.afErrors, QStringLiteral("AF CRC error"));
        return total;
    }
    if (p[9] != 'T') {
        error(m_stats.afErrors, QStringLiteral("AF payload type 0x%1 is not TAG").arg(p[9], 2, 16, QLatin1Char('0')));
        return total;
    }
    if (!acceptSequence(packet.seq, packet.lostBefore)) {
        ++m_stats.afLate;
        return total;
    }
    packet.payload = QByteArray(reinterpret_cast<const char *>(p + 10), total - AfOverhead);
    ++m_stats.afPackets;
    out.push_back(std::move(packet));
    return total;
}

bool DcpDecoder::acceptSequence(quint16 seq, int &lostBefore)
{
    const int step = m_haveSeq ? int(qint16(quint16(seq - m_lastSeq))) : 1;
    // A small step back is a duplicate or a late packet; a large one is a restarted sender.
    if (step <= 0 && step > -16) {
        if (step < 0 && m_stats.afLost > 0)
            --m_stats.afLost; // it was counted as lost when it was overtaken
        return false;
    }
    if (step > 1 && step < 1000) {
        lostBefore = step - 1;
        m_stats.afLost += quint64(lostBefore);
    }
    m_haveSeq = true;
    m_lastSeq = seq;
    return true;
}

qsizetype DcpDecoder::parsePft(const uchar *p, qsizetype size, qint64 nowMs, std::vector<AfPacket> &out)
{
    if (size < 14) {
        error(m_stats.pftErrors, QStringLiteral("PFT fragment too short"));
        return -1;
    }
    const quint16 flags = qFromBigEndian<quint16>(p + 10);
    const bool fec = flags & 0x8000;
    const bool addr = flags & 0x4000;
    const int plen = flags & 0x3FFF;
    const int header = 14 + (fec ? 2 : 0) + (addr ? 4 : 0);
    if (size < header || crc16(p, header - 2) != qFromBigEndian<quint16>(p + header - 2)) {
        error(m_stats.pftErrors, QStringLiteral("PFT header CRC error"));
        return -1;
    }
    if (size < header + plen) {
        error(m_stats.pftErrors, QStringLiteral("PFT fragment truncated"));
        return -1;
    }
    const qsizetype total = header + plen;
    const quint16 pseq = qFromBigEndian<quint16>(p + 2);
    const quint32 findex = quint32(p[4]) << 16 | quint32(p[5]) << 8 | p[6];
    const quint32 fcount = quint32(p[7]) << 16 | quint32(p[8]) << 8 | p[9];
    const int rsK = fec ? p[12] : 0;
    const int rsZ = fec ? p[13] : 0;
    if (plen == 0 || findex >= fcount || qint64(fcount) * plen > MaxPacket
        || (fec && (rsK == 0 || rsK > rs::K))) {
        error(m_stats.pftErrors, QStringLiteral("PFT header has invalid values"));
        return total;
    }
    ++m_stats.pftFragments;

    const quint32 address = addr ? qFromBigEndian<quint32>(p + header - 6) : 0;
    const quint64 key = quint64(address) << 16 | pseq;
    auto it = m_assemblies.find(key);
    if (it != m_assemblies.end()
        && (it->fcount != fcount || it->fec != fec || it->rsK != rsK || it->rsZ != rsZ)) {
        // Same Pseq but another packet: the sender restarted.
        if (!it->done)
            ++m_stats.pftIncomplete;
        m_assemblies.erase(it);
        it = m_assemblies.end();
    }
    if (it == m_assemblies.end()) {
        if (m_assemblies.size() >= MaxAssemblies) {
            auto oldest = std::min_element(m_assemblies.begin(), m_assemblies.end(),
                                           [](const Assembly &a, const Assembly &b) { return a.order < b.order; });
            if (!oldest->done)
                error(m_stats.pftIncomplete, QStringLiteral("PFT packet incomplete"));
            m_assemblies.erase(oldest);
        }
        Assembly a;
        a.fcount = fcount;
        a.fec = fec;
        a.rsK = rsK;
        a.rsZ = rsZ;
        a.firstMs = nowMs;
        a.order = ++m_order;
        it = m_assemblies.insert(key, a);
    }
    if (it->done)
        return total;
    it->plen = std::max(it->plen, plen);
    it->fragments.insert(findex, QByteArray(reinterpret_cast<const char *>(p + header), plen));
    tryAssemble(*it, out);
    return total;
}

void DcpDecoder::tryAssemble(Assembly &a, std::vector<AfPacket> &out)
{
    const int f = int(a.fcount);
    const int have = int(a.fragments.size());
    QByteArray packet;

    if (!a.fec) {
        if (have < f)
            return;
        for (int i = 0; i < f; ++i)
            packet += a.fragments.value(quint32(i));
    } else {
        // TS 102 821 clause 7.3/7.4: the RS block is written into an array of
        // s rows by f columns, and fragment n is column n.
        const int s = a.plen;
        const int chunkSize = a.rsK + rs::Parity;
        const int chunks = int(qint64(f) * s / chunkSize);
        const int length = chunks * a.rsK - a.rsZ;
        if (chunks == 0 || length <= 0) {
            a.done = true;
            a.fragments.clear();
            error(m_stats.pftErrors, QStringLiteral("PFT FEC parameters are inconsistent"));
            return;
        }
        if (have < f - chunks * rs::Parity / s)
            return; // cannot be repaired yet
        for (const QByteArray &fragment : std::as_const(a.fragments))
            if (fragment.size() != s)
                return;

        std::vector<QByteArray> columns(static_cast<size_t>(f));
        for (auto it = a.fragments.cbegin(); it != a.fragments.cend(); ++it)
            columns[it.key()] = it.value();

        packet.reserve(chunks * a.rsK);
        for (int c = 0; c < chunks; ++c) {
            // A shortened code: data first, then unsent zeros, then the parity.
            std::array<quint8, rs::N> word{};
            std::vector<int> erased;
            for (int i = 0; i < chunkSize; ++i) {
                const int index = c * chunkSize + i;
                const int position = i < a.rsK ? i : rs::K + i - a.rsK;
                const QByteArray &column = columns[size_t(index % f)];
                if (column.isEmpty())
                    erased.push_back(position);
                else
                    word[size_t(position)] = quint8(column.at(index / f));
            }
            if (!rs::correctErasures(word, erased))
                return; // wait for more fragments
            packet.append(reinterpret_cast<const char *>(word.data()), a.rsK);
        }
        packet.truncate(length);
    }

    a.done = true;
    a.fragments.clear();
    m_stats.fecRepaired += quint64(f - have);
    parseAf(bytes(packet), packet.size(), true, f - have, out);
}

void DcpDecoder::expire(qint64 nowMs)
{
    for (auto it = m_assemblies.begin(); it != m_assemblies.end();) {
        if (nowMs - it->firstMs > AssemblyTimeoutMs) {
            if (!it->done)
                error(m_stats.pftIncomplete, QStringLiteral("PFT packet incomplete"));
            it = m_assemblies.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace dcp
