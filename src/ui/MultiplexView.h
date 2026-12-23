#pragma once
#include "rsci/RsciDecoder.h"

#include <QHash>
#include <QMap>
#include <QWidget>

class QLabel;
class QTableWidget;

// FAC and SDC contents. They are spread over many frames, so this collects them.
class MultiplexView : public QWidget
{
    Q_OBJECT
public:
    explicit MultiplexView(QWidget *parent = nullptr);
    void addFrame(const rsci::Frame &frame);
    void refresh();
    void clear();

private:
    struct Service { rsci::FacService info; qint64 seenMs = 0; };
    struct Entity { rsci::SdcEntity info; qint64 seenMs = 0; };

    QString labelOf(int shortId, int type) const;

    QMap<int, Service> m_services;
    QMap<QString, Entity> m_entities;
    std::optional<rsci::Fac> m_fac;
    std::optional<rsci::Multiplex> m_multiplex;
    std::array<int, 4> m_streamBytes{};
    int m_robustness = -1;
    std::optional<quint32> m_frequency;
    bool m_dirty = true;

    QLabel *m_summary;
    QTableWidget *m_serviceTable, *m_streamTable, *m_entityTable;
};
