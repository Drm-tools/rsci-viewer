#include "ControlView.h"
#include "rsci/TagInfo.h"

#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

namespace ctl = rsci::control;

namespace {
const QString None = QStringLiteral("–");

QPushButton *button(const QString &text) { return new QPushButton(text); }
} // namespace

ControlView::ControlView(QWidget *parent) : QWidget(parent)
{
    m_target = new QLabel;
    m_port = new QSpinBox;
    m_port->setRange(1, 65535);
    m_port->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_port->setMinimumWidth(70);
    auto *destination = new QHBoxLayout;
    destination->addWidget(new QLabel(tr("Send to")));
    destination->addWidget(m_target);
    destination->addSpacing(12);
    destination->addWidget(new QLabel(tr("UDP port")));
    destination->addWidget(m_port);
    destination->addStretch();

    m_commands = new QWidget;
    m_grid = new QGridLayout(m_commands);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(14);
    m_grid->setVerticalSpacing(8);
    const QStringList headers{tr("Command"), tr("Tag"), tr("Value"), QString(), tr("Receiver reports")};
    for (int c = 0; c < headers.size(); ++c)
        m_grid->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(headers[c])), 0, c);
    m_grid->setColumnStretch(4, 1);

    m_frequency = new QDoubleSpinBox;
    m_frequency->setRange(0, 4294967.295);
    m_frequency->setDecimals(3);
    m_frequency->setSingleStep(5);
    m_frequency->setSuffix(tr(" kHz"));
    auto *tune = button(tr("Set"));
    connect(tune, &QPushButton::clicked, this, [this] {
        emit sendRequested(ctl::frequency(quint32(std::llround(m_frequency->value() * 1000))), m_frequency->text());
    });
    addRow("cfre", {}, {m_frequency}, {tune}, "frequency");

    m_demodulation = new QComboBox;
    for (const auto &[type, name] : std::initializer_list<std::pair<const char *, QString>>{
             {"drm_", tr("DRM30, modes A to D")}, {"drm+", tr("DRM+, mode E")}, {"am__", tr("AM")}, {"usb_", tr("USB")},
             {"lsb_", tr("LSB")}, {"sam_", tr("Synchronous AM")}, {"nbfm", tr("Narrow band FM")}, {"wbfm", tr("Wide band FM")},
             {"fm__", tr("FM, Dream only")}})
        m_demodulation->addItem(QStringLiteral("%1 (%2)").arg(name, QLatin1String(type)), QByteArray(type));
    auto *demodulate = button(tr("Set"));
    connect(demodulate, &QPushButton::clicked, this, [this] {
        emit sendRequested(ctl::demodulation(m_demodulation->currentData().toByteArray()), m_demodulation->currentText());
    });
    addRow("cdmo", {}, {m_demodulation}, {demodulate}, "demodulation");

    m_bandwidth = new QDoubleSpinBox;
    m_bandwidth->setRange(0.1, 127.9); // limit of the number format
    m_bandwidth->setDecimals(1);
    m_bandwidth->setValue(10);
    m_bandwidth->setSuffix(tr(" kHz"));
    m_rule = new QComboBox;
    m_rule->addItem(tr("at most (cbws)"), false);
    m_rule->addItem(tr("at least (cbwg)"), true);
    m_rule->setToolTip(tr("Which filter the receiver takes if it does not have exactly this one"));
    auto *filter = button(tr("Set"));
    connect(filter, &QPushButton::clicked, this, [this] {
        emit sendRequested(ctl::bandwidth(m_bandwidth->value(), m_rule->currentData().toBool()),
                           m_rule->currentText() + QLatin1Char(' ') + m_bandwidth->text());
    });
    addRow("cbws, cbwg", tr("Set IF filter bandwidth"), {m_rule, m_bandwidth}, {filter}, "bandwidth");

    m_service = new QComboBox;
    for (int i = 0; i < 4; ++i)
        m_service->addItem(tr("Short Id %1").arg(i), i);
    auto *service = button(tr("Set"));
    connect(service, &QPushButton::clicked, this, [this] {
        emit sendRequested(ctl::service(m_service->currentData().toInt()), m_service->currentText());
    });
    addRow("cser", {}, {m_service}, {service}, "service");

    m_profile = new QComboBox;
    for (const auto &[profile, name] : std::initializer_list<std::pair<char, QString>>{
             {'A', tr("A: normal")}, {'B', tr("B: very low bit rate")}, {'C', tr("C: low bit rate")},
             {'D', tr("D: high bit rate, with pilots")}, {'G', tr("G: sub-sampled, with statistics")}, {'Q', tr("Q: QoSAM")},
             {'R', tr("R: minimum receiver")}})
        m_profile->addItem(name, profile);
    for (char c = '1'; c <= '9'; ++c)
        m_profile->addItem(tr("%1: user defined").arg(QLatin1Char(c)), c);
    m_profile->addItem(tr("0: no output"), '0');
    m_profile->setToolTip(tr("With \"no output\" the receiver stops sending packets to this viewer"));
    auto *profile = button(tr("Set"));
    connect(profile, &QPushButton::clicked, this, [this] {
        emit sendRequested(ctl::profile(char(m_profile->currentData().toInt())), m_profile->currentText());
    });
    addRow("cpro", {}, {m_profile}, {profile}, "profile");

    auto *on = button(tr("Activate"));
    auto *off = button(tr("Deactivate"));
    connect(on, &QPushButton::clicked, this, [this] { emit sendRequested(ctl::activate(true), tr("activate")); });
    connect(off, &QPushButton::clicked, this, [this] { emit sendRequested(ctl::activate(false), tr("deactivate")); });
    addRow("cact", {}, {}, {on, off}, "active");

    m_recording = new QComboBox;
    m_recording->addItem(tr("IQ signal"), 0);
    for (char c : {'A', 'B', 'C', 'D', 'Q', 'R'})
        m_recording->addItem(tr("RSCI, profile %1").arg(QLatin1Char(c)), c);
    auto *start = button(tr("Start"));
    auto *stop = button(tr("Stop"));
    const auto record = [this](bool run) {
        const char what = char(m_recording->currentData().toInt());
        emit sendRequested(what ? ctl::recordProfile(what, run) : ctl::recordIq(run),
                           (run ? tr("start, %1") : tr("stop, %1")).arg(m_recording->currentText()));
    };
    connect(start, &QPushButton::clicked, this, [record] { record(true); });
    connect(stop, &QPushButton::clicked, this, [record] { record(false); });
    m_recording->setToolTip(tr("The receiver stores the recording itself"));
    addRow("crec", {}, {m_recording}, {start, stop}, {});

    auto *note = new QLabel(tr("RSCI has no acknowledgement and UDP can lose a command: compare with what the receiver reports. "
                               "A receiver may ignore commands that it does not support."));
    note->setWordWrap(true);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(500);
    m_log->setPlaceholderText(tr("Sent commands"));

    auto *box = new QVBoxLayout(this);
    box->setSpacing(12);
    box->addLayout(destination);
    box->addWidget(m_commands);
    box->addWidget(note);
    box->addWidget(m_log, 1);
    setTarget({});
}

void ControlView::addRow(const QByteArray &tag, const QString &description, const QList<QWidget *> &inputs,
                         const QList<QWidget *> &buttons, const QString &reportedKey)
{
    const int row = m_grid->rowCount();
    m_grid->addWidget(new QLabel(description.isEmpty() ? rsci::tagDescription(tag) : description), row, 0);
    auto *tagLabel = new QLabel(QString::fromLatin1(tag));
    tagLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_grid->addWidget(tagLabel, row, 1);
    for (const auto &[widgets, column] : {std::pair(inputs, 2), std::pair(buttons, 3)}) {
        auto *line = new QHBoxLayout;
        for (QWidget *w : widgets)
            line->addWidget(w, column == 2 ? 1 : 0);
        if (column == 3)
            line->addStretch();
        m_grid->addLayout(line, row, column);
    }
    if (!reportedKey.isEmpty()) {
        auto *value = new QLabel(None);
        value->setTextFormat(Qt::PlainText);
        m_grid->addWidget(value, row, 4);
        m_reported.insert(reportedKey, value);
    }
}

void ControlView::setTarget(const QHostAddress &address)
{
    m_commands->setEnabled(!address.isNull());
    m_target->setText(address.isNull() ? tr("(unknown until the viewer listens and receives packets)")
                                       : QStringLiteral("<b>%1</b>").arg(address.toString().toHtmlEscaped()));
}

void ControlView::setStale(bool stale)
{
    for (QLabel *label : m_reported)
        label->setEnabled(!stale);
}

void ControlView::setPort(int port) { m_port->setValue(port); }

int ControlView::port() const
{
    m_port->interpretText(); // also takes a number that is still being typed
    return m_port->value();
}

void ControlView::report(const QString &key, const QString &text)
{
    QLabel *label = m_reported.value(key);
    if (label->text() != text)
        label->setText(text);
}

void ControlView::clearReported()
{
    for (QLabel *label : m_reported)
        label->setText(None);
    m_filled = false;
}

void ControlView::showFrame(const rsci::Frame &f)
{
    report("frequency", f.frequencyHz ? QStringLiteral("%1 kHz").arg(*f.frequencyHz / 1000.0, 0, 'f', 3) : None);
    const int type = m_demodulation->findData(f.demodulation.toLatin1());
    report("demodulation", f.demodulation.isEmpty() ? None : type < 0 ? f.demodulation : m_demodulation->itemText(type));
    report("bandwidth", f.bandwidthKhz ? QStringLiteral("%1 kHz").arg(*f.bandwidthKhz, 0, 'f', 1) : None);
    report("service", !f.selectedService ? None : *f.selectedService < 0 ? tr("none selected") : tr("Short Id %1").arg(*f.selectedService));
    const int profile = f.profile ? m_profile->findData(int(f.profile->toLatin1())) : -1;
    report("profile", !f.profile ? None : profile < 0 ? QString(*f.profile) : m_profile->itemText(profile));
    report("active", !f.activated ? None : *f.activated == QLatin1Char('1') ? tr("activated")
                     : *f.activated == QLatin1Char('0') ? tr("deactivated") : QString(*f.activated));

    if (m_filled)
        return;
    // Once per receiver, so that a value being entered is never overwritten.
    m_filled = true;
    if (f.frequencyHz)
        m_frequency->setValue(*f.frequencyHz / 1000.0);
    if (f.bandwidthKhz)
        m_bandwidth->setValue(*f.bandwidthKhz);
    if (type >= 0)
        m_demodulation->setCurrentIndex(type);
    if (profile >= 0)
        m_profile->setCurrentIndex(profile);
    if (f.selectedService && *f.selectedService >= 0)
        m_service->setCurrentIndex(m_service->findData(*f.selectedService));
}

void ControlView::log(const QString &text)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss  ")) + text);
}
