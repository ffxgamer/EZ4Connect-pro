#include "infrastructure/coreprocess/zjuconnectprocess.h"

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc > 1)
    {
        // Emit all records in one write, as a buffered VPN core can do.
        std::fputs("VPN client started\nEZ4PRO_TRAFFIC 2048 3072\nready\nEZ4PRO_TRAFFIC 4096 5120\n", stdout);
        return 0;
    }

    QStandardPaths::setTestModeEnabled(true);
    ZjuConnectProcess process;
    QStringList events;
    QObject::connect(&process, &CoreProcess::outputRead, [&](const QString &line) {
        events << line;
    });
    QObject::connect(&process, &CoreProcess::connectionEstablished, [&]() {
        events << "connected";
    });
    QObject::connect(&process, &CoreProcess::trafficTotals, [&](quint64 received, quint64 sent) {
        events << QString("%1/%2").arg(received).arg(sent);
    });
    QObject::connect(&process, &CoreProcess::finished, [&]() {
        events << "finished";
        app.quit();
    });
    ConnectionProfile profile;
    profile.program = QCoreApplication::applicationFilePath();
    profile.endpoint.protocol = "easyconnect";
    QTimer::singleShot(0, &app, [&]() { process.start(profile); });
    QTimer::singleShot(5000, &app, &QCoreApplication::quit);
    app.exec();
    const QStringList expected{"VPN client started", "connected", "2048/3072", "ready", "4096/5120", "finished"};
    if (events == expected) return 0;
    qCritical() << "Unexpected core event order" << events;
    return 1;
}
