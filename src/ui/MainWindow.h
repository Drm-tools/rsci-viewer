#pragma once
#include "UdpReceiver.h"
#include "rsci/RsciControl.h"

#include <QMainWindow>
#include <QTimer>
#include <optional>

class ControlView;
class CurvePlot;
class HistoryPlot;
class MultiplexView;
class PilotPlot;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class StatusPanel;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    // Values from the command line replace the saved ones.
    struct Options { std::optional<quint16> port; QString group; QString interfaceAddress; };
    explicit MainWindow(const Options &options, QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void buildToolBar();
    QWidget *buildSignalTab();
    QWidget *buildHistoryTab();
    QWidget *buildTagTab();
    void toggleListening();
    void startListening();
    void setListening(bool listening);
    void onFrame(const rsci::Frame &frame);
    void refresh();
    void showFrame();
    void showTags();
    void updateSources();
    void sendCommand(const rsci::control::Command &command, const QString &text);
    void clearAll();
    void log(const QString &text);

    UdpReceiver m_receiver;
    QTimer m_timer;
    rsci::Frame m_frame;
    bool m_haveFrame = false;
    bool m_newFrame = false;
    bool m_frozen = false;
    QString m_endpoint;
    QString m_lastProblem;

    QLineEdit *m_group;
    QComboBox *m_interface, *m_source, *m_window;
    QSpinBox *m_port;
    QAction *m_listen, *m_freeze;
    QLabel *m_state;

    StatusPanel *m_status;
    QTabWidget *m_tabs;
    CurvePlot *m_spectrum, *m_impulse, *m_response;
    PilotPlot *m_pilots;
    HistoryPlot *m_quality, *m_level, *m_delay, *m_doppler, *m_audio;
    std::vector<HistoryPlot *> m_histories;
    MultiplexView *m_multiplex;
    ControlView *m_control;
    quint16 m_controlSeq = 0;
    QTableWidget *m_tagTable;
    QPlainTextEdit *m_tagHex, *m_log;
};
