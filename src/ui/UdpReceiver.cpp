#include "UdpReceiver.h"

#include <QDateTime>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <algorithm>

namespace {
constexpr size_t MaxSources = 32;
constexpr qint64 SourceSilentMs = 3000;

// IPv4 senders arrive as ::ffff:a.b.c.d on a socket that is open for both protocols.
QHostAddress senderAddress(const QNetworkDatagram &d)
{
    bool mapped = false;
    const quint32 v4 = d.senderAddress().toIPv4Address(&mapped);
    return mapped ? QHostAddress(v4) : d.senderAddress();
}

QString sourceName(const QNetworkDatagram &d)
{
    const QHostAddress a = senderAddress(d);
    return a.protocol() == QAbstractSocket::IPv6Protocol
        ? QStringLiteral("[%1]:%2").arg(a.toString()).arg(d.senderPort())
        : QStringLiteral("%1:%2").arg(a.toString()).arg(d.senderPort());
}

QNetworkInterface interfaceFor(const QHostAddress &address)
{
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().isEqual(address))
                return i;
    return {};
}
} // namespace

UdpReceiver::UdpReceiver(QObject *parent) : QObject(parent)
{
    connect(&m_socket, &QUdpSocket::readyRead, this, &UdpReceiver::readDatagrams);
}

bool UdpReceiver::start(const ListenConfig &config, QString *error)
{
    stop();
    m_sources.clear();
    setCurrent({});
    emit sourcesChanged();

    bool ok = false;
    if (config.group.isNull()) {
        const QHostAddress address = config.interfaceAddress.isNull() ? QHostAddress(QHostAddress::Any) : config.interfaceAddress;
        // Not shared: with a shared port the system would hand the packets to only one program.
        ok = m_socket.bind(address, config.port, QUdpSocket::DontShareAddress);
        if (!ok && config.interfaceAddress.isNull()) // no IPv6 on this machine
            ok = m_socket.bind(QHostAddress::AnyIPv4, config.port, QUdpSocket::DontShareAddress);
    } else {
        const bool v6 = config.group.protocol() == QAbstractSocket::IPv6Protocol;
        ok = m_socket.bind(v6 ? QHostAddress(QHostAddress::AnyIPv6) : QHostAddress(QHostAddress::AnyIPv4), config.port,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
        if (ok) {
            ok = config.interfaceAddress.isNull()
                ? m_socket.joinMulticastGroup(config.group)
                : m_socket.joinMulticastGroup(config.group, interfaceFor(config.interfaceAddress));
        }
    }
    if (!ok) {
        if (error)
            *error = m_socket.errorString();
        m_socket.close();
        return false;
    }
    // A profile D frame can arrive as a burst of many fragments.
    m_socket.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1 << 20);
    return true;
}

void UdpReceiver::stop() { m_socket.close(); }

QStringList UdpReceiver::sources() const
{
    QStringList l;
    for (const auto &[name, source] : m_sources)
        if (source.valid)
            l << name;
    return l;
}

void UdpReceiver::selectSource(const QString &name)
{
    m_fixed = name;
    if (!name.isEmpty())
        setCurrent(name);
}

void UdpReceiver::setCurrent(const QString &name)
{
    if (name == m_current)
        return;
    m_current = name;
    emit currentSourceChanged(name);
}

dcp::DcpStats UdpReceiver::currentStats() const
{
    const auto it = m_sources.find(m_current);
    if (it != m_sources.end())
        return it->second.dcp.stats();
    // Nothing decoded yet: show what the most recent sender's packets look like.
    const auto last = std::max_element(m_sources.begin(), m_sources.end(),
                                       [](const auto &a, const auto &b) { return a.second.lastMs < b.second.lastMs; });
    return last == m_sources.end() ? dcp::DcpStats() : last->second.dcp.stats();
}

QHostAddress UdpReceiver::currentAddress() const
{
    const auto it = m_sources.find(m_current);
    return isListening() && it != m_sources.end() ? it->second.address : QHostAddress();
}

bool UdpReceiver::sendToCurrent(quint16 port, const QByteArray &datagram, QString *error)
{
    const QHostAddress address = currentAddress();
    if (address.isNull()) {
        *error = tr("no receiver");
        return false;
    }
    if (m_socket.writeDatagram(datagram, address, port) != datagram.size()) {
        *error = m_socket.errorString();
        return false;
    }
    return true;
}

void UdpReceiver::readDatagrams()
{
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_socket.receiveDatagram();
        if (!datagram.isValid())
            continue;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QString name = sourceName(datagram);
        if (!m_sources.count(name) && m_sources.size() >= MaxSources) {
            auto oldest = m_sources.end();
            for (auto it = m_sources.begin(); it != m_sources.end(); ++it)
                if (it->first != m_current && (oldest == m_sources.end() || it->second.lastMs < oldest->second.lastMs))
                    oldest = it;
            m_sources.erase(oldest);
            emit sourcesChanged();
        }
        Source &source = m_sources[name];
        source.address = senderAddress(datagram);
        const auto packets = source.dcp.feed(datagram.data(), now);
        if (!packets.empty() && !source.valid) {
            source.valid = true;
            emit sourcesChanged();
        }
        if (!packets.empty() && m_fixed.isEmpty() && name != m_current) {
            const auto current = m_sources.find(m_current);
            if (current == m_sources.end() || now - current->second.lastMs > SourceSilentMs)
                setCurrent(name);
        }
        source.lastMs = now;
        for (const dcp::AfPacket &packet : packets) {
            const rsci::Frame frame = source.rsci.decode(packet, now);
            if (name == m_current)
                emit frameReceived(frame);
        }
    }
}
