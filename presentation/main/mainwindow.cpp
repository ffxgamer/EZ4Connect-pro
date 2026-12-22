#include <QMessageBox>
#include <QProgressDialog>
#include <QSysInfo>
#include <QClipboard>
#include <QDesktopServices>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMargins>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>

#include "mainwindow.h"
#include "presentation/coordinators/traycontroller.h"
#include "application/applicationlogger.h"
#include "application/applicationconstants.h"
#include "application/commandlineoptions.h"
#include "application/updaterestartstate.h"
#include "infrastructure/coreprocess/devicetrust.h"
#include "infrastructure/logging/applicationlogfile.h"
#include "infrastructure/storage/applicationpaths.h"
#include "infrastructure/update/updatechecker.h"
#include "presentation/coordinators/connectionuicontroller.h"
#include "presentation/coordinators/updatecoordinator.h"
#include "presentation/presentationhelpers.h"
#include "presentation/main/sidebarlayout.h"
#include "ui_mainwindow.h"

namespace
{
bool appendStyleSheet(const QString &path, QString &styleSheet)
{
    QFile styleFile(path);
    if (!styleFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qWarning().noquote() << "无法加载样式资源：" << path;
        return false;
    }

    styleSheet.append(QString::fromUtf8(styleFile.readAll()));
    styleSheet.append('\n');
    return true;
}
}

MainWindow::MainWindow(
    ApplicationLogger *logger,
    ApplicationLogFile *logFile,
    QWidget *parent
) :
    QMainWindow(parent),
    ui(new Ui::MainWindow),
    applicationLogger(logger),
    applicationLogFile(logFile)
{
    const QStringList arguments = QCoreApplication::arguments();
    const QString updatedVersion = CommandLineOptions::value(arguments, "--update-complete");
    const QString updateError = CommandLineOptions::value(arguments, "--update-error");
    const bool restartingAfterUpdate = !updatedVersion.isEmpty() || !updateError.isEmpty();
    const auto resumeState = restartingAfterUpdate
        ? UpdateRestartState::decode(CommandLineOptions::value(arguments, "--resume-vpn"))
        : std::nullopt;
    QString overrideConfigPath = CommandLineOptions::value(arguments, "--config-path");
    if (resumeState && resumeState->externalConfig && QFileInfo::exists(resumeState->configPath))
        overrideConfigPath = resumeState->configPath;
    coordinator = new MainWindowCoordinator(this, overrideConfigPath, this);
    profileService = coordinator->profiles();
    currentProfileId = profileService->currentProfileId();
    settings = profileService->settings();

    const bool isFirstLaunch =
        !settings->contains("Common/ConfigVersion");
    upgradeSettings();

    ui->setupUi(this);
#ifdef Q_OS_MACOS
    const QMargins centralMargins = ui->centralWidget->contentsMargins();
    ui->centralWidget->setContentsMargins(centralMargins.left(), 12, centralMargins.right(), centralMargins.bottom());
#endif
    ui->logPlainTextEdit->setFont(
        QFontDatabase::systemFont(QFontDatabase::FixedFont)
    );
    QStyleHints *styleHints = QGuiApplication::styleHints();
    applyColorScheme(styleHints->colorScheme());
    // Keep the controls below the status text in the same place when it wraps.
    reserveSidebarTextSpace(ui->statusDetailLabel, ui->profileNameLabel, ui->profileDetailLabel);
    reserveProxyButtonSpace(ui->pushButton2);
    connect(styleHints, &QStyleHints::colorSchemeChanged,
            this, &MainWindow::applyColorScheme);
    authenticationDialogs = coordinator->authenticationDialogs();
    connectionSession = coordinator->connection();
    systemProxySession = coordinator->systemProxy();
    updateChecker = coordinator->updates();
    connect(updateChecker, &UpdateChecker::versionInfoChanged, this,
            [this](const VersionInfo &) { updateVersionInfo(); });
    connect(updateChecker, &UpdateChecker::checkFailed, this,
            [this](UpdateComponent component, const QString &)
            {
                const QString componentName =
                    component == UpdateComponent::Ui ? QStringLiteral("UI") : QStringLiteral("核心");
                ui->versionLabel->setToolTip(
                    ui->versionLabel->toolTip()
                    + "\n检查" + componentName + "更新失败"
                );
            });
    connect(applicationLogger, &ApplicationLogger::entryAdded, this,
            [this](const QString &entry)
            {
                ui->logPlainTextEdit->appendPlainText(entry);
            });
    connect(systemProxySession, &SystemProxySession::busyChanged, this,
            [this](bool busy)
            {
                ui->pushButton2->setEnabled(!busy);
                ui->disableProxyAction->setEnabled(!busy);
            });
    connect(systemProxySession, &SystemProxySession::operationFinished, this,
            [this](SystemProxySession::Operation operation, ProxyChangeResult result)
            {
                if (operation == SystemProxySession::Operation::Disable && result == ProxyChangeResult::Success)
                    qInfo().noquote() << "系统代理清理或恢复完成";
                updateProfileSummary();
                updateConnectionState(connectionSession->state());
            });
    tray = new TrayController(this, connectionSession, ui->connectionStats);
    connect(tray->connectAction, &QAction::triggered, ui->pushButton1, &QPushButton::click);
    connect(tray, &TrayController::showRequested, this, &MainWindow::showMainWindow);
    connect(tray, &TrayController::quitRequested, this, &MainWindow::gracefullyQuit);
    setupProfileMenu();

    setWindowIcon(QIcon(QPixmap(":/resource/icon.png").scaled(
        512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation
    )));

    ui->applicationNameLabel->setText(QApplication::applicationDisplayName());
    setWindowTitle(QApplication::applicationDisplayName());
    connect(ui->newProfileButton, &QToolButton::clicked, this, &MainWindow::createProfile);
    connect(ui->deleteProfileButton, &QToolButton::clicked, this, &MainWindow::deleteCurrentProfile);
    connect(ui->renameProfileButton, &QToolButton::clicked, this, &MainWindow::renameCurrentProfile);

    updateVersionInfo();
    updateConnectionState(connectionSession->state());

    connect(connectionSession, &ConnectionSession::stateChanged, this,
            &MainWindow::updateConnectionState);
    // 文件-退出
    connect(ui->exitAction, &QAction::triggered, this, &MainWindow::gracefullyQuit);

    // 文件-设置
    connect(ui->settingAction, &QAction::triggered, this,
            [&]()
            {
                settingWindow = new SettingWindow(this, settings, currentProfileId);
                connect(settingWindow, &QDialog::finished, this,
                        [this](int) { updateProfileSummary(); });
                settingWindow->show();
            });

    connect(ui->settingPushButton, &QPushButton::clicked,
            ui->settingAction, &QAction::trigger);
    connect(ui->guidePushButton, &QPushButton::clicked,
            ui->configurationGuideAction, &QAction::trigger);
    connect(ui->openLogPushButton, &QPushButton::clicked,
            ui->openLogAction, &QAction::trigger);

    // 文件-打开日志文件
    connect(ui->openLogAction, &QAction::triggered, this,
            [this]()
            {
                const QString logFilePath = applicationLogFile->filePath();
                QFileInfo logFileInfo(logFilePath);

                if (logFileInfo.exists())
                {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(logFilePath));
                }
                else
                {
                    QMessageBox::warning(this, "日志文件", "日志文件创建失败。");
                }
            });

    // 文件-清除系统代理
    connect(ui->disableProxyAction, &QAction::triggered,
            [&]()
            {
                QMessageBox messageBox(this);
                messageBox.setWindowTitle("清理系统代理");
                messageBox.setText("是否清理系统代理？");

                messageBox.addButton(QMessageBox::Yes)->setText("是");
                messageBox.addButton(QMessageBox::No)->setText("否");
                messageBox.setDefaultButton(QMessageBox::Yes);

                if (messageBox.exec() == QMessageBox::No)
                {
                    return;
                }

                systemProxySession->disable();
            });

    // 文件-清理登录数据
    connect(ui->clearClientDataAction, &QAction::triggered, this,
            [&]()
            {
                QMessageBox messageBox(this);
                messageBox.setWindowTitle("清理登录缓存");
                messageBox.setText("是否清理登录缓存？");

                messageBox.addButton(QMessageBox::Yes)->setText("是");
                messageBox.addButton(QMessageBox::No)->setText("否");
                messageBox.setDefaultButton(QMessageBox::Yes);

                if (messageBox.exec() == QMessageBox::No)
                {
                    return;
                }

                ApplicationPaths::clearClientData(currentProfileId);
                qInfo().noquote() << "已清理登录缓存";
            });

    const auto changeDeviceTrust = [this](bool trusted) {
        const QString action = trusted ? "设置授信设备" : "取消授信设备";
        auto *progress = new QProgressDialog("正在" + action + "…", QString(), 0, 0, this);
        progress->setWindowModality(Qt::ApplicationModal);
        progress->setWindowFlag(Qt::WindowCloseButtonHint, false);
        progress->show();
        ui->trustDeviceAction->setEnabled(false);
        ui->untrustDeviceAction->setEnabled(false);
        DeviceTrust::set(this,
            settings->value("ZJUConnect/Protocol", "easyconnect").toString(),
            settings->value("ZJUConnect/ServerAddress").toString(),
            settings->value("ZJUConnect/ServerPort").toInt(), currentProfileId, trusted,
            [this, action, progress](const QString &error) {
                progress->hide();
                progress->deleteLater();
                ui->trustDeviceAction->setEnabled(true);
                ui->untrustDeviceAction->setEnabled(true);
                if (error.isEmpty())
                {
                    qInfo().noquote() << action + "成功";
                    QMessageBox::information(this, "成功", action + "成功");
                }
                else
                {
                    qWarning().noquote() << action + "失败" << error;
                    QMessageBox::critical(this, "错误", action + "失败。\n" + error);
                }
            });
    };
    connect(ui->trustDeviceAction, &QAction::triggered, this, [changeDeviceTrust]() { changeDeviceTrust(true); });
    connect(ui->untrustDeviceAction, &QAction::triggered, this, [changeDeviceTrust]() { changeDeviceTrust(false); });

    // 帮助-项目主页
    connect(ui->projectAction, &QAction::triggered,
            [&]()
            {
                QDesktopServices::openUrl(QUrl(
                    "https://github.com/" + ApplicationConstants::RepositoryName
                ));
            });

    // 帮助-关于本软件
    connect(ui->aboutAction, &QAction::triggered,
            [&]()
            {
                PresentationHelpers::showAboutDialog(this);
            });

    // 复制日志
    connect(ui->copyLogPushButton, &QPushButton::clicked,
            [&]()
            {
                auto logText = ui->logPlainTextEdit->toPlainText();
                QApplication::clipboard()->setText(logText);
            }
    );

    // 清空日志
    connect(ui->clearLogPushButton, &QPushButton::clicked,
            [&]()
            {
                ui->logPlainTextEdit->clear();
            }
    );

    clearLog();
    connectionUiController = new ConnectionUiController(
        this,
        ui->pushButton1,
        ui->pushButton2,
        tray->connectAction,
        connectionSession,
        systemProxySession,
        authenticationDialogs,
        applicationLogger,
        [this]() { return settings; },
        [this]() { return currentProfileId; },
        [this](
            const QString &title,
            const QString &content,
            QSystemTrayIcon::MessageIcon icon
        )
        {
            showNotification(title, content, icon);
        },
        this
    );

    connect(connectionUiController, &ConnectionUiController::unexpectedDisconnection,
            this, [this](const QString &message)
    {
        auto *notice = new QMessageBox(QMessageBox::Warning, QStringLiteral("VPN 已断开"),
                                       message, QMessageBox::Ok, this);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->setWindowModality(Qt::NonModal);
        showNormal();
        notice->show();
        notice->raise();
        notice->activateWindow();
        QApplication::alert(this);
    });

    auto *updates = new UpdateCoordinator(this, coordinator, connectionUiController);
    connect(ui->checkUpdateAction, &QAction::triggered, updates, &UpdateCoordinator::check);
    connect(updates, &UpdateCoordinator::quitRequested, this, &MainWindow::gracefullyQuit);
    connect(updates, &UpdateCoordinator::connectRequested, ui->pushButton1, &QPushButton::click);

    bool shouldConnect =
        settings->value("Common/ConnectAfterStart", false).toBool();
    if (qApp->arguments().contains("--connect"))
    {
        shouldConnect = true;
    }
    if (shouldConnect && !restartingAfterUpdate)
    {
        ui->pushButton1->click();
    }

    updateChecker->checkAtStartup(settings->value("Common/CheckUpdateAfterStart", false).toBool());

    if (!profileService->silentStartEnabled())
    {
        show();
        if (isFirstLaunch && !restartingAfterUpdate)
        {
            QTimer::singleShot(
                0,
                this,
                &MainWindow::promptFirstLaunchGuide
            );
        }
    }
    if (restartingAfterUpdate)
        updates->resume(updatedVersion, updateError, [this](const QString &id) { return switchProfile(id); });
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (connectionSession != nullptr && connectionSession->isActive())
    {
        event->ignore();
        hide();
        showNotification("EZ4Connect Pro", "程序已最小化到系统托盘，单击图标可恢复窗口。", QSystemTrayIcon::MessageIcon::Information);
    }
    else
    {
        event->accept();
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange)
    {
        QWindowStateChangeEvent *stateChangeEvent = static_cast<QWindowStateChangeEvent *>(event);
        if (windowState().testFlag(Qt::WindowMinimized) == true && !(stateChangeEvent->oldState() & Qt::WindowMinimized))
        {
            event->ignore();
            hide();
            showNotification("EZ4Connect Pro", "程序已最小化到系统托盘，单击图标可恢复窗口。", QSystemTrayIcon::MessageIcon::Information);
        }
    }
    else
    {
        event->accept();
    }
}

void MainWindow::clearLog()
{
    ui->logPlainTextEdit->clear();
    ui->logPlainTextEdit->appendPlainText(
        "欢迎使用 " + QApplication::applicationDisplayName() + "\n"
        "当前版本：" + QApplication::applicationVersion() + "\n"
        "系统版本：" + QSysInfo::prettyProductName() + "\n"
        "当前配置：" + (currentProfileId.isEmpty() ? "未选择" : currentProfileId) + "\n"
        "配置路径：" + settings->fileName() + "\n");
}

void MainWindow::resetZjuConnectUi()
{
    ui->pushButton1->setText("连接服务器");
    tray->connectAction->setText("连接服务器");
    ui->pushButton2->setVisible(systemProxySession->requiresCleanup());
    updateConnectionState(ConnectionState::Disconnected);
    updateProfileSummary();
}

void MainWindow::applyColorScheme(Qt::ColorScheme scheme)
{
    const QString themePath = scheme == Qt::ColorScheme::Dark
        ? QStringLiteral(":/resource/mainwindow-dark.qss")
        : QStringLiteral(":/resource/mainwindow-light.qss");

    QString styleSheet;
    if (!appendStyleSheet(QStringLiteral(":/resource/mainwindow.qss"), styleSheet)
        || !appendStyleSheet(themePath, styleSheet))
    {
        return;
    }

    setStyleSheet(styleSheet);
}

void MainWindow::updateConnectionState(ConnectionState state)
{
    QString propertyValue;
    QString title;
    QString detail;

    switch (state)
    {
    case ConnectionState::Disconnected:
        propertyValue = "disconnected";
        title = "尚未连接";
        detail = "连接后即可访问网络资源。";
        break;
    case ConnectionState::Starting:
        propertyValue = "starting";
        title = "正在连接";
        detail = "正在启动核心并建立安全通道。";
        break;
    case ConnectionState::Running:
        propertyValue = "running";
        title = "已连接";
        detail = systemProxySession->isEnabled()
            ? "VPN 通道与系统代理均已启用。"
            : "VPN 通道运行中，可按需启用系统代理。";
        break;
    case ConnectionState::Stopping:
        propertyValue = "stopping";
        title = "正在断开";
        detail = "正在安全关闭当前连接。";
        break;
    case ConnectionState::Reconnecting:
        propertyValue = "reconnecting";
        title = "正在重连";
        detail = "连接中断，正在按当前策略重新尝试。";
        break;
    case ConnectionState::Interrupted:
        propertyValue = "failed";
        title = "连接已断开";
        detail = connectionSession->error() == ZJU_ERROR::SERVER_SHUTDOWN
            ? "服务器终止了 VPN 会话，请查看日志。"
            : "VPN 连接意外断开，请查看右侧日志。";
        break;
    case ConnectionState::Failed:
        propertyValue = "failed";
        title = "连接失败";
        detail = "请查看右侧日志，确认网络与账户配置。";
        break;
    }

    if (systemProxySession->requiresCleanup() && !systemProxySession->isEnabled())
    {
        detail = "系统代理状态异常，请清除代理后重试。";
        ui->statusDetailLabel->setToolTip(detail);
    }
    else if (connectionSession->isActive() && connectionUiController != nullptr
        && !connectionUiController->selectedProfileIsConnected())
    {
        const QString connectedName = connectionUiController->connectedProfileName();
        const QString selectedName = profileService->usesOverrideConfiguration()
            ? "自定义配置" : currentProfileId.isEmpty() ? "未选择" : currentProfileId;
        ui->statusDetailLabel->setToolTip("当前连接：" + connectedName + "；已选择：" + selectedName);
        const auto shortName = [this](const QString &name)
        {
            return ui->statusDetailLabel->fontMetrics().elidedText(name, Qt::ElideRight, 90);
        };
        detail = "当前连接：" + shortName(connectedName)
            + "；已选择：" + shortName(selectedName)
            + "。点击连接服务器后切换。";
    }
    else ui->statusDetailLabel->setToolTip(detail);

    ui->statusTitleLabel->setText(title);
    ui->statusDetailLabel->setText(detail);

    const QList<QWidget *> styledWidgets{
        ui->statusIndicator,
        ui->pushButton1
    };
    for (QWidget *widget : styledWidgets)
    {
        const bool selectedDifferent = widget == ui->pushButton1
            && connectionSession->isActive() && connectionUiController != nullptr
            && !connectionUiController->selectedProfileIsConnected();
        widget->setProperty("connectionState", selectedDifferent ? "disconnected" : propertyValue);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->update();
    }
}

void MainWindow::updateProfileSummary()
{
    if (!profileService->hasSelectedProfile())
    {
        ui->profileNameLabel->setText(QStringLiteral("尚无 VPN 配置"));
        ui->profileDetailLabel->setText(QStringLiteral("点击＋添加配置"));
        return;
    }
    const QString profileName = profileService->usesOverrideConfiguration()
        ? QStringLiteral("自定义配置") : currentProfileId.isEmpty() ? QStringLiteral("旧配置") : currentProfileId;
    const QString protocolSetting = settings->value(
        "ZJUConnect/Protocol",
        "easyconnect"
    ).toString();
    const QString protocol = protocolSetting.compare(
        "atrust",
        Qt::CaseInsensitive
    ) == 0 ? QStringLiteral("aTrust") : QStringLiteral("EasyConnect");
    const QString server = settings->value(
        "ZJUConnect/ServerAddress"
    ).toString().trimmed();

    QStringList details{protocol};
    if (server.isEmpty())
        details.append(QStringLiteral("尚未配置服务器"));
    else
    {
        const QString host = server.contains(':') ? QStringLiteral("[%1]").arg(server) : server;
        details.append(QStringLiteral("%1:%2").arg(host).arg(settings->value("ZJUConnect/ServerPort", 443).toInt()));
    }

    const QString profileDetails = details.join(QStringLiteral(" · "));
    ui->profileNameLabel->setToolTip(profileName);
    ui->profileDetailLabel->setToolTip(profileDetails);
    ui->profileNameLabel->setText(ui->profileNameLabel->fontMetrics().elidedText(
        profileName, Qt::ElideRight, 250));
    ui->profileDetailLabel->setText(ui->profileDetailLabel->fontMetrics().elidedText(
        profileDetails, Qt::ElideRight, 250));
}

void MainWindow::showMainWindow()
{
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::updateVersionInfo()
{
    const VersionInfo &versionInfo = updateChecker->versionInfo();
    const bool updateAvailable = UpdateChecker::isNewerVersion(versionInfo.uiVersion, versionInfo.uiLatest);
    ui->checkUpdateAction->setText(updateAvailable
        ? QStringLiteral("检查更新（新版本 %1）").arg(versionInfo.uiLatest)
        : QStringLiteral("检查更新"));
    ui->versionLabel->setText("版本 " + versionInfo.uiVersion);
    ui->versionLabel->setToolTip(
        "UI 版本：" + versionInfo.uiVersion + "（最新：" + versionInfo.uiLatest + "）\n"
        "核心版本：" + versionInfo.coreVersion + "（最新：" + versionInfo.coreLatest + "）"
    );
    updateProfileSummary();
}

void MainWindow::showNotification(const QString &title, const QString &content, QSystemTrayIcon::MessageIcon icon)
{
    tray->notify(title, content, icon);
}

void MainWindow::cleanUpWhenQuit()
{
    // 保存配置
    if (settings->value("Common/ConfigVersion", 0).toInt() <=
        ApplicationConstants::ConfigVersion)
    {
        settings->setValue(
            "Common/ConfigVersion",
            ApplicationConstants::ConfigVersion
        );
    }
    settings->sync();

    // 清除系统代理
    coordinator->prepareForShutdown();
}

void MainWindow::gracefullyQuit()
{
    if (connectionSession != nullptr && connectionSession->isActive())
    {
        connect(connectionSession, &ConnectionSession::finished, qApp,
                [](ZJU_ERROR) { QApplication::quit(); });
        connectionSession->stop();
        QTimer::singleShot(3000, this, [this]()
        {
            if (connectionSession->isActive()) connectionSession->stop();
        });
    }
    else
    {
        qApp->quit();
    }
}

MainWindow::~MainWindow()
{
    delete tray;
    delete coordinator;
    coordinator = nullptr;

    QObject::disconnect(applicationLogger, nullptr, this, nullptr);
    delete ui;
    ui = nullptr;
}
