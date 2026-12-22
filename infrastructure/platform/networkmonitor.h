#pragma once

#include <QObject>
#include <QStringList>

class ConnectionSession;

// Watches the physical network only. Creating a VPN tunnel must not trigger a restart.
class NetworkMonitor : public QObject
{
public:
    explicit NetworkMonitor(ConnectionSession *session);

private:
    QStringList addresses;
};
