#include "infrastructure/settings/profilesecrets.h"
#include "connectionuicontroller.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDebug>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QWidget>

#include <utility>

#include "application/applicationlogger.h"
#include "application/connectionsession.h"
#include "application/systemproxysession.h"
#include "infrastructure/coreprocess/coreexecutable.h"
#include "infrastructure/platform/privileges.h"
#include "infrastructure/settings/settingsprofileloader.h"
#include "presentation/coordinators/authdialogcoordinator.h"

ConnectionUiController::ConnectionUiController(
    QWidget *parentWidget,
    QPushButton *connectButton,
    QPushButton *proxyButton,
    QAction *trayConnectAction,
    ConnectionSession *connectionSession,
    SystemProxySession *systemProxySession,
    AuthDialogCoordinator *authenticationDialogs,
    ApplicationLogger *applicationLogger,
    SettingsProvider settingsProvider,
    ProfileIdProvider profileIdProvider,
    NotificationHandler notificationHandler,
    QObject *parent
)
    : QObject(parent),
      parentWidget(parentWidget),
      connectButton(connectButton),
      proxyButton(proxyButton),
      trayConnectAction(trayConnectAction),
      connectionSession(connectionSession),
      systemProxySession(systemProxySession),
      authenticationDialogs(authenticationDialogs),
      settingsProvider(std::move(settingsProvider)),
      profileIdProvider(std::move(profileIdProvider)),
      notificationHandler(std::move(notificationHandler))
{
    connectButton->setText("连接服务器");
    trayConnectAction->setText("连接服务器");
    proxyButton->setText("设置系统代理");
    proxyButton->hide();

    connect(
        connectionSession,
        &ConnectionSession::outputRead,
        applicationLogger,
        &ApplicationLogger::appendCoreOutput
    );
    connect(
        connectionSession,
        &ConnectionSession::savedSudoPasswordRejected,
        this,
        []() { qWarning().noquote() << "sudo 密码可能有误，不使用记住的密码"; }
    );
    connect(authenticationDialogs, &AuthDialogCoordinator::connectionCredentialsCancelled,
            this, [this]() { restoreProxyAfterUpdate.reset(); });
    connect(
        authenticationDialogs,
        &AuthDialogCoordinator::loginSubmitted,
        this,
        [this](const QString &username, const QString &password, bool saveDetails)
        {
            auto credentials = readCredentials();
            if (!credentials) return;
            credentials->username = username;
            credentials->password = password;
            if (saveDetails && !credentials->save(*settings(),
                    settings()->value("ZJUConnect/ServerAddress").toString(),
                    settings()->value("ZJUConnect/ServerPort").toInt()))
            {
                QMessageBox::warning(this->parentWidget, "保存失败", "无法保存凭据，本次仅用于登录。");
            }
            startConnection(*credentials);
        }
    );
    connect(
        authenticationDialogs,
        &AuthDialogCoordinator::phoneNumberSubmitted,
        this,
        [this](
            const QString &countryCode,
            const QString &phoneNumber,
            bool saveDetails
        )
        {
            if (saveDetails)
            {
                settings()->setValue("ZJUConnect/PhoneCountryCode", countryCode);
                settings()->setValue("ZJUConnect/PhoneNumber", phoneNumber);
                settings()->sync();
            }

            if (auto credentials = readCredentials())
                startConnection(*credentials, countryCode + "-" + phoneNumber);
        }
    );
    connect(
        connectionSession,
        &ConnectionSession::reconnectScheduled,
        this,
        [this](int)
        {
            qInfo().noquote() << "正在尝试重新连接...";
            if (!reconnectNoticeTimer.isValid() || reconnectNoticeTimer.elapsed() >= 60000)
            {
                this->notificationHandler("VPN 连接中断", "正在尝试自动重新连接。", QSystemTrayIcon::MessageIcon::Warning);
                reconnectNoticeTimer.restart();
            }
        }
    );
    connect(systemProxySession, &SystemProxySession::operationFinished, this,
            [this](SystemProxySession::Operation operation, ProxyChangeResult result)
    {
        const bool cleanup = this->systemProxySession->requiresCleanup();
        this->proxyButton->setText(cleanup ? "清除系统代理" : "设置系统代理");
        this->proxyButton->setVisible(cleanup || this->connectionSession->state() == ConnectionState::Running);
        if (result != ProxyChangeResult::Success)
        {
            const QString reason = operation == SystemProxySession::Operation::Disable
                ? "系统代理未能完全清除，请重试或检查系统网络设置。"
                : result == ProxyChangeResult::Partial
                    ? "系统代理仅部分生效，请先清除代理再重试。"
                    : "无法设置系统代理，请检查系统网络设置。";
            qWarning().noquote() << reason;
            this->notificationHandler("系统代理操作失败", reason, QSystemTrayIcon::Warning);
        }
    });
    connect(connectionSession, &ConnectionSession::stateChanged, this, [this](ConnectionState state)
    {
        const bool running = state == ConnectionState::Running;
        this->proxyButton->setVisible(running || this->systemProxySession->requiresCleanup());
        if (running && enableProxyWhenReady)
        {
            enableProxyWhenReady = false;
            enableProxy();
        }
    });
    connect(
        connectionSession,
        &ConnectionSession::finished,
        this,
        [this](ZJU_ERROR error)
        {
            enableProxyWhenReady = false;
            qInfo().noquote() << "VPN 断开！";
            if (this->connectionSession->state() == ConnectionState::Interrupted)
            {
                const QString message = error == ZJU_ERROR::SERVER_SHUTDOWN
                    ? QStringLiteral("服务器终止了 VPN 会话。请检查网络或登录状态，然后重新连接。")
                    : QStringLiteral("VPN 连接意外断开。请查看日志并重新连接。");
                this->notificationHandler("VPN 已断开", message, QSystemTrayIcon::MessageIcon::Warning);
                emit unexpectedDisconnection(message);
            }
            this->authenticationDialogs->setSettings(settings());
            activeSettings.reset();
            profileSelectionChanged();
            if (this->connectionSession->state() != ConnectionState::Interrupted)
            {
                showConnectionError(error);
            }
        }
    );
    connect(
        connectButton,
        &QPushButton::clicked,
        this,
        &ConnectionUiController::handleConnectClicked
    );
    connect(
        proxyButton,
        &QPushButton::clicked,
        this,
        &ConnectionUiController::handleProxyClicked
    );

}

QSettings *ConnectionUiController::settings() const
{
    return settingsProvider();
}

QSettings *ConnectionUiController::connectionSettings() const
{
    return activeSettings ? activeSettings.get() : settings();
}

bool ConnectionUiController::selectedProfileIsConnected() const
{
    return connectionSession->isActive() && activeSettings
        && activeSettings->fileName() == settings()->fileName();
}

QString ConnectionUiController::connectedProfileName() const
{
    if (activeProfileId.startsWith(".external-")) return QStringLiteral("自定义配置");
    return activeProfileId.isEmpty() ? QStringLiteral("默认") : activeProfileId;
}

QString ConnectionUiController::connectedProfileId() const
{
    return activeProfileId;
}

QString ConnectionUiController::connectedConfigPath() const
{
    return activeSettings ? activeSettings->fileName() : QString();
}

void ConnectionUiController::restoreProxyOnNextConnection(bool enabled)
{
    restoreProxyAfterUpdate = enabled;
    restoreProxyConfigPath = settings()->fileName();
}

void ConnectionUiController::profileSelectionChanged()
{
    authenticationDialogs->setSettings(connectionSettings());
    const QString label = selectedProfileIsConnected() ? "断开服务器" : "连接服务器";
    connectButton->setText(label);
    trayConnectAction->setText(label);
    connectButton->setEnabled(!switchingConnection);
    trayConnectAction->setEnabled(!switchingConnection);
}

void ConnectionUiController::finishProfileSwitch(const QString &requestedPath)
{
    if (systemProxySession->isBusy())
    {
        connect(systemProxySession, &SystemProxySession::busyChanged, this,
                [this, requestedPath](bool busy)
                {
                    if (!busy)
                        QTimer::singleShot(0, this, [this, requestedPath]()
                        {
                            finishProfileSwitch(requestedPath);
                        });
                }, Qt::SingleShotConnection);
        return;
    }
    switchingConnection = false;
    profileSelectionChanged();
    // Disconnect already requested cleanup. A failure requires an explicit retry.
    if (systemProxySession->requiresCleanup()) return;
    if (settings()->fileName() != requestedPath)
        return;
    handleConnectClicked();
}

void ConnectionUiController::handleConnectClicked()
{
    if (switchingConnection)
        return;
    if (connectionSession->isActive())
    {
        if (!selectedProfileIsConnected())
        {
            const QString requestedPath = settings()->fileName();
            switchingConnection = true;
            profileSelectionChanged();
            connect(connectionSession, &ConnectionSession::finished, this,
                    [this, requestedPath](ZJU_ERROR)
                    {
                        QTimer::singleShot(0, this, [this, requestedPath]()
                        {
                            finishProfileSwitch(requestedPath);
                        });
                    }, Qt::SingleShotConnection);
        }
        connectionSession->stop();
        return;
    }

    if (systemProxySession->isBusy() || systemProxySession->requiresCleanup())
    {
        switchingConnection = true;
        profileSelectionChanged();
        if (!systemProxySession->isBusy()) systemProxySession->disable();
        finishProfileSwitch(settings()->fileName());
        return;
    }

    if (settings()->contains("ZJUConnect/ServerAddress") &&
        settings()->value("ZJUConnect/ServerAddress").toString().isEmpty())
    {
        QMessageBox::critical(parentWidget, "错误", "服务器地址不能为空");
        return;
    }

    const auto credentials = readCredentials();
    if (!credentials) return;
    const auto &username = credentials->username;
    const auto &password = credentials->password;
    const QString protocol =
        settings()->value("ZJUConnect/Protocol", "easyconnect").toString();
    const QString authType =
        settings()->value("ZJUConnect/AuthType", "psw").toString();
    const QString easyconnectAuthType = settings()->value(
        "ZJUConnect/EasyConnectAuthType",
        settings()->value("Credential/CertFile", "").toString().isEmpty()
            ? "password"
            : "certificate"
    ).toString();

    if (protocol == "easyconnect"
        && easyconnectAuthType == "certificate"
        && settings()->value("Credential/CertFile", "").toString().isEmpty())
    {
        QMessageBox::information(
            parentWidget,
            "需要配置证书",
            "当前配置选择了证书认证。\n"
            "请通过“文件 → 配置引导”选择证书文件。"
        );
        return;
    }

#if defined(Q_OS_WIN)
    if (settings()->value("ZJUConnect/TUNMode").toBool() &&
        !Privileges::isElevated())
    {
        if (Privileges::relaunchElevated())
        {
            QApplication::quit();
        }
        else
        {
            QMessageBox::warning(
                parentWidget,
                "提升失败",
                "无法以管理员权限重新启动，请手动以管理员方式运行。"
            );
        }
        return;
    }
#endif

    const bool passwordLogin =
        (protocol == "atrust" && authType == "psw") ||
        (protocol == "easyconnect" && easyconnectAuthType != "certificate");
    if (protocol == "atrust" && authType == "smsCheckCode")
    {
        QString countryCode = settings()
            ->value("ZJUConnect/PhoneCountryCode", "86")
            .toString()
            .trimmed();
        const QString phoneNumber = settings()
            ->value("ZJUConnect/PhoneNumber", "")
            .toString()
            .trimmed();
        if (countryCode.isEmpty() || phoneNumber.isEmpty())
        {
            if (countryCode.isEmpty())
            {
                countryCode = "86";
            }
            authenticationDialogs->requestPhoneNumber(countryCode, phoneNumber);
            return;
        }
    }
    if (passwordLogin && (username.isEmpty() || password.isEmpty()))
    {
        authenticationDialogs->requestLogin(username, password);
        return;
    }
    startConnection(*credentials);
}

void ConnectionUiController::handleProxyClicked()
{
    if (systemProxySession->isBusy())
    {
        return;
    }
    if (systemProxySession->requiresCleanup())
    {
        systemProxySession->disable();
        return;
    }

    enableProxy();
}

void ConnectionUiController::enableProxy()
{
    if (connectionSession->state() != ConnectionState::Running
        || systemProxySession->isBusy() || systemProxySession->requiresCleanup())
        return;

    const int httpPort = connectionSettings()->value("ZJUConnect/HTTPPort").toInt();
    const int socksPort = connectionSettings()->value("ZJUConnect/SOCKS5Port").toInt();
    const SystemProxyConfig proxyConfig{
        httpPort,
        socksPort,
        connectionSettings()->value("Common/SystemProxyBypass").toString()
    };
    const quint64 generation = connectionGeneration;
    connect(
        systemProxySession,
        &SystemProxySession::conflictCheckFinished,
        this,
        [this, proxyConfig, httpPort, socksPort, generation](std::optional<bool> conflict)
        {
            if (connectionSession->state() != ConnectionState::Running || generation != connectionGeneration)
            {
                return;
            }

            if (!conflict.has_value())
            {
                const QString reason = "无法读取当前系统代理，已取消设置。";
                qWarning().noquote() << reason;
                notificationHandler("系统代理检查失败", reason, QSystemTrayIcon::Warning);
                return;
            }
            if (*conflict &&
                !connectionSettings()->value(
                    "Common/SuppressProxyOverrideWarning",
                    false
                ).toBool())
            {
                QMessageBox messageBox(
                    QMessageBox::Warning,
                    "警告",
                    "当前已存在系统代理配置（可能是 Clash 或其它代理软件）\n"
                    "启用后会临时覆盖现有代理，关闭时将尝试恢复原设置。\n"
                    "是否继续？",
                    QMessageBox::Yes | QMessageBox::No,
                    parentWidget
                );
                auto *dontShowCheckBox = new QCheckBox("不再提示");
                messageBox.setCheckBox(dontShowCheckBox);
                if (messageBox.exec() != QMessageBox::Yes
                    || connectionSession->state() != ConnectionState::Running
                    || generation != connectionGeneration)
                {
                    return;
                }
                if (dontShowCheckBox->isChecked())
                {
                    connectionSettings()->setValue(
                        "Common/SuppressProxyOverrideWarning",
                        true
                    );
                    connectionSettings()->sync();
                }
            }
            else if (*conflict)
            {
                qInfo().noquote() << "跳过系统代理覆盖警告，因为已设置了不再提示";
            }

            qInfo().noquote()
                << "设置系统代理：HTTP端口 " + QString::number(httpPort)
                       + "，SOCKS5 端口 " + QString::number(socksPort);
            systemProxySession->enable(proxyConfig);
        },
        Qt::SingleShotConnection
    );
    systemProxySession->checkConflict(proxyConfig);
}

std::optional<ProfileSecrets> ConnectionUiController::readCredentials()
{
    auto credentials = ProfileSecrets::read(*settings());
    if (!credentials)
    {
        restoreProxyAfterUpdate.reset();
        QMessageBox::warning(parentWidget, "无法读取凭据", "请检查钥匙串权限和配置的服务器地址。");
    }
    return credentials;
}

void ConnectionUiController::startConnection(const ProfileSecrets &credentials, const QString &phone)
{
    ConnectionProfile profile = SettingsProfileLoader::load(
        *settings(), profileIdProvider(), credentials.username, credentials.password);
    profile.credentials.totpSecret = credentials.totp;
    if (!profile.credentials.certFile.isEmpty()) profile.credentials.certPassword = credentials.certPassword;
    if (!phone.isNull())
    {
        profile.endpoint.phone = phone;
    }
    profile.program = CoreExecutable::path();
    const ReconnectPolicy reconnectPolicy{
        settings()->value("Common/AutoReconnect", false).toBool(),
        qBound(1, settings()->value("Common/ReconnectTime", 1).toInt(), 86400) * 1000
    };
    activeSettings = std::make_unique<QSettings>(settings()->fileName(), QSettings::IniFormat);
    activeProfileId = profileIdProvider();
    ++connectionGeneration;
    authenticationDialogs->setSettings(activeSettings.get());
    // A fast core may report Running synchronously inside start().
    enableProxyWhenReady = restoreProxyAfterUpdate && restoreProxyConfigPath == activeSettings->fileName()
        ? *restoreProxyAfterUpdate : activeSettings->value("Common/AutoSetProxy", false).toBool();
    restoreProxyAfterUpdate.reset();
    if (!connectionSession->start(profile, reconnectPolicy)
        || !connectionSession->isActive())
    {
        authenticationDialogs->setSettings(settings());
        activeSettings.reset();
        enableProxyWhenReady = false;
        return;
    }

    profileSelectionChanged();
}

void ConnectionUiController::showConnectionError(ZJU_ERROR error)
{
    QString message;
    switch (error)
    {
    case ZJU_ERROR::INVALID_DETAIL:
        message = "登录失败！\n请检查设置中的网络账号和密码是否设置正确。";
        break;
    case ZJU_ERROR::BRUTE_FORCE:
        message = "登录失败！\n登录尝试过于频繁，IP 被风控，请稍后重试或换用 EasyConnect。";
        break;
    case ZJU_ERROR::OTHER_LOGIN_FAILED:
        message = "登录失败！\n未知原因，可将日志反馈给开发者以便调查。";
        break;
    case ZJU_ERROR::ACCESS_DENIED:
        message = "权限不足！\n请关闭程序，点击右键以管理员身份运行。";
        break;
    case ZJU_ERROR::LISTEN_FAILED:
        message = "监听失败！\n请关闭占用端口的程序（如残留的 zju-connect.exe），或者监听其它端口。";
        break;
    case ZJU_ERROR::CLIENT_FAILED:
        message = "连接失败！\n可能是响应超时，请检查本地网络配置是否正常，服务器设置是否正确。";
        break;
    case ZJU_ERROR::CAPTCHA_FAILED:
        message = "登录失败！\n验证码问题，可能是已验证码过期或者有误。";
        break;
    case ZJU_ERROR::PROGRAM_NOT_FOUND:
        message = "程序未找到！\n请检查核心是否在正确路径下，检查是否解压在当前目录下。";
        break;
    case ZJU_ERROR::INTERACTIVE_ERROR:
        message = "登录失败！\n请检查您的输入是否正确，检查是否完成 SSO 登录。";
        break;
    case ZJU_ERROR::AUTH_NOT_AVAILABLE:
        message = "认证方式/登录域不可用！\n请通过“获取认证方式”按钮配置认证方式。";
        break;
    case ZJU_ERROR::AUTH_EXPIRED:
        message = "认证已过期！\n请重新登录。";
        break;
    case ZJU_ERROR::SERVER_SHUTDOWN:
        message = "服务器终止了 VPN 会话，请检查网络或登录状态。";
        break;
    case ZJU_ERROR::OTHER:
        message = "其它错误！\n未知原因，可将日志反馈给开发者以便调查。";
        break;
    case ZJU_ERROR::NONE:
        return;
    }
    QMessageBox::critical(parentWidget, "错误", message);
}
