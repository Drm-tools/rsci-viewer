#include "StatusPanel.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

namespace {
const QString None = QStringLiteral("–");
QString number(std::optional<double> v, const char *unit, int digits = 1)
{
    return v ? QStringLiteral("%1 %2").arg(QString::number(*v, 'f', digits), QString::fromUtf8(unit)) : None;
}
} // namespace

StatusPanel::StatusPanel(QWidget *parent) : QWidget(parent)
{
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(6, 6, 6, 6);

    auto *f = addGroup(tr("Reception"));
    addRow(f, "sync", tr("Synchronisation"));
    addRow(f, "fac", tr("FAC"));
    addRow(f, "sdc", tr("SDC"));
    addRow(f, "audio", tr("Audio"));

    f = addGroup(tr("Signal"));
    addRow(f, "level", tr("Level"));
    addRow(f, "snr", tr("SNR"));
    addRow(f, "wmerf", tr("WMER FAC"));
    addRow(f, "wmerm", tr("WMER MSC"));
    addRow(f, "mer", tr("MER"));
    addRow(f, "delay", tr("Delay window"));
    addRow(f, "doppler", tr("Doppler"));
    addRow(f, "units", tr("Audio errors"));
    addRow(f, "ber", tr("PRBS BER"));

    f = addGroup(tr("Channel"));
    addRow(f, "freq", tr("Frequency"));
    addRow(f, "demod", tr("Demodulation"));
    addRow(f, "mode", tr("Robustness"));
    addRow(f, "bw", tr("Occupancy"));
    addRow(f, "interleaver", tr("Interleaver"));
    addRow(f, "msc", tr("MSC"));
    addRow(f, "sdcmode", tr("SDC"));

    f = addGroup(tr("Receiver"));
    addRow(f, "info", tr("Identification"));
    addRow(f, "active", tr("State"));
    addRow(f, "service", tr("Service"));
    addRow(f, "filter", tr("IF filter"));
    addRow(f, "time", tr("Receiver time"));
    addRow(f, "position", tr("Position"));

    f = addGroup(tr("Link"));
    addRow(f, "protocol", tr("Protocol"));
    addRow(f, "packets", tr("Packets"));
    addRow(f, "lost", tr("Lost packets"));
    addRow(f, "errors", tr("Bad packets"));
    addRow(f, "fragments", tr("PFT fragments"));
    addRow(f, "fec", tr("FEC repaired"));
    box->addStretch();
    clear();
}

QFormLayout *StatusPanel::addGroup(const QString &title)
{
    auto *group = new QGroupBox(title);
    auto *form = new QFormLayout(group);
    form->setContentsMargins(8, 4, 8, 6);
    form->setVerticalSpacing(3);
    form->setLabelAlignment(Qt::AlignLeft);
    layout()->addWidget(group);
    return form;
}

void StatusPanel::addRow(QFormLayout *form, const QString &key, const QString &label)
{
    auto *value = new QLabel(None);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    value->setTextFormat(Qt::PlainText); // the text comes from the network
    value->setWordWrap(true);
    form->addRow(label, value);
    m_values.insert(key, value);
}

void StatusPanel::set(const QString &key, const QString &text)
{
    QLabel *label = m_values.value(key);
    if (label && label->text() != text)
        label->setText(text);
}

void StatusPanel::setIndicator(const QString &key, std::optional<int> error)
{
    // Symbol and word carry the state; the colour only supports them.
    set(key, !error ? None : *error == 0 ? tr("✔ OK") : tr("✖ Error (%1)").arg(*error));
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QString style = !error ? QString()
        : *error == 0 ? (dark ? QStringLiteral("color:#0aac23") : QStringLiteral("color:#007a14"))
                      : (dark ? QStringLiteral("color:#eb6263;font-weight:bold") : QStringLiteral("color:#c02526;font-weight:bold"));
    if (m_values[key]->styleSheet() != style)
        m_values[key]->setStyleSheet(style);
}

void StatusPanel::clear()
{
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        it.value()->setText(None);
        it.value()->setStyleSheet({});
    }
    m_berErrors.fill(0);
    m_berBits.fill(0);
}

void StatusPanel::setStale(bool stale)
{
    setEnabled(!stale);
    if (stale) // an old "OK" must not look like a current one
        for (const char *key : {"sync", "fac", "sdc", "audio"})
            setIndicator(QString::fromLatin1(key), std::nullopt);
}

void StatusPanel::showFrame(const rsci::Frame &f)
{
    static const char *keys[] = {"sync", "fac", "sdc", "audio"};
    for (size_t i = 0; i < 4; ++i)
        setIndicator(QString::fromLatin1(keys[i]), f.status ? std::optional((*f.status)[i]) : std::nullopt);

    set("level", f.level.empty() ? None : number(f.level.back(), "dBµV"));
    set("snr", number(f.snr, "dB"));
    set("wmerf", number(f.wmerFac, "dB"));
    set("wmerm", number(f.wmerMsc, "dB"));
    set("mer", number(f.mer, "dB"));
    set("doppler", number(f.doppler, "Hz", 2));
    QStringList windows;
    for (const rsci::DelayWindow &w : f.delay)
        windows << QStringLiteral("%1 %: %2").arg(w.percent).arg(number(w.length, f.modeE() ? "µs" : "ms", 2));
    set("delay", windows.isEmpty() ? None : windows.join(QLatin1Char('\n')));
    if (f.haveAudio || !f.modeE()) // in mode E only every other packet has it
        set("units", f.haveAudio ? tr("%1 of %2 units").arg(f.audioUnitErrors).arg(f.audioUnits) : None);

    QStringList ber;
    for (size_t i = 0; i < 4; ++i) {
        if (f.ber[i]) {
            m_berErrors[i] += quint64(f.ber[i]->errors);
            m_berBits[i] += quint64(f.ber[i]->bits);
        }
        if (m_berBits[i])
            ber << tr("stream %1: %2").arg(i).arg(double(m_berErrors[i]) / double(m_berBits[i]), 0, 'e', 1);
    }
    set("ber", ber.isEmpty() ? None : ber.join(QLatin1Char('\n')));

    set("freq", f.frequencyHz ? QStringLiteral("%1 kHz").arg(QString::number(*f.frequencyHz / 1000.0, 'f', *f.frequencyHz % 1000 ? 3 : 0)) : None);
    static const QHash<QString, QString> demods{{"drm_", "DRM30"}, {"drm+", "DRM+"}, {"am__", "AM"}, {"usb_", "USB"}, {"lsb_", "LSB"},
                                                {"sam_", "Synchronous AM"}, {"nbfm", "Narrow FM"}, {"wbfm", "Wide FM"}};
    set("demod", f.demodulation.isEmpty() ? None : demods.value(f.demodulation, f.demodulation));
    set("mode", f.robustness ? tr("Mode %1").arg(rsci::robustnessName(*f.robustness)) : None);
    const bool fac = f.fac && f.fac->crcOk;
    set("bw", fac ? f.fac->bandwidthText() : None);
    set("interleaver", fac ? f.fac->interleaverText() : None);
    set("msc", fac ? f.fac->mscText() : None);
    set("sdcmode", fac ? f.fac->sdcText() : None);

    if (f.info.size() >= 16) // RRRR FF MM NN SSSSSS
        set("info", tr("%1, type %2, v%3.%4\nserial %5").arg(f.info.left(4), f.info.mid(4, 2), f.info.mid(6, 2), f.info.mid(8, 2), f.info.mid(10, 6)));
    else
        set("info", f.info.isEmpty() ? None : f.info);
    set("active", !f.activated ? None : *f.activated == QLatin1Char('1') ? tr("activated")
                  : *f.activated == QLatin1Char('0') ? tr("deactivated") : QString(*f.activated));
    set("service", !f.selectedService ? None : *f.selectedService < 0 ? tr("none selected") : tr("short Id %1").arg(*f.selectedService));
    set("filter", number(f.bandwidthKhz, "kHz"));
    set("time", f.utc.isValid() ? f.utc.toString(QStringLiteral("yyyy-MM-dd\nHH:mm:ss 'UTC'")) : None);
    set("position", f.gps && f.gps->latitude && f.gps->longitude
                        ? QStringLiteral("%1°, %2°").arg(*f.gps->latitude, 0, 'f', 4).arg(*f.gps->longitude, 0, 'f', 4) : None);
    set("protocol", f.protocol.isEmpty() ? None
        : QStringLiteral("%1 %2.%3").arg(f.protocol).arg(f.major).arg(f.minor)
              + (f.profile ? tr(", profile %1").arg(*f.profile) : QString()));
}

void StatusPanel::showStats(const dcp::DcpStats &s)
{
    const QLocale l;
    set("packets", tr("%1 (%2)").arg(l.toString(s.afPackets), l.formattedDataSize(qint64(s.bytes))));
    set("lost", l.toString(s.afLost));
    set("errors", l.toString(s.afErrors + s.pftErrors + s.notDcp));
    set("fragments", s.pftFragments ? l.toString(s.pftFragments) : tr("not used"));
    set("fec", s.pftFragments ? l.toString(s.fecRepaired) : None);
}
