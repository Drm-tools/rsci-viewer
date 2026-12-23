#pragma once
#include <QByteArray>
#include <QString>
#include <optional>
#include <vector>

// The two DRM signalling channels, FAC and SDC (ETSI ES 201 980 clauses 6.3 and 6.4).
namespace rsci {

struct FacService {
    quint32 id = 0;
    int shortId = 0;
    bool audioCa = false;
    int language = 0;
    bool isData = false;
    int descriptor = 0;
    bool dataCa = false;

    QString languageName() const;
    QString typeName() const; // programme type or data application
};

struct Fac {
    bool crcOk = false;
    bool enhancement = false;
    int identity = 0;
    bool modeE = false; // RM flag
    int occupancy = 0;
    int interleaver = 0;
    int mscMode = 0;
    int sdcMode = 0;
    int serviceCode = 0;
    int reconfiguration = 0;
    std::vector<FacService> services;

    bool hierarchical() const { return !modeE && (mscMode == 1 || mscMode == 2); }
    QString identityText() const;
    QString bandwidthText() const;
    QString interleaverText() const;
    QString mscText() const;
    QString sdcText() const;
    QString servicesText() const;
    // Nominal edges relative to DC, in kHz.
    std::optional<std::pair<double, double>> nominalChannel() const;
};

struct StreamInfo {
    int lengthA = 0; // bytes per multiplex frame
    int lengthB = 0;
    bool hierarchical = false;
    int hierarchicalProtection = 0;
};

struct Multiplex {
    int protectionA = 0;
    int protectionB = 0;
    std::vector<StreamInfo> streams;
};

struct SdcEntity {
    int type = 0;
    bool version = false;
    int shortId = -1; // -1 if it does not belong to one service
    QString name;
    QString text;
    QByteArray body; // the 4 leading bits in byte 0, then the body
    QString key() const;
};

struct Sdc {
    bool crcOk = false;
    int afsIndex = 0;
    std::vector<SdcEntity> entities;
};

Fac decodeFac(const QByteArray &data);
Sdc decodeSdc(const QByteArray &data, bool hierarchical);
// The body of SDC entity 0; the sdci tag has the same format.
Multiplex decodeMultiplex(const QByteArray &data, bool hierarchical);

QString robustnessName(int mode);     // "A".."E"
double framePeriod(int mode);         // seconds per multiplex frame
double guardInterval(int mode);       // ms for A-D, us for E
int pilotCarrierSpacing(int mode);    // carriers between gain pilots in one symbol

} // namespace rsci
