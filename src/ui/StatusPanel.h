#pragma once
#include "dcp/DcpDecoder.h"
#include "rsci/RsciDecoder.h"

#include <QHash>
#include <QWidget>

class QFormLayout;
class QLabel;

// The current values as text, always visible beside the charts.
class StatusPanel : public QWidget
{
    Q_OBJECT
public:
    explicit StatusPanel(QWidget *parent = nullptr);
    void showFrame(const rsci::Frame &frame);
    void showStats(const dcp::DcpStats &stats);
    void setStale(bool stale);
    void clear();

private:
    QFormLayout *addGroup(const QString &title);
    void addRow(QFormLayout *form, const QString &key, const QString &label);
    void set(const QString &key, const QString &text);
    void setIndicator(const QString &key, std::optional<int> error);

    QHash<QString, QLabel *> m_values;
    std::array<quint64, 4> m_berErrors{}, m_berBits{};
};
