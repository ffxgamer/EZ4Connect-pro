#ifndef SYSTEMPROXYFUNCTIONS_H
#define SYSTEMPROXYFUNCTIONS_H

#include <functional>
#include <QStringList>

#include "application/systemproxybackend.h"

namespace PlatformSystemProxy
{
using RunCommand = std::function<std::optional<QString>(const QString &, const QStringList &)>;
std::optional<QString> run(const QString &program, const QStringList &arguments);

struct Target
{
    QString service;
    QString protocol;
    QStringList previous;
    QStringList installed;
};

std::optional<bool> isSet(const SystemProxyConfig &config, const RunCommand &command);
ProxyChangeResult set(const SystemProxyConfig &config, QList<Target> &changed, const RunCommand &command);
ProxyChangeResult clear(QList<Target> &changed, const RunCommand &command);
}

#endif // SYSTEMPROXYFUNCTIONS_H
