#ifndef CONNECTIONSESSION_H
#define CONNECTIONSESSION_H

#include <QObject>
#include <QTimer>

#include "application/coreprocess.h"
#include "core/connectionprofile.h"
#include "core/connectionsessionstate.h"

class ConnectionSession : public QObject
{
Q_OBJECT

public:
    explicit ConnectionSession(CoreProcess *coreProcess, QObject *parent = nullptr);

    bool start(const ConnectionProfile &profile, const ReconnectPolicy &policy);
    void stop();
    void setNetworkAvailable(bool available);
    void networkChanged();
    const ConnectionEndpoint &endpoint() const { return currentProfile.endpoint; }
    void submitInput(const QByteArray &data);
    void cancelInteractiveInput();
    void submitSudoPassword(const QString &password, bool remember);

    ConnectionState state() const;
    ZJU_ERROR error() const;
    bool isActive() const;

signals:
    void stateChanged(ConnectionState state);
    void outputRead(const QString &output);
    void trafficTotals(quint64 received, quint64 sent);
    void graphCaptcha(const QString &graphFile);
    void smsCode(bool showSkipSecondaryAuthOption);
    void totpCode();
    void randCode();
    void radiusCode(bool showSkipSecondaryAuthOption);
    void ssoAuth();
    void askSudoPass();
    void savedSudoPasswordRejected();
    void reconnectScheduled(int delayMs);
    void finished(ZJU_ERROR error);

private:
    void startCore();
    void handleCoreFinished();
    void handleSudoPasswordRequest();

    CoreProcess *coreProcess;
    QTimer reconnectTimer;
    QTimer stableTimer;
    QTimer restartDeadline;
    bool networkAvailable = true;
    bool restartOnRecovery = false;
    ConnectionSessionState sessionState;
    ConnectionProfile currentProfile;
    QString savedSudoPassword;
    bool sudoPasswordSubmitted = false;
};

#endif // CONNECTIONSESSION_H
