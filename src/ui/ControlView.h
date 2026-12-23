#pragma once
#include "rsci/RsciControl.h"
#include "rsci/RsciDecoder.h"

#include <QHash>
#include <QHostAddress>
#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPlainTextEdit;
class QSpinBox;

// Sends RX_CTRL commands to the receiver whose packets are being shown.
class ControlView : public QWidget
{
    Q_OBJECT
public:
    explicit ControlView(QWidget *parent = nullptr);

    void setTarget(const QHostAddress &address); // null: nothing to send to
    void setStale(bool stale); // greys out what the receiver reported
    void setPort(int port);
    int port() const;
    void showFrame(const rsci::Frame &frame);
    void clearReported();
    void log(const QString &text);

signals:
    void sendRequested(const rsci::control::Command &command, const QString &text);

private:
    // One line: tag with its description, inputs, button(s), value that the receiver reports.
    void addRow(const QByteArray &tag, const QString &description, const QList<QWidget *> &inputs,
                const QList<QWidget *> &buttons, const QString &reportedKey);
    void report(const QString &key, const QString &text);

    QGridLayout *m_grid;
    QWidget *m_commands;
    QLabel *m_target;
    QSpinBox *m_port;
    QDoubleSpinBox *m_frequency, *m_bandwidth;
    QComboBox *m_demodulation, *m_rule, *m_service, *m_profile, *m_recording;
    QHash<QString, QLabel *> m_reported;
    QPlainTextEdit *m_log;
    bool m_filled = false; // the inputs have been preset from the receiver's values
};
