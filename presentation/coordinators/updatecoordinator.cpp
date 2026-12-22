#include "updatecoordinator.h"

#include <QApplication>
#include <QEventLoop>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>

#include "application/commandlineoptions.h"
#include "application/connectionsession.h"
#include "application/profileservice.h"
#include "application/systemproxysession.h"
#include "application/updaterestartstate.h"
#include "infrastructure/update/updatechecker.h"
#include "presentation/coordinators/connectionuicontroller.h"
#include "presentation/dialogs/updatedialog/updatedialog.h"
#include "presentation/main/mainwindowcoordinator.h"

UpdateCoordinator::UpdateCoordinator(QWidget *window, MainWindowCoordinator *services,
                                     ConnectionUiController *connectionUi)
    : QObject(window), window(window), services(services), connectionUi(connectionUi)
{
}

void UpdateCoordinator::check()
{
#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
    UpdateDialog dialog([this]() -> std::optional<QString>
    {
        auto *systemProxySession = services->systemProxy();
        auto *connectionSession = services->connection();
        auto *profileService = services->profiles();
        if (systemProxySession->isBusy())
        {
            QEventLoop loop;
            QTimer timeout;
            timeout.setSingleShot(true);
            connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
            connect(systemProxySession, &SystemProxySession::busyChanged, &loop,
                    [&loop](bool busy) { if (!busy) loop.quit(); });
            timeout.start(15000);
            loop.exec();
            if (systemProxySession->isBusy()) return std::nullopt;
        }
        if (systemProxySession->requiresCleanup() && !systemProxySession->isEnabled()) return std::nullopt;
        if (!connectionSession->isActive()) return QString();
        const QString id = connectionUi->connectedProfileId();
        const QString path = connectionUi->connectedConfigPath();
        if (path.isEmpty()) return std::nullopt;
        return UpdateRestartState{id, path, !profileService->matchesManagedProfile(id, path),
                                  systemProxySession->isEnabled()}.encode();
    }, [this]() { emit quitRequested(); }, window);
    QTimer::singleShot(0, &dialog, &UpdateDialog::checkForUpdates);
    dialog.exec();
#else
    services->updates()->check();
#endif
}

void UpdateCoordinator::resume(const QString &updatedVersion, const QString &updateError,
                               const std::function<bool(const QString &)> &switchProfile)
{
    const auto resumeState = UpdateRestartState::decode(
        CommandLineOptions::value(QCoreApplication::arguments(), "--resume-vpn"));
    QTimer::singleShot(0, this, [this, resumeState, updatedVersion, updateError, switchProfile]()
        {
            auto *profileService = services->profiles();
            if (resumeState)
            {
                const bool exists = QFileInfo::exists(resumeState->configPath);
                const bool selected = resumeState->externalConfig
                    ? profileService->usesOverrideConfiguration()
                    : switchProfile(resumeState->profileId);
                if (exists && selected
                    && QFileInfo(profileService->settings()->fileName()).absoluteFilePath()
                        == QFileInfo(resumeState->configPath).absoluteFilePath())
                {
                    connectionUi->restoreProxyOnNextConnection(resumeState->restoreSystemProxy);
                    emit connectRequested();
                }
                else
                {
                    qWarning().noquote() << "更新后无法恢复 VPN：原配置不存在或已发生变化。";
                }
            }
            if (!updateError.isEmpty())
                QMessageBox::warning(window, "更新失败", updateError);
            else if (updatedVersion != QApplication::applicationVersion())
                QMessageBox::warning(window, "更新未完成", "启动版本与更新版本不一致，请检查安装包。");
            else
                qInfo().noquote() << "已成功更新至版本 " + updatedVersion + "。";
        });
}
