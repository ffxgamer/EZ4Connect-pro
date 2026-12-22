#include "infrastructure/coreprocess/coreexecutable.h"

#include <QCoreApplication>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc > 1)
    {
        QThread::msleep(180);
        std::puts("ZJU Connect v1.3.1");
        return 0;
    }

    const auto self = QCoreApplication::applicationFilePath();
    bool responsive = false;
    bool delayed = false;
    bool timedOut = false;
    bool missing = false;
    int completions = 0;
    const auto done = [&]() {
        if (++completions == 3) QTimer::singleShot(50, &app, &QCoreApplication::quit);
    };
    QTimer::singleShot(20, &app, [&]() { responsive = true; });
    QTimer::singleShot(6000, &app, &QCoreApplication::quit);
    CoreExecutable::run(&app, self, {"-version"}, 5000, [&](const CoreExecutable::Result &result) {
        delayed = responsive && result.error.isEmpty() && result.output.trimmed() == "ZJU Connect v1.3.1";
        done();
    });
    CoreExecutable::run(&app, self, {"-version"}, 60, [&](const CoreExecutable::Result &result) {
        timedOut = result.error == QStringLiteral("核心运行超时");
        done();
    });
    CoreExecutable::run(&app, self + ".missing", {}, 5000, [&](const CoreExecutable::Result &result) {
        missing = result.error == QStringLiteral("核心无法启动");
        done();
    });
    app.exec();
    return delayed && timedOut && missing && completions == 3 && app.findChildren<QProcess *>().isEmpty() ? 0 : 1;
}
