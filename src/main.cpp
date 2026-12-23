#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <cstdio>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("rsci-viewer"));
    QApplication::setOrganizationName(QStringLiteral("rsci-viewer"));
    QApplication::setApplicationVersion(QStringLiteral("1.0.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Shows DRM receiver status (RSCI over DCP) received by UDP."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption port({"p", "port"}, "UDP port to listen on.", "port");
    const QCommandLineOption group({"g", "group"}, "Multicast group to join.", "address");
    const QCommandLineOption interfaceAddress({"i", "interface"}, "Local address of the interface to use.", "address");
    parser.addOptions({port, group, interfaceAddress});
    parser.process(app);

    MainWindow::Options options;
    if (parser.isSet(port)) {
        bool ok = false;
        const int value = parser.value(port).toInt(&ok);
        if (!ok || value < 1 || value > 65535) {
            std::fprintf(stderr, "Invalid port: %s\n", qPrintable(parser.value(port)));
            return 1;
        }
        options.port = quint16(value);
    }
    options.group = parser.value(group);
    options.interfaceAddress = parser.value(interfaceAddress);

    MainWindow window(options);
    window.show();
    return app.exec();
}
