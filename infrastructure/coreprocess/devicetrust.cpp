#include "devicetrust.h"

#include <utility>

#include "infrastructure/coreprocess/coreexecutable.h"
#include "infrastructure/storage/applicationpaths.h"

void DeviceTrust::set(
    QObject *parent,
    const QString &protocol,
    const QString &server,
    int port,
    const QString &profileId,
    bool trusted,
    std::function<void(const QString &error)> complete
)
{
    if (protocol != "atrust")
    {
        complete(QStringLiteral("授信设备功能仅支持 aTrust"));
        return;
    }

    QStringList arguments;
    if (!protocol.isEmpty())
    {
        arguments << "-protocol" << protocol;
    }
    if (!server.isEmpty())
    {
        arguments << "-server" << server;
    }
    if (port != 0)
    {
        arguments << "-port" << QString::number(port);
    }
    arguments << "-client-data-file" << ApplicationPaths::clientDataFile(profileId);
    arguments << (trusted ? "-trust-device" : "-untrust-device");

    CoreExecutable::run(parent, CoreExecutable::path(), arguments, 30000,
                        [trusted, complete = std::move(complete)](const CoreExecutable::Result &result) {
        const auto expected = trusted ? "Device trusted successfully" : "Device untrusted successfully";
        if (!result.error.isEmpty()) complete(result.error);
        else if (!result.diagnostics.contains(expected)) complete(QStringLiteral("核心未确认授信状态，请检查登录状态后重试。"));
        else complete({});
    });
}
