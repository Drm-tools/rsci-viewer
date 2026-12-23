#pragma once
#include "DrmChannels.h"
#include "dcp/DcpDecoder.h"

#include <QByteArray>
#include <QDateTime>
#include <QPointF>
#include <QString>
#include <array>
#include <optional>
#include <vector>

namespace rsci {

struct Tag {
    QByteArray name;
    quint32 bits = 0;
    QByteArray value;
    QString summary;
};

struct Gps {
    int source = 0xFF;
    std::optional<int> satellites;
    std::optional<double> latitude, longitude, altitude, speed;
    std::optional<int> heading;
    QDateTime time;
};

struct DelayWindow { int percent = 0; double length = 0; };

struct Spectrum {
    std::vector<double> db; // NaN where the receiver marked the bin invalid
    double firstKhz = 0;
    double stepKhz = 0;
};

struct ImpulseResponse {
    std::vector<double> db;
    double start = 0; // ms, or us in mode E
    double end = 0;
};

struct PilotSymbol {
    int offset = 0;
    std::vector<QPointF> cells;
};

struct Ber { int errors = 0; int bits = 0; };

// One RSCI packet, i.e. one DRM multiplex frame. An empty optional means that
// the tag was missing, or was sent empty because the value is not available.
struct Frame {
    qint64 receivedMs = 0;
    quint16 afSeq = 0;
    int lostBefore = 0;

    QString protocol; // "RSCI", or "DMDI" for a plain MDI stream
    int major = 0;
    int minor = 0;
    std::optional<quint32> frameCount;
    std::optional<QChar> profile;
    QDateTime utc;
    std::optional<Gps> gps;

    QString demodulation;
    std::optional<quint32> frequencyHz;
    std::vector<double> level; // dBuV
    std::optional<double> snr;

    QString info; // rinf
    std::optional<QChar> activated;
    std::optional<std::array<int, 4>> status; // sync, FAC, SDC, audio; 0 = OK
    std::optional<double> bandwidthKhz;
    std::optional<int> selectedService;
    int audioUnits = 0;     // units in this audio super frame
    int audioUnitErrors = 0;
    bool haveAudio = false;

    std::optional<int> robustness;
    std::optional<Fac> fac;
    std::optional<Sdc> sdc;
    std::optional<Multiplex> multiplex;
    std::array<int, 4> streamBytes{}; // size only: the MSC is not decoded

    std::optional<double> wmerFac, wmerMsc, mer, doppler;
    std::array<std::optional<Ber>, 4> ber;
    std::vector<DelayWindow> delay;
    std::optional<Spectrum> spectrum;
    std::optional<ImpulseResponse> impulse;
    std::vector<PilotSymbol> pilots;

    std::vector<Tag> tags;
    QStringList problems;

    bool modeE() const { return robustness == 4; }
    double maxLevel() const;
};

// Turns TAG packets into frames. The str0-str3 tags (MSC data) are only
// measured, never demultiplexed or decoded.
class RsciDecoder
{
public:
    Frame decode(const dcp::AfPacket &packet, qint64 nowMs);

private:
    bool m_hierarchical = false; // from the last good FAC; needed to read sdci and SDC
};

} // namespace rsci
