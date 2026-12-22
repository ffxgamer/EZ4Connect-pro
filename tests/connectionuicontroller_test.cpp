#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>

#include "application/applicationlogger.h"
#include "application/connectionsession.h"
#include "application/systemproxysession.h"
#include "presentation/coordinators/authdialogcoordinator.h"
#include "presentation/coordinators/connectionuicontroller.h"
#include "presentation/dialogs/graphcaptchawindow/graphcaptchawindow.h"

namespace
{
class FakeCoreProcess : public CoreProcess
{
public:
    int startCalls = 0;
    int stopCalls = 0;
    ConnectionProfile lastProfile;
    bool establishImmediately = true;

    void start(const ConnectionProfile &profile) override
    {
        ++startCalls;
        lastProfile = profile;
        emit started();
        if (establishImmediately) emit connectionEstablished();
    }
    void stop() override { ++stopCalls; }
    void writeInput(const QByteArray &) override {}
    void finish() { emit finished(); }
};

class FakeProxyBackend : public SystemProxyBackend
{
public:
    std::atomic<int> applyCalls{0};
    std::atomic<int> appliedHttpPort{0};
    std::atomic<int> clearCalls{0};

    std::optional<bool> conflict = false;
    ProxyChangeResult clearResult = ProxyChangeResult::Success;
    std::optional<bool> hasConflict(const SystemProxyConfig &) override { return conflict; }
    ProxyChangeResult apply(const SystemProxyConfig &config) override
    {
        ++applyCalls;
        appliedHttpPort = config.httpPort;
        return ProxyChangeResult::Success;
    }
    ProxyChangeResult clear() override
    {
        ++clearCalls;
        return clearResult;
    }
};

bool waitFor(const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 5000)
    {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    return condition();
}

void configure(QSettings &settings, const QString &server, int httpPort)
{
    settings.setValue("ZJUConnect/Protocol", "easyconnect");
    settings.setValue("ZJUConnect/EasyConnectAuthType", "password");
    settings.setValue("ZJUConnect/ServerAddress", server);
    settings.setValue("ZJUConnect/ServerPort", 443);
    settings.setValue("ZJUConnect/HTTPPort", httpPort);
    settings.setValue("Credential/Username", "alice");
    settings.setValue("Credential/Password", QByteArray("secret").toBase64());
    settings.sync();
}

bool selectionKeepsConnectionUntilConnect(bool failCleanup)
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    QSettings first(directory.filePath("first.ini"), QSettings::IniFormat);
    QSettings second(directory.filePath("second.ini"), QSettings::IniFormat);
    configure(first, "first.example", 11081);
    configure(second, "second.example", 22081);
    second.setValue("ZJUConnect/Protocol", "atrust");
    second.setValue("ZJUConnect/AuthType", "psw");
    second.sync();
    QSettings *selected = &first;
    QString selectedId = "first";

    QWidget window;
    QPushButton connectButton;
    QPushButton proxyButton;
    QAction trayAction(&window);
    auto *core = new FakeCoreProcess;
    ConnectionSession session(core);
    auto backend = std::make_unique<FakeProxyBackend>();
    auto *proxyBackend = backend.get();
    SystemProxySession proxy(std::move(backend));
    AuthDialogCoordinator auth(&window, selected);
    ApplicationLogger logger;
    ConnectionUiController controller(
        &window, &connectButton, &proxyButton, &trayAction, &session, &proxy,
        &auth, &logger, [&]() { return selected; }, [&]() { return selectedId; },
        [](const QString &, const QString &, QSystemTrayIcon::MessageIcon) {}
    );
    QObject::connect(&session, &ConnectionSession::finished, &proxy, &SystemProxySession::clearAfterDisconnect);

    connectButton.click();
    if (core->startCalls != 1 || core->lastProfile.endpoint.server != "first.example"
        || connectButton.text() != "断开服务器") return false;

    selected = &second;
    selectedId = "second";
    controller.profileSelectionChanged();
    if (core->stopCalls != 0 || session.state() != ConnectionState::Running
        || connectButton.text() != "连接服务器"
        || controller.connectedProfileName() != "first"
        || controller.connectedProfileId() != "first"
        || controller.connectedConfigPath() != first.fileName()) return false;

    auth.requestGraphCaptcha(QString());
    auto *captcha = window.findChild<GraphCaptchaWindow *>();
    auto *captchaInput = captcha ? captcha->findChild<QLineEdit *>("codeEdit") : nullptr;
    if (!captchaInput || captchaInput->isHidden()) return false;
    delete captcha;

    selected = &first;
    selectedId = "first";
    controller.profileSelectionChanged();
    if (core->stopCalls != 0 || connectButton.text() != "断开服务器") return false;
    selected = &second;
    selectedId = "second";
    controller.profileSelectionChanged();

    proxyBackend->conflict = std::nullopt;
    proxyButton.click();
    if (!waitFor([&]() { return !proxy.isBusy(); }) || proxyBackend->applyCalls != 0) return false;
    proxyBackend->conflict = false;
    proxyButton.click();
    if (!waitFor([&]() { return proxy.isEnabled(); })
        || proxyBackend->appliedHttpPort != 11081) return false;

    if (failCleanup) proxyBackend->clearResult = ProxyChangeResult::Failed;
    connectButton.click();
    if (core->stopCalls != 1 || core->startCalls != 1) return false;
    core->finish();
    if (failCleanup)
    {
        if (!waitFor([&]() { return !proxy.isBusy() && connectButton.isEnabled(); })
            || proxyBackend->clearCalls != 1 || !proxy.requiresCleanup() || proxy.isEnabled()
            || proxyButton.isHidden() || core->startCalls != 1) return false;

        proxyBackend->clearResult = ProxyChangeResult::Success;
        proxyButton.click();
        if (!waitFor([&]() { return !proxy.isBusy(); }) || proxy.requiresCleanup()) return false;
        connectButton.click();
    }
    if (!waitFor([&]() { return core->startCalls == 2; })
        || core->lastProfile.endpoint.server != "second.example"
        || proxyBackend->clearCalls != (failCleanup ? 2 : 1) || proxy.isEnabled()
        || connectButton.text() != "断开服务器") return false;

    connectButton.click();
    if (core->stopCalls != 2) return false;
    core->finish();
    return !session.isActive() && connectButton.text() == "连接服务器";
}

bool restoresProxyStateAfterUpdate()
{
    QTemporaryDir directory;
    if (!directory.isValid()) return false;
    QSettings settings(directory.filePath("vpn.ini"), QSettings::IniFormat);
    configure(settings, "vpn.example", 11081);
    settings.setValue("Common/AutoSetProxy", true);
    QWidget window;
    QPushButton connectButton;
    QPushButton proxyButton;
    QAction trayAction(&window);
    auto *core = new FakeCoreProcess;
    ConnectionSession session(core);
    auto backend = std::make_unique<FakeProxyBackend>();
    auto *proxyBackend = backend.get();
    SystemProxySession proxy(std::move(backend));
    AuthDialogCoordinator auth(&window, &settings);
    ApplicationLogger logger;
    ConnectionUiController controller(
        &window, &connectButton, &proxyButton, &trayAction, &session, &proxy,
        &auth, &logger, [&]() { return &settings; }, []() { return QStringLiteral("vpn"); },
        [](const QString &, const QString &, QSystemTrayIcon::MessageIcon) {}
    );

    core->establishImmediately = false;
    connectButton.click();
    proxyButton.click();
    if (session.state() != ConnectionState::Starting || proxy.isBusy() || proxy.isEnabled())
    {
        qCritical() << "proxy must not start before authentication";
        return false;
    }
    connectButton.click();
    core->finish();
    if (proxy.isBusy() || proxyBackend->applyCalls != 0) return false;

    controller.restoreProxyOnNextConnection(false);
    connectButton.click();
    emit core->connectionEstablished();
    if (core->startCalls != 2 || proxy.isBusy() || proxy.isEnabled() || proxyBackend->appliedHttpPort != 0)
        return false;
    connectButton.click();
    core->finish();

    settings.setValue("Common/AutoSetProxy", false);
    controller.restoreProxyOnNextConnection(true);
    connectButton.click();
    if (proxy.isBusy() || proxyBackend->applyCalls != 0) return false;
    emit core->connectionEstablished();
    if (!waitFor([&]() { return proxy.isEnabled(); })
        || core->startCalls != 3 || proxyBackend->appliedHttpPort != 11081)
        return false;
    emit core->connectionEstablished();
    if (proxy.isBusy() || proxyBackend->applyCalls != 1) return false;
    proxy.disable();
    if (!waitFor([&]() { return !proxy.isBusy(); })) return false;
    connectButton.click();
    core->finish();
    settings.setValue("Common/AutoSetProxy", true);
    core->establishImmediately = true;
    connectButton.click();
    if (!waitFor([&]() { return proxy.isEnabled(); }) || proxyBackend->applyCalls != 2)
        return false;
    proxy.disable();
    if (!waitFor([&]() { return !proxy.isBusy(); })) return false;
    connectButton.click();
    core->finish();
    return !session.isActive();
}

bool notifiesUnexpectedDisconnectButNotManualStop()
{
    QTemporaryDir directory;
    QSettings settings(directory.filePath("vpn.ini"), QSettings::IniFormat);
    configure(settings, "vpn.example", 11081);
    QWidget window;
    QPushButton connectButton, proxyButton;
    QAction trayAction(&window);
    auto *core = new FakeCoreProcess;
    ConnectionSession session(core);
    SystemProxySession proxy(std::make_unique<FakeProxyBackend>());
    AuthDialogCoordinator auth(&window, &settings);
    ApplicationLogger logger;
    QString notification;
    int shown = 0;
    ConnectionUiController controller(&window, &connectButton, &proxyButton, &trayAction,
        &session, &proxy, &auth, &logger, [&]() { return &settings; },
        []() { return QStringLiteral("vpn"); },
        [&](const QString &, const QString &message, QSystemTrayIcon::MessageIcon) { notification = message; });
    QObject::connect(&controller, &ConnectionUiController::unexpectedDisconnection,
                     [&](const QString &) { ++shown; });
    connectButton.click();
    connectButton.click();
    core->finish();
    if (shown || !notification.isEmpty()) return false;
    connectButton.click();
    core->finish(); // a clean process exit can still be an unexpected disconnect
    if (shown != 1 || notification.isEmpty() || session.state() != ConnectionState::Interrupted) return false;
    connectButton.click();
    emit core->error(ZJU_ERROR::SERVER_SHUTDOWN);
    core->finish();
    return shown == 2 && notification.contains(QStringLiteral("服务器终止"));
}
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    return selectionKeepsConnectionUntilConnect(false) && selectionKeepsConnectionUntilConnect(true)
        && restoresProxyStateAfterUpdate()
        && notifiesUnexpectedDisconnectButNotManualStop() ? 0 : 1;
}
