#ifndef SYSTEMPROXYBACKEND_H
#define SYSTEMPROXYBACKEND_H

#include <QString>
#include <optional>

// Partial writes need cleanup even though the requested state was not reached.
enum class ProxyChangeResult { Failed, Partial, Success };

struct SystemProxyConfig
{
    int httpPort = 0;
    int socksPort = 0;
    QString bypass;
};

class SystemProxyBackend
{
public:
    virtual ~SystemProxyBackend() = default;

    // An unavailable read must never be interpreted as permission to overwrite.
    virtual std::optional<bool> hasConflict(const SystemProxyConfig &config) = 0;
    virtual ProxyChangeResult apply(const SystemProxyConfig &config) = 0;
    virtual ProxyChangeResult clear() = 0;
};

#endif // SYSTEMPROXYBACKEND_H
