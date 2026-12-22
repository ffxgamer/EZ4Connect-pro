#include "platformsystemproxybackend.h"

#include <utility>

PlatformSystemProxyBackend::PlatformSystemProxyBackend(PlatformSystemProxy::RunCommand command)
    : command(std::move(command))
{
}

std::optional<bool> PlatformSystemProxyBackend::hasConflict(const SystemProxyConfig &config)
{
    return PlatformSystemProxy::isSet(config, command);
}

ProxyChangeResult PlatformSystemProxyBackend::apply(const SystemProxyConfig &config)
{
    return PlatformSystemProxy::set(config, changed, command);
}

ProxyChangeResult PlatformSystemProxyBackend::clear()
{
    return PlatformSystemProxy::clear(changed, command);
}
