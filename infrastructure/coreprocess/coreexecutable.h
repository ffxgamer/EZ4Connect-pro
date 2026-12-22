#pragma once

#include <QStringList>
#include <functional>

class QObject;

namespace CoreExecutable
{
QString path();

struct Result
{
    QByteArray output;
    QByteArray diagnostics;
    QString error;
};

using Completion = std::function<void(Result)>;
void run(QObject *owner, const QString &program, const QStringList &arguments,
         int timeoutMs, Completion complete);
}
