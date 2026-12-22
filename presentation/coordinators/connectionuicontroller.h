#ifndef CONNECTIONUICONTROLLER_H
#define CONNECTIONUICONTROLLER_H

#include <QObject>
#include <QElapsedTimer>
#include <QSettings>
#include <optional>
#include <QSystemTrayIcon>

#include <functional>
#include <memory>

#include "core/connectionerror.h"
#include "infrastructure/settings/profilesecrets.h"

class QAction;
class ApplicationLogger;
class AuthDialogCoordinator;
class ConnectionSession;
class QPushButton;
class SystemProxySession;
class QWidget;

class ConnectionUiController : public QObject
{
    Q_OBJECT

public:
    using SettingsProvider = std::function<QSettings *()>;
    using ProfileIdProvider = std::function<QString()>;
    using NotificationHandler = std::function<void(
        const QString &title,
        const QString &content,
        QSystemTrayIcon::MessageIcon icon
    )>;

    ConnectionUiController(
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
        QObject *parent = nullptr
    );

    void profileSelectionChanged();
    bool selectedProfileIsConnected() const;
    QString connectedProfileName() const;
    QString connectedProfileId() const;
    QString connectedConfigPath() const;
    void restoreProxyOnNextConnection(bool enabled);

signals:
    void unexpectedDisconnection(const QString &message);

private:
    void handleConnectClicked();
    void handleProxyClicked();
    void enableProxy();
    std::optional<ProfileSecrets> readCredentials();
    void startConnection(const ProfileSecrets &credentials, const QString &phone = QString());
    void showConnectionError(ZJU_ERROR error);
    QSettings *settings() const;
    QSettings *connectionSettings() const;
    void finishProfileSwitch(const QString &requestedPath);

    QWidget *parentWidget;
    QPushButton *connectButton;
    QPushButton *proxyButton;
    QAction *trayConnectAction;
    ConnectionSession *connectionSession;
    SystemProxySession *systemProxySession;
    AuthDialogCoordinator *authenticationDialogs;
    SettingsProvider settingsProvider;
    ProfileIdProvider profileIdProvider;
    NotificationHandler notificationHandler;
    std::unique_ptr<QSettings> activeSettings;
    QString activeProfileId;
    std::optional<bool> restoreProxyAfterUpdate;
    QString restoreProxyConfigPath;
    QElapsedTimer reconnectNoticeTimer;
    quint64 connectionGeneration = 0;
    bool enableProxyWhenReady = false;
    bool switchingConnection = false;
};

#endif // CONNECTIONUICONTROLLER_H
