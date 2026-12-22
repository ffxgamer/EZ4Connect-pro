#ifndef DEVICETRUST_H
#define DEVICETRUST_H

#include <QString>
#include <functional>

class QObject;

namespace DeviceTrust
{
void set(
    QObject *parent,
    const QString &protocol,
    const QString &server,
    int port,
    const QString &profileId,
    bool trusted,
    std::function<void(const QString &error)> complete
);
}

#endif // DEVICETRUST_H
