#include "coreexecutable.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QSysInfo>

#include <QTimer>
#include <utility>

QString CoreExecutable::path()
{
    const QString fileName =
        QSysInfo::productType() == "windows" ? "zju-connect.exe" : "zju-connect";
    const QString bundledPath = QCoreApplication::applicationDirPath() + "/" + fileName;
    return QFileInfo::exists(bundledPath) ? bundledPath : fileName;
}

void CoreExecutable::run(QObject *owner, const QString &program, const QStringList &arguments,
                         int timeoutMs, Completion complete)
{
    auto *process = new QProcess(owner);
    auto *timer = new QTimer(process);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, process, &QProcess::kill);

    // A failed start has no finished signal. All other exits use finished, including kill().
    const auto finish = [process, timer, complete = std::move(complete)](const QString &error) {
        timer->stop();
        process->deleteLater();
        complete({process->readAllStandardOutput(), process->readAllStandardError(), error});
    };
    QObject::connect(process, &QProcess::errorOccurred, owner, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(QStringLiteral("核心无法启动"));
    });
    QObject::connect(process, &QProcess::finished, owner, [timer, finish](int code, QProcess::ExitStatus status) {
        if (!timer->isActive()) finish(QStringLiteral("核心运行超时"));
        else if (status != QProcess::NormalExit || code != 0) finish(QStringLiteral("核心异常退出"));
        else finish({});
    });
    timer->start(timeoutMs);
    process->start(program, arguments);
}
