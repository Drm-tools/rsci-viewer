#pragma once
#include "dcp/DcpDecoder.h"
#include "rsci/RsciDecoder.h"

#include <QHostAddress>
#include <QObject>
#include <QStringList>
#include <QUdpSocket>
#include <map>

struct ListenConfig {
    quint16 port = 50000;
    QHostAddress interfaceAddress; // null: all interfaces
    QHostAddress group;            // null: unicast/broadcast
};

// Receives datagrams and keeps one decoder per sender, so that two receivers
// that send to the same port do not get mixed up.
class UdpReceiver : public QObject
{
    Q_OBJECT
public:
    explicit UdpReceiver(QObject *parent = nullptr);

    bool start(const ListenConfig &config, QString *error);
    void stop();
    bool isListening() const { return m_socket.state() == QAbstractSocket::BoundState; }

    QStringList sources() const;
    QString currentSource() const { return m_current; }
    // An empty name selects automatically: the current sender for as long as it is active.
    void selectSource(const QString &name);
    dcp::DcpStats currentStats() const;
    QHostAddress currentAddress() const; // null if there is no sender or no open socket
    // Sends from the listening port, so that a receiver can tell who is asking.
    bool sendToCurrent(quint16 port, const QByteArray &datagram, QString *error);

signals:
    void frameReceived(const rsci::Frame &frame);
    void sourcesChanged();
    void currentSourceChanged(const QString &name);

private:
    struct Source {
        dcp::DcpDecoder dcp;
        rsci::RsciDecoder rsci;
        QHostAddress address;
        qint64 lastMs = 0;
        bool valid = false; // has sent at least one good packet
    };
    void readDatagrams();
    void setCurrent(const QString &name);

    QUdpSocket m_socket;
    std::map<QString, Source> m_sources;
    QString m_fixed;
    QString m_current;
};
