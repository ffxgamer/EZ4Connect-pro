#ifndef PLATFORMSYSTEMPROXYBACKEND_H
#define PLATFORMSYSTEMPROXYBACKEND_H

#include "systemproxyfunctions.h"

class PlatformSystemProxyBackend : public SystemProxyBackend
{
public:
    explicit PlatformSystemProxyBackend(PlatformSystemProxy::RunCommand command = PlatformSystemProxy::run);

    std::optional<bool> hasConflict(const SystemProxyConfig &config) override;
    ProxyChangeResult apply(const SystemProxyConfig &config) override;
    ProxyChangeResult clear() override;

private:
    PlatformSystemProxy::RunCommand command;
    QList<PlatformSystemProxy::Target> changed;
};

#endif // PLATFORMSYSTEMPROXYBACKEND_H
