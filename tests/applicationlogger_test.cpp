#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QTemporaryDir>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QThread>

#include "application/applicationlogger.h"
#include "infrastructure/coreprocess/corecommandbuilder.h"
#include "infrastructure/logging/applicationlogfile.h"

Q_LOGGING_CATEGORY(backgroundLog, "logger.background")

namespace
{
bool redactsSessionSecrets()
{
    QStringList entries;
    ApplicationLogger logger;
    QObject::connect(&logger, &ApplicationLogger::entryAdded,
                     [&entries](const QString &entry) { entries.append(entry); });
    logger.appendCoreOutput("TWFID: abc123\nServer session ID: def456\nToken: xyz789\nTWFID has been authorized");
    if (entries.size() != 1 || entries.first().contains("abc123")
        || entries.first().contains("def456") || entries.first().contains("xyz789")
        || !entries.first().contains("TWFID has been authorized")) return false;
    return entries.first().count(QStringLiteral("[已隐藏]")) == 3;
}

bool protectsSharedAndPersistedLogs()
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    const auto path = directory.filePath("session.log");
    QStringList entries;
    {
        ApplicationLogFile file(path);
        ApplicationLogger logger;
        QObject::connect(&logger, &ApplicationLogger::entryAdded, &file, &ApplicationLogFile::appendEntry);
        QObject::connect(&logger, &ApplicationLogger::entryAdded,
                         [&](const QString &entry) { entries << entry; });
        ConnectionProfile profile;
        profile.endpoint.protocol = "easyconnect";
        profile.proxy.dialDirectProxy = "https://user:private-pass@example.invalid";
        profile.extraArguments = "-password private-extra";
        qInfo().noquote() << "VPN 启动！参数：" + CoreCommandBuilder::build(profile).loggableCommandLine();
        qWarning().noquote() << "callback https://example.invalid/login?ticket=private-ticket";
        logger.appendCoreOutput("proxy socks5://user:private-socks@example.invalid:1080\n"
                                "CSRF Code: 123456789\nsvpn_req_randcode=private-random\n"
                                "ss://private-ss\nToken=private-token\npassword: \"private-pass private-suffix\"");
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString persisted = QString::fromUtf8(file.readAll());
    const QString shared = entries.join('\n');
    return entries.size() == 3 && shared.contains("easyconnect") && shared.contains("[CORE]")
        && shared.contains("CSRF Code: [已隐藏]") && shared.contains("svpn_req_randcode=[已隐藏]")
        && !shared.contains("123456789") && !persisted.contains("123456789")
        && persisted.contains(shared) && !shared.contains("private-") && !persisted.contains("private-");
}

bool publishesQtAndCoreEntries()
{
    QStringList entries;
    {
        ApplicationLogger logger;
        QObject::connect(&logger, &ApplicationLogger::entryAdded,
                         [&entries](const QString &entry) { entries.append(entry); });

        qInfo().noquote() << "application event";
        QThread *loggingThread = QThread::create(
            []() { qCWarning(backgroundLog).noquote() << "background warning"; }
        );
        loggingThread->start();
        loggingThread->wait();
        delete loggingThread;
        QCoreApplication::processEvents();

        logger.appendCoreOutput("standard output\ncontinued standard output");
        logger.appendCoreOutput("error output");
    }

    const QString timestampPattern = R"(\d{4}/\d{2}/\d{2} \d{2}:\d{2}:\d{2})";
    const bool entriesArePublished = entries.size() == 4
        && QRegularExpression(
               "^\\[INFO\\] " + timestampPattern + " application event$"
           ).match(entries.at(0)).hasMatch()
        && QRegularExpression(
               "^\\[WARNING\\] " + timestampPattern + " background warning$"
           ).match(entries.at(1)).hasMatch()
        && entries.at(2) == "[CORE] standard output\n[CORE] continued standard output"
        && entries.at(3) == "[CORE] error output";

    if (!entriesArePublished)
    {
        qCritical() << "publishesQtAndCoreEntries failed";
        return false;
    }
    return true;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("LoggerTest");
    QCoreApplication::setApplicationVersion("1.0");
    return publishesQtAndCoreEntries() && redactsSessionSecrets() && protectsSharedAndPersistedLogs() ? 0 : 1;
}
