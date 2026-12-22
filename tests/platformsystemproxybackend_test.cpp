#include <QCoreApplication>
#include <QMap>

#include "infrastructure/platform/platformsystemproxybackend.h"

#ifdef Q_OS_WINDOWS
#error This test requires a command-based proxy backend.
#endif

namespace
{
const SystemProxyConfig config{11081, 11080, "localhost;*.example"};

bool rejectsUnavailableCommands()
{
    PlatformSystemProxyBackend backend([](const QString &, const QStringList &) -> std::optional<QString>
    {
        return std::nullopt;
    });
    return !backend.hasConflict(config).has_value()
        && backend.apply(config) == ProxyChangeResult::Failed
        && backend.clear() == ProxyChangeResult::Failed;
}

#if defined(Q_OS_MACOS)
bool checksPortsExactly()
{
    const int port = config.httpPort;
    PlatformSystemProxyBackend backend([&](const QString &, const QStringList &args) -> std::optional<QString>
    {
        if (args.first() == "-listallnetworkservices") return "Heading\nWi-Fi";
        if (args.first() == "-getwebproxy")
            return QString("Enabled: Yes\nServer: 127.0.0.1\nPort: %1").arg(port);
        return "Enabled: No";
    });
    if (backend.hasConflict(config) != false) return false;
    const SystemProxyConfig shortPort{1108, 11080, {}};
    return backend.hasConflict(shortPort) == true;
}

bool cleansOnlyModifiedServices()
{
    QList<QStringList> cleared;
    bool failOnce = true;
    QStringList bypass{"old.example"};
    QMap<QString, QStringList> entries{
        {"webproxy", {"Yes", "office", "8123"}},
        {"securewebproxy", {"No", "", "0"}},
        {"socksfirewallproxy", {"No", "", "0"}}
    };
    PlatformSystemProxyBackend backend([&](const QString &, const QStringList &args) -> std::optional<QString>
    {
        if (args.first() == "-listallnetworkservices") return "Heading\nWi-Fi\n*Disabled\nUSB";
        if (args.at(1) != "Wi-Fi") return std::nullopt;
        if (args.first() == "-getproxybypassdomains") return bypass.join('\n');
        if (args.first() == "-setproxybypassdomains") { bypass = args.mid(2); return QString(); }
        const QString key = args.first().mid(4);
        if (args.first().startsWith("-get"))
        {
            const auto values = entries.value(key);
            return QString("Enabled: %1\nServer: %2\nPort: %3").arg(values[0], values[1], values[2]);
        }
        if (key.endsWith("state"))
        {
            if (args.last() == "off")
            {
                cleared << args;
                if (failOnce) { failOnce = false; return std::nullopt; }
            }
            entries[key.chopped(5)][0] = args.last() == "on" ? "Yes" : "No";
        }
        else entries[key] = {"Yes", args[2], args[3]};
        return QString();
    });
    if (backend.apply(config) != ProxyChangeResult::Partial
        || bypass != QStringList{"localhost", "*.example"}) return false;
    entries["socksfirewallproxy"] = {"Yes", "external", "9000"};
    if (backend.clear() != ProxyChangeResult::Partial
        || entries["webproxy"] != QStringList{"Yes", "office", "8123"}
        || entries["socksfirewallproxy"][1] != "external"
        || bypass != QStringList{"old.example"} || cleared.size() != 1) return false;
    return backend.clear() == ProxyChangeResult::Success
        && entries["securewebproxy"][0] == "No" && cleared.size() == 2;
}
#elif defined(Q_OS_LINUX)
bool appliesModeLast()
{
    for (bool kde : {false, true})
    {
        qputenv("XDG_SESSION_DESKTOP", kde ? "plasma" : "gnome");
        QMap<QString, QString> values;
        QString last;
        const QString mode = kde ? "ProxyType" : "org.gnome.system.proxy/mode";
        const QString http = kde ? "httpProxy" : "org.gnome.system.proxy.http/host";
        const QString https = kde ? "httpsProxy" : "org.gnome.system.proxy.https/host";
        values[mode] = "old-mode";
        values[http] = "office";
        PlatformSystemProxyBackend backend([&](const QString &program, const QStringList &args) -> std::optional<QString>
        {
            if (program == "dbus-send") return QString();
            QString key = kde ? args.at(5) : args.at(1) + "/" + args.at(2);
            if (program.startsWith("kreadconfig") || args.first() == "get") return values[key];
            last = key;
            values[key] = args.last();
            return QString();
        });
        if (backend.apply(config) != ProxyChangeResult::Success || last != mode) return false;
        values[https] = "external";
        if (backend.clear() != ProxyChangeResult::Success || values[http] != "office"
            || values[mode] != "old-mode" || values[https] != "external") return false;
    }
    return true;
}
#endif
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (!rejectsUnavailableCommands()) return 1;
#if defined(Q_OS_MACOS)
    if (!checksPortsExactly() || !cleansOnlyModifiedServices()) return 1;
#elif defined(Q_OS_LINUX)
    if (!appliesModeLast()) return 1;
#endif
    return 0;
}
