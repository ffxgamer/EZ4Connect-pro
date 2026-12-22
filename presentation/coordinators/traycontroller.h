#pragma once

#include <QSystemTrayIcon>
#include <QElapsedTimer>
#include <memory>

class ConnectionSession;
class QAction;
class MacOSStatusItem;
class QLabel;
class QMenu;
class QTimer;
class QTcpSocket;

class TrayController : public QObject
{
    Q_OBJECT
public:
    TrayController(QWidget *window, ConnectionSession *session, QLabel *stats);
    ~TrayController() override;

    QAction *connectAction;
    QMenu *profiles;
    QMenu *quickConnect;
    void notify(const QString &title, const QString &message, QSystemTrayIcon::MessageIcon icon);

signals:
    void showRequested();
    void quitRequested();

private:
    void setConnected(bool connected);
    void sample(quint64 received, quint64 sent);
    void refresh();
    void measureLatency();

    ConnectionSession *session;
    QLabel *stats;
    QMenu *menu;
    QAction *summary;
    QTimer *tick;
    QTcpSocket *probe;
    QTimer *timeout;
    QElapsedTimer duration, interval, latency;
    quint64 received = 0, sent = 0;
    qint64 nextProbe = 0;
    QString delay;
#ifdef Q_OS_MACOS
    std::unique_ptr<MacOSStatusItem> status;
#else
    QSystemTrayIcon *icon;
#endif
};
