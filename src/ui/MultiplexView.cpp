#include "MultiplexView.h"

#include <QDateTime>
#include <QHeaderView>
#include <QLabel>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr qint64 ServiceTimeoutMs = 20000;
constexpr int MaxEntities = 200;

QTableWidget *table(const QStringList &headers)
{
    auto *t = new QTableWidget(0, int(headers.size()));
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setAlternatingRowColors(true);
    t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return t;
}

void setRow(QTableWidget *t, int row, const QStringList &texts)
{
    for (int c = 0; c < texts.size(); ++c) {
        QTableWidgetItem *item = t->item(row, c);
        if (!item)
            t->setItem(row, c, item = new QTableWidgetItem);
        if (item->text() != texts[c]) {
            item->setText(texts[c]);
            item->setToolTip(texts[c].toHtmlEscaped());
        }
    }
}

QWidget *titled(const QString &title, QWidget *content)
{
    auto *w = new QWidget;
    auto *box = new QVBoxLayout(w);
    box->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(QStringLiteral("<b>%1</b>").arg(title));
    box->addWidget(label);
    box->addWidget(content, 1);
    return w;
}
} // namespace

MultiplexView::MultiplexView(QWidget *parent) : QWidget(parent)
{
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_summary->setTextFormat(Qt::PlainText);
    m_serviceTable = table({tr("Short Id"), tr("Label"), tr("Service Id"), tr("Kind"), tr("Programme type"), tr("Language"), tr("Coding / application"), tr("CA")});
    m_streamTable = table({tr("Stream"), tr("Part A"), tr("Part B"), tr("Bit rate"), tr("Received in RSCI")});
    m_entityTable = table({tr("Type"), tr("Data entity"), tr("Short Id"), tr("Content"), tr("Last received")});
    m_entityTable->horizontalHeader()->setStretchLastSection(false);
    m_entityTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);

    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(titled(tr("Services (FAC, SDC)"), m_serviceTable));
    splitter->addWidget(titled(tr("MSC streams"), m_streamTable));
    splitter->addWidget(titled(tr("SDC data entities"), m_entityTable));
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 2);
    splitter->setStretchFactor(2, 4);
    splitter->setChildrenCollapsible(false);
    auto *box = new QVBoxLayout(this);
    box->addWidget(m_summary);
    box->addWidget(splitter, 1);
    refresh();
}

void MultiplexView::clear()
{
    m_services.clear();
    m_entities.clear();
    m_fac.reset();
    m_multiplex.reset();
    m_streamBytes.fill(0);
    m_robustness = -1;
    m_frequency.reset();
    m_dirty = true;
}

void MultiplexView::addFrame(const rsci::Frame &f)
{
    // Another station: nothing that was collected applies any more.
    if (f.frequencyHz && m_frequency && *f.frequencyHz != *m_frequency)
        clear();
    if (f.robustness && m_robustness >= 0 && *f.robustness != m_robustness)
        clear();
    if (f.frequencyHz)
        m_frequency = f.frequencyHz;
    if (f.robustness)
        m_robustness = *f.robustness;

    if (f.fac && f.fac->crcOk) {
        m_fac = f.fac;
        for (const rsci::FacService &s : f.fac->services)
            m_services[s.shortId] = {s, f.receivedMs};
    }
    for (auto it = m_services.begin(); it != m_services.end();)
        it = f.receivedMs - it->seenMs > ServiceTimeoutMs ? m_services.erase(it) : std::next(it);
    if (f.multiplex)
        m_multiplex = f.multiplex;
    m_streamBytes = f.streamBytes;
    if (f.sdc && f.sdc->crcOk)
        for (const rsci::SdcEntity &e : f.sdc->entities)
            if (m_entities.contains(e.key()) || m_entities.size() < MaxEntities)
                m_entities[e.key()] = {e, f.receivedMs};
    m_dirty = true;
}

QString MultiplexView::labelOf(int shortId, int type) const
{
    for (const Entity &e : m_entities)
        if (e.info.type == type && e.info.shortId == shortId)
            return e.info.text;
    return {};
}

void MultiplexView::refresh()
{
    if (!m_dirty)
        return;
    m_dirty = false;

    if (m_fac) {
        QString text = tr("%1, reconfiguration index %2, %3 layer").arg(m_fac->servicesText()).arg(m_fac->reconfiguration)
                           .arg(m_fac->enhancement ? tr("enhancement") : tr("base"));
        if (m_multiplex)
            text += tr(", protection level A %1, B %2").arg(m_multiplex->protectionA).arg(m_multiplex->protectionB);
        m_summary->setText(text);
    } else {
        m_summary->setText(tr("No FAC received."));
    }

    m_serviceTable->setRowCount(int(m_services.size()));
    int row = 0;
    for (const Service &s : m_services) {
        const QString coding = labelOf(s.info.shortId, s.info.isData ? 5 : 9);
        setRow(m_serviceTable, row++,
               {QString::number(s.info.shortId), labelOf(s.info.shortId, 1),
                QString::number(s.info.id, 16).toUpper().rightJustified(6, QLatin1Char('0')),
                s.info.isData ? tr("Data") : tr("Audio"), s.info.typeName(), s.info.languageName(), coding,
                s.info.audioCa || s.info.dataCa ? tr("yes") : tr("no")});
    }

    const size_t streams = m_multiplex ? m_multiplex->streams.size() : 0;
    m_streamTable->setRowCount(int(streams));
    for (size_t i = 0; i < streams; ++i) {
        const rsci::StreamInfo &s = m_multiplex->streams[i];
        const double rate = (s.lengthA + s.lengthB) * 8 / rsci::framePeriod(m_robustness) / 1000;
        setRow(m_streamTable, int(i),
               {QString::number(i), s.hierarchical ? tr("hierarchical, level %1").arg(s.hierarchicalProtection) : tr("%1 bytes").arg(s.lengthA),
                tr("%1 bytes").arg(s.lengthB), QStringLiteral("%1 kbit/s").arg(rate, 0, 'f', 2),
                m_streamBytes[i] ? tr("%1 bytes per frame, not decoded").arg(m_streamBytes[i]) : tr("not included")});
    }

    m_entityTable->setRowCount(int(m_entities.size()));
    row = 0;
    for (const Entity &e : m_entities)
        setRow(m_entityTable, row++,
               {QString::number(e.info.type), e.info.name, e.info.shortId < 0 ? QString() : QString::number(e.info.shortId), e.info.text,
                QDateTime::fromMSecsSinceEpoch(e.seenMs).toString(QStringLiteral("HH:mm:ss"))});

    for (QTableWidget *t : {m_serviceTable, m_streamTable, m_entityTable})
        for (int c = 0; c < t->columnCount() - 1; ++c)
            if (t->horizontalHeader()->sectionResizeMode(c) != QHeaderView::Stretch) {
                t->resizeColumnToContents(c); // includes the header
                t->setColumnWidth(c, std::min(t->columnWidth(c) + 8, 320));
            }
}
