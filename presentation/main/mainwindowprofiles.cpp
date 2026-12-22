#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QTemporaryDir>

#include "application/defaultsettings.h"
#include "application/settingsmigrator.h"
#include "infrastructure/settings/profilesecrets.h"
#include "infrastructure/storage/applicationpaths.h"
#include "presentation/coordinators/connectionuicontroller.h"
#include "presentation/coordinators/profilemenucontroller.h"
#include "presentation/coordinators/traycontroller.h"
#include "presentation/dialogs/configurationguidedialog/configurationguidedialog.h"
#include "presentation/dialogs/deleteprofiledialog/deleteprofiledialog.h"

void MainWindow::setupProfileMenu()
{
    profileMenuController = new ProfileMenuController(this, ui, profileService, tray);
    connect(ui->configurationGuideAction, &QAction::triggered, this, &MainWindow::openConfigurationGuide);
    connect(profileMenuController, &ProfileMenuController::createRequested, this, &MainWindow::createProfile);
    connect(profileMenuController, &ProfileMenuController::renameRequested, this, &MainWindow::renameCurrentProfile);
    connect(profileMenuController, &ProfileMenuController::deleteRequested, this, &MainWindow::deleteCurrentProfile);
    connect(profileMenuController, &ProfileMenuController::selected, this, &MainWindow::requestProfileSelection);
    connect(profileMenuController, &ProfileMenuController::quickConnectRequested, this, [this](const QString &id) {
        if (QApplication::activeModalWidget() || !ui->pushButton1->isEnabled()) return;
        if (!switchProfile(id)) { showNotification("切换失败", "无法读取所选配置。"); return; }
        if (!connectionUiController->selectedProfileIsConnected()) ui->pushButton1->click();
    });
    refreshProfileMenu();
}

void MainWindow::refreshProfileMenu()
{
    profileMenuController->refresh();
}

void MainWindow::requestProfileSelection(
    const QString &profileId, bool edit, bool overrideTarget
)
{
    if (QApplication::activeModalWidget())
    {
        refreshProfileMenu();
        return;
    }
    const bool current = overrideTarget
        ? profileService->usesOverrideConfiguration()
        : !profileService->usesOverrideConfiguration() && profileId == currentProfileId;
    if (current && !edit)
    {
        refreshProfileMenu();
        return;
    }
    if (!overrideTarget && !switchProfile(profileId))
    {
        QMessageBox::warning(this, "切换失败", "无法切换到所选配置。");
        refreshProfileMenu();
        return;
    }
    if (edit)
    {
        if (settingWindow)
        {
            settingWindow->raise();
            settingWindow->activateWindow();
        }
        else
            ui->settingAction->trigger();
    }
}

bool MainWindow::switchProfile(const QString &profileId)
{
    if (!profileService->usesOverrideConfiguration()
        && profileId == currentProfileId)
    {
        return true;
    }

    if (settingWindow != nullptr)
    {
        SettingWindow *previousWindow = settingWindow;
        settingWindow = nullptr;
        previousWindow->close();
    }

    if (!profileService->switchTo(profileId))
    {
        refreshProfileMenu();
        return false;
    }
    settings = profileService->settings();
    if (connectionUiController != nullptr)
        connectionUiController->profileSelectionChanged();
    else
        authenticationDialogs->setSettings(settings);
    currentProfileId = profileService->currentProfileId();

    upgradeSettings();
    updateVersionInfo();
    if (!connectionSession->isActive())
    {
        resetZjuConnectUi();
        clearLog();
    }
    else
    {
        updateConnectionState(connectionSession->state());
        updateProfileSummary();
    }
    refreshProfileMenu();

    qInfo().noquote() << "已切换到配置：" + currentProfileId;
    return true;
}

void MainWindow::createProfile()
{
    if (connectionSession != nullptr && connectionSession->isActive())
    {
        QMessageBox::warning(this, "新建失败", "请先断开 VPN 连接，再新建配置。");
        return;
    }

    bool ok = false;
    const QString name = QInputDialog::getText(
        this, "新建 VPN 配置", "请输入配置名称：", QLineEdit::Normal, "", &ok
    ).trimmed();
    if (!ok)
        return;
    const QString normalizedName = profileService->normalizeProfileId(name);
    if (normalizedName.isEmpty() || normalizedName.compare("state", Qt::CaseInsensitive) == 0)
    {
        QMessageBox::warning(this, "名称无效", "请输入有效的配置名称，且不要使用“state”。");
        return;
    }

    QTemporaryDir directory;
    if (!directory.isValid())
    {
        QMessageBox::critical(this, "创建失败", "无法准备新配置。");
        return;
    }
    QSettings initial(directory.filePath("profile.ini"), QSettings::IniFormat);
    DefaultSettings::reset(initial);
    initial.setValue("ZJUConnect/ServerAddress", "");
    ConfigurationGuideDialog guide(this, &initial);
    if (guide.exec() != QDialog::Accepted)
        return;
    if (connectionSession->isActive())
    {
        QMessageBox::warning(this, "创建失败", "请先断开 VPN 连接，再新建配置。");
        return;
    }
    if (settingWindow)
        settingWindow->close();

    const QString newProfileId = profileService->createAndSwitch(normalizedName, false);
    if (newProfileId.isEmpty())
    {
        QMessageBox::critical(this, "创建失败", "无法创建新配置。");
        return;
    }
    settings = profileService->settings();
    currentProfileId = profileService->currentProfileId();
    authenticationDialogs->setSettings(settings);
    DefaultSettings::reset(*settings);
    settings->setValue("ZJUConnect/ServerAddress", "");
    ApplicationPaths::clearClientData(currentProfileId);
    const bool saved = guide.applyTo(*settings);
    updateVersionInfo();
    resetZjuConnectUi();
    clearLog();
    refreshProfileMenu();
    if (!saved)
    {
        QMessageBox::warning(this, "保存失败", "已创建空配置。请检查钥匙串和配置文件权限，然后重新运行配置引导。");
        return;
    }
    qInfo().noquote() << "已创建 VPN 配置：" + newProfileId;
}

void MainWindow::openConfigurationGuide()
{
    if (!profileService->hasSelectedProfile())
    {
        createProfile();
        return;
    }
    if (connectionSession != nullptr && connectionSession->isActive())
    {
        QMessageBox::warning(
            this,
            "无法修改配置",
            "请先断开 VPN 连接，再使用配置引导。"
        );
        return;
    }

    if (settingWindow != nullptr)
    {
        settingWindow->close();
    }

    const QString oldServerAddress =
        settings->value("ZJUConnect/ServerAddress").toString();
    const int oldServerPort =
        settings->value("ZJUConnect/ServerPort").toInt();
    const QString oldProtocol =
        settings->value("ZJUConnect/Protocol").toString();
    const QString oldAuthType =
        settings->value("ZJUConnect/AuthType").toString();
    const QString oldEasyConnectAuthType =
        settings->value("ZJUConnect/EasyConnectAuthType").toString();
    const QString oldLoginDomain =
        settings->value("ZJUConnect/LoginDomain").toString();
    const QString oldLoginUrl =
        settings->value("ZJUConnect/LoginURL").toString();
    const QStringList credentialKeys{
        ProfileSecrets::reference,
        "Credential/Username", "Credential/Password", "Credential/TOTPSecret",
        "Credential/CertFile", "Credential/CertPassword",
        "ZJUConnect/PhoneCountryCode", "ZJUConnect/PhoneNumber"
    };
    QVariantList oldCredentials;
    for (const QString &key : credentialKeys)
    {
        oldCredentials.append(settings->value(key));
    }

    ConfigurationGuideDialog guide(this, settings);
    if (guide.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!guide.applyTo(*settings))
    {
        QMessageBox::warning(this, "保存失败", "无法保存凭据，请检查钥匙串和配置文件权限。");
        refreshProfileMenu();
        return;
    }

    bool authenticationSettingsChanged =
        oldServerAddress != settings->value("ZJUConnect/ServerAddress").toString()
        || oldServerPort != settings->value("ZJUConnect/ServerPort").toInt()
        || oldProtocol != settings->value("ZJUConnect/Protocol").toString()
        || oldAuthType != settings->value("ZJUConnect/AuthType").toString()
        || oldEasyConnectAuthType
            != settings->value("ZJUConnect/EasyConnectAuthType").toString()
        || oldLoginDomain != settings->value("ZJUConnect/LoginDomain").toString()
        || oldLoginUrl != settings->value("ZJUConnect/LoginURL").toString();
    for (qsizetype i = 0; i < credentialKeys.size(); ++i)
    {
        authenticationSettingsChanged |= oldCredentials.at(i) != settings->value(credentialKeys.at(i));
    }
    if (authenticationSettingsChanged)
    {
        ApplicationPaths::clearClientData(currentProfileId);
    }

    resetZjuConnectUi();
    clearLog();
    qInfo().noquote() << "已通过配置引导更新当前配置";
}

void MainWindow::promptFirstLaunchGuide()
{
    promptConfigurationGuide(
        "欢迎使用 EZ4Connect Pro",
        "检测到这是首次启动，是否现在配置 VPN 服务器？"
    );
}

void MainWindow::promptConfigurationGuide(
    const QString &windowTitle,
    const QString &text
)
{
    QMessageBox messageBox(this);
    messageBox.setWindowTitle(windowTitle);
    messageBox.setText(text);
    messageBox.setInformativeText(
        "配置引导将协助你选择协议、填写服务器地址、认证方式和登录凭据。"
    );

    QPushButton *startButton = messageBox.addButton(
        "使用配置引导",
        QMessageBox::AcceptRole
    );
    messageBox.addButton("稍后配置", QMessageBox::RejectRole);
    messageBox.setDefaultButton(startButton);
    messageBox.exec();

    if (messageBox.clickedButton() == startButton)
    {
        openConfigurationGuide();
    }
}

void MainWindow::renameCurrentProfile()
{
    if (connectionSession != nullptr && connectionSession->isActive()
        && connectionUiController->selectedProfileIsConnected())
    {
        QMessageBox::warning(this, "重命名失败", "请先断开当前 VPN，再重命名此配置。");
        return;
    }
    bool ok = false;
    QString name = QInputDialog::getText(this, "重命名配置", "请输入新配置名称：", QLineEdit::Normal, currentProfileId, &ok);
    if (!ok)
    {
        return;
    }

    const QString normalizedName = profileService->normalizeProfileId(name);
    if (normalizedName.isEmpty() || normalizedName.compare("state", Qt::CaseInsensitive) == 0)
    {
        QMessageBox::warning(this, "重命名失败", "请输入有效的配置名称，且不要使用“state”。");
        return;
    }
    if (normalizedName == currentProfileId)
    {
        return;
    }
    if (settingWindow != nullptr)
    {
        settingWindow->close();
    }
    const auto previousId = currentProfileId;
    if (!profileService->renameCurrent(normalizedName))
    {
        QMessageBox::warning(this, "重命名失败", "目标配置已存在，或当前配置不可重命名。");
        return;
    }

    currentProfileId = profileService->currentProfileId();
    settings = profileService->settings();
    connectionUiController->profileSelectionChanged();
    updateVersionInfo();
    refreshProfileMenu();
    if (!connectionSession->isActive()) clearLog();
    ApplicationPaths::clearClientData(previousId);
    ApplicationPaths::clearClientData(currentProfileId);
    qInfo().noquote() << "当前配置已重命名为：" + currentProfileId;
}

void MainWindow::deleteCurrentProfile()
{
    if (!profileService->hasSelectedProfile() || profileService->usesOverrideConfiguration())
    {
        QMessageBox::warning(this, "删除失败", "请先选择可管理的配置。");
        return;
    }

    if (connectionSession != nullptr && connectionSession->isActive())
    {
        QMessageBox::warning(this, "删除失败", "请先断开 VPN 连接，再删除配置。");
        return;
    }

    const QString removedProfileId = currentProfileId;
    DeleteProfileDialog dialog(removedProfileId.isEmpty() ? QStringLiteral("旧配置") : removedProfileId, this);
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    if (connectionSession != nullptr && connectionSession->isActive())
    {
        QMessageBox::warning(this, "删除失败", "请先断开 VPN 连接，再删除配置。");
        return;
    }
    if (currentProfileId != removedProfileId || profileService->usesOverrideConfiguration())
    {
        QMessageBox::warning(this, "删除失败", "当前配置已发生变化，请重新选择后再删除。");
        return;
    }
    if (settingWindow != nullptr)
    {
        settingWindow->close();
    }
    const auto keyId = ProfileSecrets::managed(*settings) ? settings->value(ProfileSecrets::reference).toString() : QString();
    if (!profileService->removeCurrentAndSwitchToAnother())
    {
        QMessageBox::warning(this, "删除失败", "无法删除该配置文件。");
        return;
    }

    currentProfileId = profileService->currentProfileId();
    settings = profileService->settings();
    authenticationDialogs->setSettings(settings);
    upgradeSettings();
    updateVersionInfo();
    resetZjuConnectUi();
    clearLog();
    refreshProfileMenu();
    ApplicationPaths::clearClientData(removedProfileId);
    if (!ProfileSecrets::forget(keyId))
        QMessageBox::warning(this, "清理未完成", "已删除配置，但旧凭据仍保留在钥匙串中。");
    qInfo().noquote() << "已删除配置：" + removedProfileId;
}

void MainWindow::upgradeSettings()
{
    const SettingsMigrationAction action = SettingsMigrator::prepare(*settings);
    if (action == SettingsMigrationAction::MigrateAutoStart)
    {
        profileService->migrateAutoStartSetting(
            settings->value("Common/AutoStart", false).toBool()
        );
    }
    else if (action == SettingsMigrationAction::RecommendReset)
    {
        QMessageBox msgBox;
        msgBox.setText("存在配置更新");
        msgBox.setInformativeText("建议恢复默认设置，以使用优化的配置。\n\n是否恢复默认设置？");
        msgBox.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
        msgBox.setDefaultButton(QMessageBox::Cancel);

        const bool reset = msgBox.exec() == QMessageBox::Ok;
        SettingsMigrator::finish(*settings, reset);
        if (reset)
        {
            QMessageBox::information(this, "完成", "已恢复默认设置。");
        }
        return;
    }
    SettingsMigrator::finish(*settings, false);
}
