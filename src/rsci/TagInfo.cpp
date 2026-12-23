#include "TagInfo.h"

#include <QHash>

namespace rsci {

QString tagDescription(const QByteArray &name)
{
    static const QHash<QByteArray, QString> names{
        // Protocol
        {"*ptr", QStringLiteral("Protocol type and revision")},
        {"*dmy", QStringLiteral("Dummy tag (padding)")},
        {"dlfc", QStringLiteral("DRM logical frame count")},
        {"rpro", QStringLiteral("RSCI output profile")},
        {"fmjd", QStringLiteral("Date and time (fractional Modified Julian Date)")},
        {"time", QStringLiteral("Date and time (ASCII)")},
        {"rgps", QStringLiteral("GPS information")},
        {"ralc", QStringLiteral("Allowed commands")},
        {"info", QStringLiteral("Free text information (MDI)")},
        // Transmission
        {"rdmo", QStringLiteral("Receiver demodulation type")},
        {"rfre", QStringLiteral("Reception frequency")},
        {"rdbv", QStringLiteral("Received signal strength")},
        {"rsnr", QStringLiteral("Signal to noise ratio")},
        // Receiver
        {"rinf", QStringLiteral("Receiver type")},
        {"ract", QStringLiteral("Receiver activated")},
        {"rsta", QStringLiteral("Status of receiver")},
        {"rbw_", QStringLiteral("IF filter bandwidth")},
        {"rser", QStringLiteral("Selected service")},
        {"rtty", QStringLiteral("Received test type")},
        {"rafs", QStringLiteral("Audio status")},
        {"reas", QStringLiteral("Extended audio status")},
        // Multiplex
        {"robm", QStringLiteral("Robustness mode")},
        {"fac_", QStringLiteral("Fast Access Channel")},
        {"sdc_", QStringLiteral("Service Description Channel")},
        {"sdci", QStringLiteral("SDC information (multiplex description)")},
        {"str0", QStringLiteral("MSC stream 0 data")},
        {"str1", QStringLiteral("MSC stream 1 data")},
        {"str2", QStringLiteral("MSC stream 2 data")},
        {"str3", QStringLiteral("MSC stream 3 data")},
        {"rpil", QStringLiteral("Gain reference pilots")},
        // Measurements
        {"rwmf", QStringLiteral("Weighted MER of the FAC cells")},
        {"rwmm", QStringLiteral("Weighted MER of the MSC cells")},
        {"rmer", QStringLiteral("Modulation error ratio (MER)")},
        {"rbp0", QStringLiteral("Bit error rate of MSC stream 0")},
        {"rbp1", QStringLiteral("Bit error rate of MSC stream 1")},
        {"rbp2", QStringLiteral("Bit error rate of MSC stream 2")},
        {"rbp3", QStringLiteral("Bit error rate of MSC stream 3")},
        {"rdel", QStringLiteral("Delay window")},
        {"rdop", QStringLiteral("Doppler estimation")},
        {"rpsd", QStringLiteral("Power spectral density")},
        {"rpir", QStringLiteral("Power impulse response")},
        {"rnic", QStringLiteral("Narrow band interferer (from constellation)")},
        {"rnip", QStringLiteral("Narrow band interferer (from spectrum)")},
        {"Bint", QStringLiteral("Narrow band interferer (Dream's own tag)")},
        {"rama", QStringLiteral("Encoded analogue-mode audio")},
        // Statistics
        {"xdbv", QStringLiteral("Statistics: received signal strength")},
        {"xwmf", QStringLiteral("Statistics: weighted MER of the FAC cells")},
        {"xwmm", QStringLiteral("Statistics: weighted MER of the MSC cells")},
        {"xmer", QStringLiteral("Statistics: modulation error ratio")},
        {"xdel", QStringLiteral("Statistics: delay window")},
        {"xdop", QStringLiteral("Statistics: Doppler estimation")},
        {"xpsd", QStringLiteral("Statistics: power spectral density")},
        {"xpir", QStringLiteral("Statistics: power impulse response")},
        {"xnic", QStringLiteral("Statistics: interferer (from constellation)")},
        {"xnip", QStringLiteral("Statistics: interferer (from spectrum)")},
        {"rsst", QStringLiteral("Statistics: receiver status")},
        {"rast", QStringLiteral("Statistics: audio quality")},
        // Commands
        {"cact", QStringLiteral("Activate receiver")},
        {"cfre", QStringLiteral("Set reception frequency")},
        {"cdmo", QStringLiteral("Set demodulation type")},
        {"cbws", QStringLiteral("Set IF filter bandwidth, at most")},
        {"cbwg", QStringLiteral("Set IF filter bandwidth, at least")},
        {"cser", QStringLiteral("Select service")},
        {"crec", QStringLiteral("Start/stop recording")},
        {"cpro", QStringLiteral("Select RSCI output profile")},
    };
    return names.value(name);
}

} // namespace rsci
