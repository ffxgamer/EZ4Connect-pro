#include "networkmonitor.h"

#include <QDateTime>
#include <QNetworkInformation>
#include <QNetworkInterface>
#include <QTimer>

#include "application/connectionsession.h"

namespace
{
QStringList physicalAddresses()
{
    QStringList addresses;
    for (const auto &device : QNetworkInterface::allInterfaces())
    {
        if (!device.flags().testFlag(QNetworkInterface::IsRunning)
            || (device.type() != QNetworkInterface::Wifi && device.type() != QNetworkInterface::Ethernet))
            continue;
        for (const auto &entry : device.addressEntries())
        {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.ip().isLinkLocal())
                addresses << device.name() + "/" + entry.ip().toString();
        }
    }
    addresses.sort();
    return addresses;
}
}

NetworkMonitor::NetworkMonitor(ConnectionSession *session) : QObject(session)
{
    QNetworkInformation::loadDefaultBackend();
    auto *network = QNetworkInformation::instance();
    auto *settled = new QTimer(this);
    settled->setSingleShot(true);
    settled->setInterval(2500);
    addresses = physicalAddresses();
    connect(settled, &QTimer::timeout, this, [this, session]() {
        // The next watchdog tick should not repeat the same medium/address change.
        addresses = physicalAddresses();
        session->setNetworkAvailable(true);
    });
    const auto schedule = [session, network, settled]() {
        session->setNetworkAvailable(false);
        settled->stop();
        if (!network || network->reachability() != QNetworkInformation::Reachability::Disconnected)
            settled->start();
    };
    if (network)
    {
        if (network->reachability() == QNetworkInformation::Reachability::Disconnected)
            session->setNetworkAvailable(false);
        connect(network, &QNetworkInformation::reachabilityChanged, this, [schedule,
                offline = network->reachability() == QNetworkInformation::Reachability::Disconnected]
                (QNetworkInformation::Reachability reachability) mutable {
            const bool disconnected = reachability == QNetworkInformation::Reachability::Disconnected;
            if (offline != disconnected) schedule();
            offline = disconnected;
        });
        connect(network, &QNetworkInformation::transportMediumChanged, this, schedule);
    }
    auto *watchdog = new QTimer(this);
    connect(watchdog, &QTimer::timeout, this, [this, session, schedule,
            last = QDateTime::currentMSecsSinceEpoch()]() mutable {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool resumed = now - last > 20000;
        last = now;
        const auto current = physicalAddresses();
        if (session->isActive() && (resumed || current != addresses)) schedule();
        addresses = current;
    });
    watchdog->start(5000);
}
