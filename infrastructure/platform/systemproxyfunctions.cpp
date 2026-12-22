#include "systemproxyfunctions.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonArray>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

#if defined(Q_OS_WINDOWS)
#include <windows.h>
#include <wininet.h>
#include <ras.h>
#include <raserror.h>
#include <vector>
#endif

namespace PlatformSystemProxy
{
std::optional<QString> run(const QString &program, const QStringList &arguments)
{
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit
        || process.exitCode() != 0)
    {
        if (process.state() != QProcess::NotRunning)
        {
            process.kill();
            process.waitForFinished(1000);
        }
        qWarning() << "系统代理命令失败" << program << process.exitCode() << process.error();
        return std::nullopt;
    }
    const QString output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    if (output.contains("** Error:")) return std::nullopt;
    return output;
}

namespace
{
ProxyChangeResult outcome(bool complete, bool changed)
{
    if (complete) return ProxyChangeResult::Success;
    return changed ? ProxyChangeResult::Partial : ProxyChangeResult::Failed;
}

#if defined(Q_OS_WINDOWS)
QList<Target> targets()
{
    QList<Target> connections{{QString(), QString()}}; // Default LAN connection.
    DWORD bytes = 0, count = 0;
    DWORD result = RasEnumEntriesW(nullptr, nullptr, nullptr, &bytes, &count);
    if (result == ERROR_BUFFER_TOO_SMALL)
    {
        std::vector<RASENTRYNAMEW> entries((bytes + sizeof(RASENTRYNAMEW) - 1) / sizeof(RASENTRYNAMEW));
        entries.front().dwSize = sizeof(RASENTRYNAMEW);
        result = RasEnumEntriesW(nullptr, nullptr, entries.data(), &bytes, &count);
        if (result == ERROR_SUCCESS)
        {
            for (DWORD i = 0; i < count; ++i)
                connections.append(Target{QString::fromWCharArray(entries[i].szEntryName), {}});
        }
    }
    if (result != ERROR_SUCCESS)
    {
        qWarning() << "获取网络连接失败" << result;
        return {};
    }
    return connections;
}

std::optional<QStringList> readConnection(const Target &target)
{
    auto name = target.service.toStdWString();
    INTERNET_PER_CONN_OPTIONW options[3]{};
    options[0].dwOption = INTERNET_PER_CONN_FLAGS;
    options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    options[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.pszConnection = name.empty() ? nullptr : name.data();
    list.dwOptionCount = 3;
    list.pOptions = options;
    DWORD size = sizeof(list);
    if (!InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &size))
        return std::nullopt;
    QStringList values{QString::number(options[0].Value.dwValue)};
    for (int i : {1, 2})
    {
        auto *value = options[i].Value.pszValue;
        values << (value ? QString::fromWCharArray(value) : QString());
        if (value) GlobalFree(value);
    }
    return values;
}

bool writeConnection(const Target &target, const QStringList &values)
{
    auto connection = target.service.toStdWString();
    auto server = values.value(1).toStdWString();
    auto bypass = values.value(2).toStdWString();
    INTERNET_PER_CONN_OPTIONW options[3]{};
    options[0].dwOption = INTERNET_PER_CONN_FLAGS;
    options[0].Value.dwValue = values.isEmpty() ? PROXY_TYPE_DIRECT : values.first().toUInt();
    options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    options[1].Value.pszValue = server.data();
    options[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    options[2].Value.pszValue = bypass.data();
    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.pszConnection = connection.empty() ? nullptr : connection.data();
    list.dwOptionCount = values.isEmpty() ? 1 : 3;
    list.pOptions = options;
    if (InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list)))
        return true;
    qWarning() << "写入系统代理失败" << GetLastError();
    return false;
}
#elif defined(Q_OS_MACOS)
const QString networkSetup = QStringLiteral("/usr/sbin/networksetup");

QStringList activeServices(const RunCommand &command)
{
    const auto output = command(networkSetup, {"-listallnetworkservices"});
    if (!output) return {};
    auto lines = output->split('\n', Qt::SkipEmptyParts);
    if (!lines.isEmpty()) lines.removeFirst(); // networksetup prints a heading.
    lines.removeIf([](const QString &line) { return line.startsWith('*'); });
    return lines;
}

const QStringList protocols{"webproxy", "securewebproxy", "socksfirewallproxy"};

int portFor(const QString &protocol, const SystemProxyConfig &config)
{
    return protocol == "socksfirewallproxy" ? config.socksPort : config.httpPort;
}

std::optional<QStringList> readMac(const Target &target, const RunCommand &command)
{
    const auto output = command(networkSetup, {"-get" + target.protocol, target.service});
    if (!output) return std::nullopt;
    if (target.protocol == "proxybypassdomains")
    {
        if (output->startsWith("There aren't any") || output->isEmpty()) return QStringList{"Empty"};
        return output->split('\n', Qt::SkipEmptyParts);
    }
    QString enabled, host, port;
    for (const QString &line : output->split('\n'))
    {
        if (line == "Enabled: Yes") enabled = "on";
        if (line == "Enabled: No") enabled = "off";
        if (line.startsWith("Server: ")) host = line.mid(8);
        if (line.startsWith("Port: ")) port = line.mid(6);
        // networksetup cannot read the previous password. Leave such proxies untouched.
        if (line.startsWith("Authenticated Proxy Enabled: ") && !line.endsWith(": 0")
            && !line.endsWith(": No")) return std::nullopt;
    }
    if (enabled.isEmpty() || (enabled == "on" && (host.isEmpty() || port.toInt() <= 0)))
        return std::nullopt;
    return QStringList{enabled, host, port};
}

bool restoreMac(Target &target, const RunCommand &command)
{
    const auto set = "-set" + target.protocol;
    if (target.previous.isEmpty())
        return command(networkSetup, {set + "state", target.service, "off"}).has_value();
    const auto current = readMac(target, command);
    if (!current) return false;
    // Do not overwrite another proxy client or a manual change made during this session.
    if (*current != target.installed) return true;
    if (target.protocol == "proxybypassdomains")
        return command(networkSetup, QStringList{set, target.service} + target.previous).has_value();
    if (!target.previous[1].isEmpty() && target.previous[2].toInt() > 0)
    {
        if (!command(networkSetup, {set, target.service, target.previous[1], target.previous[2]}))
            return false;
        target.installed = {"on", target.previous[1], target.previous[2]};
    }
    return command(networkSetup, {set + "state", target.service, target.previous[0]}).has_value();
}
#elif defined(Q_OS_LINUX)
bool isKde()
{
    const QString desktop = qEnvironmentVariable("XDG_SESSION_DESKTOP");
    return desktop == "KDE" || desktop == "plasma";
}

std::optional<QString> kdeSetting(const RunCommand &command, const QString &key, std::optional<QString> value = std::nullopt)
{
    const QString program = (value ? "kwriteconfig" : "kreadconfig")
        + qEnvironmentVariable("KDE_SESSION_VERSION");
    const auto root = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    QStringList args{"--file", root + "/kioslaverc", "--group", "Proxy Settings", "--key", key};
    if (value) args << *value;
    return command(program, args);
}

bool reloadKde(const RunCommand &command)
{
    return command("dbus-send", {"--type=signal", "/KIO/Scheduler",
        "org.kde.KIO.Scheduler.reparseSlaveConfiguration", "string:''"}).has_value();
}

const QString schema = QStringLiteral("org.gnome.system.proxy");

std::optional<QString> linuxSetting(const RunCommand &command, const Target &target,
                                    std::optional<QString> value = std::nullopt)
{
    if (target.service == "KDE") return kdeSetting(command, target.protocol, value);
    QStringList args{value ? "set" : "get", target.service, target.protocol};
    if (value) args.append(*value);
    return command("gsettings", args);
}

bool changeLinux(const RunCommand &command, QList<Target> &changed, Target target, const QString &value)
{
    auto previous = linuxSetting(command, target);
    if (!previous) return false;
    if (!linuxSetting(command, target, value)) return false;
    target.previous = {*previous};
    // gsettings normalizes strings and arrays. Compare only canonical values.
    const auto actual = linuxSetting(command, target);
    target.installed = {actual.value_or(value)};
    changed << target;
    return actual.has_value();
}
#endif
}

std::optional<bool> isSet(const SystemProxyConfig &config, const RunCommand &command)
{
#if defined(Q_OS_WINDOWS)
    QSettings proxy(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Internet Settings)",
                    QSettings::NativeFormat);
    const bool enabled = proxy.value("ProxyEnable", 0).toInt() == 1;
    const QString server = proxy.value("ProxyServer").toString();
    if (proxy.status() != QSettings::NoError) return std::nullopt;
    return enabled && server != "127.0.0.1:" + QString::number(config.httpPort);
#elif defined(Q_OS_MACOS)
    const auto services = activeServices(command);
    if (services.isEmpty()) return std::nullopt;
    for (const auto &service : services)
    {
        for (const auto &protocol : protocols)
        {
            const auto output = command(networkSetup, {"-get" + protocol, service});
            if (!output) return std::nullopt;
            const auto lines = output->split('\n');
            if (lines.contains("Enabled: No")) continue;
            if (!lines.contains("Enabled: Yes")) return std::nullopt;
            if (!lines.contains("Server: 127.0.0.1")
                || !lines.contains("Port: " + QString::number(portFor(protocol, config))))
                return true;
        }
    }
    return false;
#elif defined(Q_OS_LINUX)
    if (isKde())
    {
        auto mode = kdeSetting(command, "ProxyType");
        if (!mode) return std::nullopt;
        if (*mode != "1") return false;
        auto http = kdeSetting(command, "httpProxy");
        if (!http) return std::nullopt;
        return *http != "http://127.0.0.1 " + QString::number(config.httpPort);
    }
    const auto mode = command("gsettings", {"get", schema, "mode"});
    if (!mode) return std::nullopt;
    if (!mode->contains("manual")) return false;
    const auto host = command("gsettings", {"get", schema + ".http", "host"});
    const auto port = command("gsettings", {"get", schema + ".http", "port"});
    if (!host || !port) return std::nullopt;
    return *host != "'127.0.0.1'" || *port != QString::number(config.httpPort);
#endif
}

ProxyChangeResult set(const SystemProxyConfig &config, QList<Target> &changed, const RunCommand &command)
{
    if (!changed.isEmpty()) return ProxyChangeResult::Failed;
#if defined(Q_OS_WINDOWS)
    const auto connections = targets();
    if (connections.isEmpty()) return ProxyChangeResult::Failed;
    for (auto target : connections)
    {
        auto previous = readConnection(target);
        if (!previous) continue;
        target.previous = *previous;
        target.installed = {QString::number(PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY),
                            "127.0.0.1:" + QString::number(config.httpPort), config.bypass};
        if (writeConnection(target, target.installed)) changed.append(target);
    }
    return outcome(changed.size() == connections.size(), !changed.isEmpty());
#elif defined(Q_OS_MACOS)
    const auto services = activeServices(command);
    if (services.isEmpty()) return ProxyChangeResult::Failed;
    bool complete = true;
    QStringList domains = config.bypass.split(';', Qt::SkipEmptyParts);
    if (domains.isEmpty()) domains << "Empty";
    for (const auto &service : services)
    {
        Target bypass{service, "proxybypassdomains"};
        const auto previousBypass = readMac(bypass, command);
        if (!previousBypass) { complete = false; continue; }
        bool wroteService = false;
        for (const auto &protocol : protocols)
        {
            Target target{service, protocol};
            auto previous = readMac(target, command);
            const auto port = QString::number(portFor(protocol, config));
            const auto option = "-set" + protocol;
            if (!previous || !command(networkSetup, {option, service, "127.0.0.1", port}))
            {
                complete = false;
                continue;
            }
            target.previous = *previous;
            target.installed = {"on", "127.0.0.1", port};
            if (!command(networkSetup, {option + "state", service, "on"}))
            {
                complete = false;
                if (auto current = readMac(target, command); current && current->mid(1) == target.installed.mid(1))
                    target.installed = *current;
            }
            changed.append(target);
            wroteService = true;
        }
        if (wroteService && *previousBypass != domains)
        {
            if (command(networkSetup, QStringList{"-setproxybypassdomains", service} + domains))
            {
                bypass.previous = *previousBypass;
                bypass.installed = domains;
                changed.append(bypass);
            }
            else complete = false;
        }
    }
    return outcome(complete, !changed.isEmpty());
#elif defined(Q_OS_LINUX)
    const bool kde = isKde();
    for (const auto &protocol : QStringList{"http", "ftp", "https", "socks"})
    {
        const bool socks = protocol == "socks";
        const QString port = QString::number(socks ? config.socksPort : config.httpPort);
        if (kde)
        {
            const QString address = (socks ? "socks://" : "http://") + QString("127.0.0.1 ") + port;
            if (!changeLinux(command, changed, {"KDE", protocol + "Proxy"}, address))
                return outcome(false, !changed.isEmpty());
        }
        else
        {
            const QString key = schema + "." + protocol;
            if (!changeLinux(command, changed, {key, "host"}, "127.0.0.1")
                || !changeLinux(command, changed, {key, "port"}, port))
                return outcome(false, !changed.isEmpty());
        }
    }
    if (kde)
    {
        if (!changeLinux(command, changed, {"KDE", "NoProxyFor"}, config.bypass)
            || !changeLinux(command, changed, {"KDE", "ProxyType"}, "1") || !reloadKde(command))
            return ProxyChangeResult::Partial;
    }
    else
    {
        const QString ignore = QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(
            config.bypass.split(';', Qt::SkipEmptyParts))).toJson(QJsonDocument::Compact));
        if (!changeLinux(command, changed, {schema, "ignore-hosts"}, ignore)
            || !changeLinux(command, changed, {schema, "mode"}, "manual"))
            return ProxyChangeResult::Partial;
    }
    return ProxyChangeResult::Success;
#endif
}

ProxyChangeResult clear(QList<Target> &changed, const RunCommand &command)
{
#if defined(Q_OS_WINDOWS) || defined(Q_OS_MACOS)
    // With no owned changes, this is the explicit "clear system proxy" menu command.
    const bool external = changed.isEmpty();
    if (external)
    {
#if defined(Q_OS_WINDOWS)
        changed = targets();
#else
        for (const auto &service : activeServices(command))
            for (const auto &protocol : protocols)
                changed.append(Target{service, protocol});
#endif
    }
    if (changed.isEmpty()) return ProxyChangeResult::Failed;
    const auto before = changed.size();
    auto restore = [&](Target &target)
    {
#if defined(Q_OS_WINDOWS)
        if (target.previous.isEmpty()) return writeConnection(target, {});
        const auto current = readConnection(target);
        if (!current) return false;
        return *current != target.installed || writeConnection(target, target.previous);
#else
        return restoreMac(target, command);
#endif
    };
    for (auto it = changed.begin(); it != changed.end(); )
    {
        if (restore(*it)) it = changed.erase(it);
        else ++it;
    }
    const auto result = outcome(changed.isEmpty(), changed.size() != before);
    if (external && result == ProxyChangeResult::Failed) changed.clear();
    return result;
#elif defined(Q_OS_LINUX)
    if (!changed.isEmpty())
    {
        const auto before = changed.size();
        const bool kde = changed.first().service == "KDE";
        changed.removeIf([&](const Target &target) {
            if (target.protocol == "reload") return false;
            const auto current = linuxSetting(command, target);
            if (!current) return false;
            return *current != target.installed.first()
                || linuxSetting(command, target, target.previous.first()).has_value();
        });
        if (kde)
        {
            if (reloadKde(command))
                changed.removeIf([](const Target &target) { return target.protocol == "reload"; });
            else if (changed.isEmpty())
                changed.append(Target{"KDE", "reload"});
        }
        return outcome(changed.isEmpty(), changed.size() != before);
    }
    if (isKde())
    {
        if (!kdeSetting(command, "ProxyType", QStringLiteral("0"))) return ProxyChangeResult::Failed;
        return outcome(reloadKde(command), true);
    }
    return outcome(command("gsettings", {"set", schema, "mode", "none"}).has_value(), false);
#endif
}
}
