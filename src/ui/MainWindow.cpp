#include "MainWindow.h"
#include "ControlView.h"
#include "MultiplexView.h"
#include "PlotView.h"
#include "StatusPanel.h"
#include "rsci/TagInfo.h"

#include <QAction>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDockWidget>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolBar>
#include <cmath>
#include <map>

namespace {
constexpr int RefreshMs = 200;
constexpr qint64 StaleMs = 2000;

QGridLayout *grid(QWidget *w)
{
    auto *g = new QGridLayout(w);
    g->setContentsMargins(6, 6, 6, 6);
    g->setSpacing(6);
    return g;
}

QString hexDump(const QByteArray &data)
{
    constexpr int maxBytes = 8192;
    QString s;
    for (int i = 0; i < std::min<qsizetype>(data.size(), maxBytes); i += 16) {
        const QByteArray line = data.mid(i, 16);
        QString text;
        for (char c : line)
            text += c >= 32 && c < 127 ? QLatin1Char(c) : QLatin1Char('.');
        s += QStringLiteral("%1  %2  %3\n").arg(i, 4, 16, QLatin1Char('0')).arg(QString::fromLatin1(line.toHex(' ')), -47).arg(text);
    }
    if (data.size() > maxBytes)
        s += QStringLiteral("… %1 more bytes\n").arg(data.size() - maxBytes);
    return s;
}
} // namespace

MainWindow::MainWindow(const Options &options, QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(tr("RSCI Viewer"));
    resize(1320, 860);

    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(buildSignalTab(), tr("Signal"));
    m_tabs->addTab(buildHistoryTab(), tr("History"));
    m_multiplex = new MultiplexView;
    m_tabs->addTab(m_multiplex, tr("Multiplex"));
    m_tabs->addTab(buildTagTab(), tr("Tags"));
    m_control = new ControlView;
    m_tabs->addTab(m_control, tr("Control"));
    connect(m_control, &ControlView::sendRequested, this, &MainWindow::sendCommand);
    setCentralWidget(m_tabs);

    m_status = new StatusPanel;
    auto *scroll = new QScrollArea;
    scroll->setWidget(m_status);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(270);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *dock = new QDockWidget(tr("Status"));
    dock->setObjectName(QStringLiteral("status"));
    dock->setFeatures(QDockWidget::DockWidgetMovable);
    dock->setWidget(scroll);
    addDockWidget(Qt::LeftDockWidgetArea, dock);

    m_state = new QLabel;
    statusBar()->addWidget(m_state, 1);
    buildToolBar();

    QSettings settings;
    restoreGeometry(settings.value(QStringLiteral("geometry")).toByteArray());
    m_port->setValue(options.port ? *options.port : settings.value(QStringLiteral("port"), 50000).toInt());
    m_control->setPort(settings.value(QStringLiteral("controlPort"), 50001).toInt());
    // An address on the command line describes the whole endpoint, so do not mix in saved parts.
    const bool given = options.port || !options.group.isEmpty() || !options.interfaceAddress.isEmpty();
    m_group->setText(given ? options.group : settings.value(QStringLiteral("group")).toString());
    const QString address = given ? options.interfaceAddress : settings.value(QStringLiteral("interface")).toString();
    if (!address.isEmpty()) {
        int i = m_interface->findData(address);
        if (i < 0 && given) {
            m_interface->addItem(address, address);
            i = m_interface->count() - 1;
        }
        m_interface->setCurrentIndex(std::max(0, i));
    }

    connect(&m_receiver, &UdpReceiver::frameReceived, this, &MainWindow::onFrame);
    connect(&m_receiver, &UdpReceiver::sourcesChanged, this, &MainWindow::updateSources);
    connect(&m_receiver, &UdpReceiver::currentSourceChanged, this, [this](const QString &name) {
        clearAll();
        if (!name.isEmpty())
            log(tr("Showing %1").arg(name));
        updateSources();
    });
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::refresh);
    m_timer.start(RefreshMs);
    updateSources();
    startListening();
}

void MainWindow::buildToolBar()
{
    auto *bar = addToolBar(tr("Connection"));
    bar->setObjectName(QStringLiteral("connection"));
    bar->setMovable(false);

    const auto label = [bar](const QString &text) {
        auto *l = new QLabel(text);
        l->setContentsMargins(8, 0, 4, 0);
        bar->addWidget(l);
    };
    label(tr("UDP port"));
    m_port = new QSpinBox;
    m_port->setRange(1, 65535);
    m_port->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_port->setMinimumWidth(60);
    bar->addWidget(m_port);

    label(tr("Interface"));
    m_interface = new QComboBox;
    m_interface->addItem(tr("All"), QString());
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (!e.ip().isLinkLocal())
                m_interface->addItem(QStringLiteral("%1 (%2)").arg(e.ip().toString(), i.humanReadableName()), e.ip().toString());
    bar->addWidget(m_interface);

    label(tr("Multicast group"));
    m_group = new QLineEdit;
    m_group->setPlaceholderText(tr("none"));
    m_group->setMaximumWidth(140);
    bar->addWidget(m_group);
    connect(m_group, &QLineEdit::returnPressed, this, &MainWindow::startListening);

    m_listen = bar->addAction(tr("Listen"));
    connect(m_listen, &QAction::triggered, this, &MainWindow::toggleListening);
    bar->addSeparator();

    label(tr("Sender"));
    m_source = new QComboBox;
    m_source->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar->addWidget(m_source);
    connect(m_source, &QComboBox::activated, this, [this] { m_receiver.selectSource(m_source->currentData().toString()); });

    label(tr("History"));
    m_window = new QComboBox;
    m_window->addItem(tr("2 minutes"), 120);
    m_window->addItem(tr("10 minutes"), 600);
    m_window->addItem(tr("1 hour"), 3600);
    bar->addWidget(m_window);
    const auto applyWindow = [this] {
        for (HistoryPlot *p : m_histories)
            p->setWindow(m_window->currentData().toInt());
    };
    connect(m_window, &QComboBox::currentIndexChanged, this, applyWindow);
    applyWindow();

    bar->addSeparator();
    m_freeze = bar->addAction(tr("Freeze"));
    m_freeze->setCheckable(true);
    m_freeze->setShortcut(Qt::Key_F5);
    m_freeze->setToolTip(tr("Stop updating the display; reception goes on (F5)"));
    connect(m_freeze, &QAction::toggled, this, [this](bool on) { m_frozen = on; });
    connect(bar->addAction(tr("Clear")), &QAction::triggered, this, &MainWindow::clearAll);
}

QWidget *MainWindow::buildSignalTab()
{
    auto *w = new QWidget;
    auto *g = grid(w);
    m_spectrum = new CurvePlot(tr("Power spectral density (rpsd)"), tr("PSD"), tr("dB"), QStringLiteral("dB"), 10);
    m_spectrum->setXTitle(tr("Offset from DRM reference frequency, kHz"), QStringLiteral("kHz"));
    m_spectrum->setBand(tr("Nominal DRM channel"), std::nullopt);
    m_impulse = new CurvePlot(tr("Impulse response (rpir)"), tr("Power"), tr("dB"), QStringLiteral("dB"), 10);
    m_impulse->setXTitle(tr("Relative delay, ms"), QStringLiteral("ms"));
    m_pilots = new PilotPlot;
    m_response = new CurvePlot(tr("Channel response from pilots (rpil)"), tr("Gain"), tr("dB, relative to maximum"), QStringLiteral("dB"), 5);
    m_response->setXTitle(tr("Carrier, counted from the lowest"), QString());
    g->addWidget(m_spectrum, 0, 0);
    g->addWidget(m_impulse, 0, 1);
    g->addWidget(m_response, 1, 0);
    g->addWidget(m_pilots, 1, 1);
    return w;
}

QWidget *MainWindow::buildHistoryTab()
{
    auto *w = new QWidget;
    auto *g = grid(w);
    m_quality = new HistoryPlot(tr("Modulation quality"), tr("dB"), QStringLiteral("dB"), 10, {tr("WMER MSC"), tr("WMER FAC"), tr("MER"), tr("SNR")});
    m_level = new HistoryPlot(tr("Signal level (rdbv)"), tr("dBµV"), QStringLiteral("dBµV"), 10, {tr("Level")});
    m_delay = new HistoryPlot(tr("Delay window (rdel)"), tr("ms"), QStringLiteral("ms"), 1, {tr("90 %"), tr("95 %"), tr("99 %")});
    m_doppler = new HistoryPlot(tr("Doppler spread (rdop)"), tr("Hz"), QStringLiteral("Hz"), 1, {tr("Doppler")});
    m_audio = new HistoryPlot(tr("Corrupted audio units per super frame (rafs)"), tr("%"), QStringLiteral("%"), 5, {tr("Corrupted")});
    m_audio->setFixedRange(0, 100);
    m_histories = {m_quality, m_level, m_delay, m_doppler, m_audio};
    g->addWidget(m_quality, 0, 0, 1, 2);
    g->addWidget(m_level, 1, 0);
    g->addWidget(m_audio, 1, 1);
    g->addWidget(m_delay, 2, 0);
    g->addWidget(m_doppler, 2, 1);
    for (int r = 0; r < 3; ++r)
        g->setRowStretch(r, 1);
    return w;
}

QWidget *MainWindow::buildTagTab()
{
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_tagTable = new QTableWidget(0, 4);
    m_tagTable->setHorizontalHeaderLabels({tr("Tag"), tr("Description"), tr("Bits"), tr("Value")});
    m_tagTable->setColumnWidth(0, 60);
    m_tagTable->setColumnWidth(1, 310);
    m_tagTable->setColumnWidth(2, 60);
    m_tagTable->horizontalHeader()->setStretchLastSection(true);
    m_tagTable->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_tagTable->verticalHeader()->hide();
    m_tagTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tagTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tagTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tagTable->setAlternatingRowColors(true);
    m_tagHex = new QPlainTextEdit;
    m_tagHex->setReadOnly(true);
    m_tagHex->setFont(mono);
    m_tagHex->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_tagHex->setPlaceholderText(tr("Select a tag to see its bytes"));
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(1000);
    m_log->setPlaceholderText(tr("Messages"));
    connect(m_tagTable, &QTableWidget::itemSelectionChanged, this, &MainWindow::showTags);

    auto *bottom = new QSplitter;
    bottom->addWidget(m_tagHex);
    bottom->addWidget(m_log);
    auto *all = new QSplitter(Qt::Vertical);
    all->addWidget(m_tagTable);
    all->addWidget(bottom);
    all->setStretchFactor(0, 3);
    all->setStretchFactor(1, 1);
    return all;
}

void MainWindow::toggleListening()
{
    if (m_receiver.isListening()) {
        m_receiver.stop();
        setListening(false);
        log(tr("Stopped"));
    } else {
        startListening();
    }
}

void MainWindow::startListening()
{
    ListenConfig config;
    config.port = quint16(m_port->value());
    config.interfaceAddress = QHostAddress(m_interface->currentData().toString());
    const QString group = m_group->text().trimmed();
    QString error;
    if (!group.isEmpty() && (!config.group.setAddress(group) || !config.group.isMulticast()))
        error = tr("\"%1\" is not a multicast address").arg(group);

    m_receiver.selectSource({});
    m_endpoint = tr("UDP port %1").arg(config.port) + (group.isEmpty() ? QString() : tr(", group %1").arg(group));
    if (error.isEmpty() && m_receiver.start(config, &error)) {
        setListening(true);
        log(tr("Listening on %1").arg(m_endpoint));
    } else {
        const QString message = tr("Cannot listen on %1: %2").arg(m_endpoint, error);
        m_receiver.stop();
        setListening(false);
        m_endpoint = message;
        log(message);
    }
    refresh();
}

void MainWindow::setListening(bool listening)
{
    m_listen->setText(listening ? tr("Stop") : tr("Listen"));
    if (!listening)
        m_endpoint = tr("Not listening");
    for (QWidget *w : {static_cast<QWidget *>(m_port), static_cast<QWidget *>(m_interface), static_cast<QWidget *>(m_group)})
        w->setEnabled(!listening);
}

void MainWindow::updateSources()
{
    const QString selected = m_source->currentIndex() > 0 ? m_source->currentData().toString() : QString();
    m_source->clear();
    const QString current = m_receiver.currentSource();
    m_source->addItem(current.isEmpty() || !selected.isEmpty() ? tr("Automatic") : tr("Automatic (%1)").arg(current), QString());
    for (const QString &name : m_receiver.sources())
        m_source->addItem(name, name);
    m_source->setCurrentIndex(std::max(0, m_source->findData(selected)));
    if (!selected.isEmpty() && m_source->currentIndex() == 0)
        m_receiver.selectSource({});
}

void MainWindow::onFrame(const rsci::Frame &f)
{
    // The history has to see every frame; everything else shows only the latest.
    const auto window = [&f](int percent) -> std::optional<double> {
        for (const rsci::DelayWindow &w : f.delay)
            if (w.percent == percent)
                return w.length;
        return std::nullopt;
    };
    const qint64 t = f.receivedMs;
    m_quality->append(t, {f.wmerMsc, f.wmerFac, f.mer, f.snr});
    m_level->append(t, {f.level.empty() ? std::nullopt : std::optional(f.maxLevel())});
    m_delay->append(t, {window(90), window(95), window(99)});
    m_doppler->append(t, {f.doppler});
    // In mode E every other packet has no audio status; that is not an interruption.
    if (f.haveAudio || !f.modeE())
        m_audio->append(t, {f.haveAudio ? std::optional(100.0 * f.audioUnitErrors / f.audioUnits) : std::nullopt});
    m_multiplex->addFrame(f);

    const QString problem = f.problems.join(QStringLiteral("; "));
    if (!problem.isEmpty() && problem != m_lastProblem)
        log(tr("Packet %1: %2").arg(f.afSeq).arg(problem));
    m_lastProblem = problem;
    if (f.lostBefore)
        log(tr("%n packet(s) lost before packet %1", nullptr, f.lostBefore).arg(f.afSeq));

    m_frame = f;
    m_haveFrame = true;
    m_newFrame = true;
}

void MainWindow::refresh()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 age = m_haveFrame ? now - m_frame.receivedMs : 0;
    const dcp::DcpStats stats = m_receiver.currentStats();
    QString state = m_endpoint;
    if (m_receiver.isListening()) {
        if (m_haveFrame && age > StaleMs)
            state += tr("   ⚠ No packets for %1 s").arg(age / 1000);
        else if (!m_haveFrame && stats.datagrams && !stats.lastError.isEmpty())
            state += tr("   ⚠ %1 datagrams received, but none decoded: %2").arg(stats.datagrams).arg(stats.lastError);
        else if (!m_haveFrame)
            state += tr("   Waiting for packets");
        else
            state += tr("   Receiving");
    }
    if (m_frozen)
        state += tr("   Display frozen");
    if (m_state->text() != state)
        m_state->setText(state);
    m_status->setStale(!m_haveFrame || age > StaleMs);
    m_control->setStale(!m_haveFrame || age > StaleMs);
    // Also for a silent receiver: a command may be what makes it send again.
    m_control->setTarget(m_receiver.currentAddress());

    if (m_frozen)
        return;
    m_status->showStats(stats);
    for (HistoryPlot *p : m_histories)
        p->refresh(now);
    m_multiplex->refresh();
    if (m_newFrame) {
        m_newFrame = false;
        showFrame();
    }
}

void MainWindow::showFrame()
{
    const rsci::Frame &f = m_frame;
    m_status->showFrame(f);
    m_control->showFrame(f);

    if (f.spectrum) {
        std::vector<QPointF> points;
        for (size_t i = 0; i < f.spectrum->db.size(); ++i)
            points.emplace_back(f.spectrum->firstKhz + double(i) * f.spectrum->stepKhz, f.spectrum->db[i]);
        m_spectrum->setCurve(points);
        m_spectrum->setBand(tr("Nominal DRM channel"), f.fac && f.fac->crcOk ? f.fac->nominalChannel() : std::nullopt);
    } else {
        m_spectrum->clear();
    }

    const QString unit = f.modeE() ? QStringLiteral("µs") : QStringLiteral("ms");
    if (f.impulse && f.impulse->db.size() > 1 && f.impulse->end > f.impulse->start) {
        std::vector<QPointF> points;
        const double step = (f.impulse->end - f.impulse->start) / double(f.impulse->db.size() - 1);
        for (size_t i = 0; i < f.impulse->db.size(); ++i)
            points.emplace_back(f.impulse->start + double(i) * step, f.impulse->db[i]);
        m_impulse->setXTitle(tr("Relative delay, %1").arg(unit), unit);
        m_impulse->setCurve(points);
    } else {
        m_impulse->clear();
    }

    std::vector<QPointF> cells;
    std::map<int, std::pair<double, int>> power; // carrier -> sum, count
    const int spacing = rsci::pilotCarrierSpacing(f.robustness.value_or(-1));
    for (const rsci::PilotSymbol &s : f.pilots)
        for (size_t k = 0; k < s.cells.size(); ++k) {
            const QPointF &c = s.cells[k];
            if (c.isNull())
                continue; // the unused DC carrier of mode D
            cells.push_back(c);
            auto &p = power[s.offset + int(k) * spacing];
            p.first += c.x() * c.x() + c.y() * c.y();
            ++p.second;
        }
    m_pilots->setCells(cells);
    double maximum = 0;
    for (const auto &[carrier, p] : power)
        maximum = std::max(maximum, p.first / p.second);
    std::vector<QPointF> response;
    for (const auto &[carrier, p] : power)
        response.emplace_back(carrier, 10 * std::log10(std::max(p.first / p.second / maximum, 1e-9)));
    if (response.size() > 1)
        m_response->setCurve(response);
    else
        m_response->clear();

    m_delay->setYTitle(unit, unit);
    m_delay->setReference(tr("Guard interval"), f.robustness ? std::optional(rsci::guardInterval(*f.robustness)) : std::nullopt);
    showTags();
}

void MainWindow::showTags()
{
    const auto &tags = m_frame.tags;
    const QSignalBlocker blocker(m_tagTable);
    // Follow the selected tag by name, because its row can change from packet to packet.
    static const int NameRole = Qt::UserRole;
    const QModelIndexList selected = m_tagTable->selectionModel()->selectedRows();
    const QByteArray name = selected.isEmpty() ? QByteArray() : m_tagTable->item(selected.front().row(), 0)->data(NameRole).toByteArray();

    m_tagTable->setRowCount(int(tags.size()));
    int match = -1;
    for (int row = 0; row < int(tags.size()); ++row) {
        const rsci::Tag &t = tags[size_t(row)];
        const QStringList texts{QString::fromLatin1(t.name), rsci::tagDescription(t.name), QString::number(t.bits), t.summary};
        for (int c = 0; c < texts.size(); ++c) {
            QTableWidgetItem *item = m_tagTable->item(row, c);
            if (!item)
                m_tagTable->setItem(row, c, item = new QTableWidgetItem);
            if (item->text() != texts[c])
                item->setText(texts[c]);
        }
        m_tagTable->item(row, 0)->setData(NameRole, t.name);
        if (match < 0 && !name.isEmpty() && t.name == name)
            match = row;
    }
    if (match >= 0) {
        if (selected.front().row() != match)
            m_tagTable->selectRow(match);
        const QString dump = hexDump(tags[size_t(match)].value);
        if (m_tagHex->toPlainText() != dump)
            m_tagHex->setPlainText(dump);
    } else {
        m_tagTable->clearSelection();
        m_tagHex->clear();
    }
}

void MainWindow::sendCommand(const rsci::control::Command &command, const QString &text)
{
    // Same RSCI revision as the receiver, or the current one if it is not known.
    const bool known = m_haveFrame && m_frame.protocol == QLatin1String("RSCI");
    const QByteArray datagram = rsci::control::packet(command, m_controlSeq++, known ? m_frame.major : 5, known ? m_frame.minor : 0);
    const QString address = m_receiver.currentAddress().toString();
    const quint16 port = quint16(m_control->port());
    const QString what = tr("%1 (%2) to %3 port %4").arg(QString::fromLatin1(command.tag), text, address).arg(port);
    if (known && std::pair(m_frame.major, m_frame.minor) < rsci::control::definedSince(command))
        m_control->log(tr("Note: %1 with this value is not part of RSCI %2.%3, which the receiver uses. It may be ignored.")
                           .arg(QString::fromLatin1(command.tag)).arg(m_frame.major).arg(m_frame.minor));
    QString error;
    m_control->log(m_receiver.sendToCurrent(port, datagram, &error) ? tr("Sent %1").arg(what) : tr("Could not send %1: %2").arg(what, error));
}

void MainWindow::clearAll()
{
    m_haveFrame = false;
    m_newFrame = false;
    m_frame = {};
    m_lastProblem.clear();
    m_status->clear();
    m_multiplex->clear();
    m_control->clearReported();
    m_spectrum->clear();
    m_impulse->clear();
    m_response->clear();
    m_pilots->setCells({});
    for (HistoryPlot *p : m_histories)
        p->clear();
    showTags();
}

void MainWindow::log(const QString &text)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss  ")) + text);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    QSettings settings;
    settings.setValue(QStringLiteral("geometry"), saveGeometry());
    settings.setValue(QStringLiteral("port"), m_port->value());
    settings.setValue(QStringLiteral("controlPort"), m_control->port());
    settings.setValue(QStringLiteral("group"), m_group->text().trimmed());
    settings.setValue(QStringLiteral("interface"), m_interface->currentData().toString());
    QMainWindow::closeEvent(e);
}
