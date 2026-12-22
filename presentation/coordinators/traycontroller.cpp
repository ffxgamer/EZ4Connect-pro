#include "traycontroller.h"
#include "application/connectionsession.h"
#ifdef Q_OS_MACOS
#include "presentation/main/macosstatusitem.h"
#endif

#include <QApplication>
#include <QCursor>
#include <QLabel>
#include <QMenu>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QTimer>

namespace
{
QString amount(double bytes)
{
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    int i = 0;
    while (bytes >= 1024 && i < 4) { bytes /= 1024; ++i; }
    return QString::number(bytes, 'f', i && bytes < 10 ? 1 : 0) + " " + units[i];
}
}

TrayController::TrayController(QWidget *window, ConnectionSession *session, QLabel *stats)
    : QObject(window), session(session), stats(stats), menu(new QMenu(window)),
      tick(new QTimer(this)), probe(new QTcpSocket(this)), timeout(new QTimer(this))
{
    summary = menu->addAction("尚未连接");
    summary->setEnabled(false);
    menu->addSeparator();
    connectAction = menu->addAction("连接服务器");
    quickConnect = menu->addMenu("切换并连接");
    profiles = menu->addMenu("配置选择");
    menu->addSeparator();
    menu->addAction("显示主界面", this, &TrayController::showRequested);
    menu->addAction("退出 " + QApplication::applicationDisplayName(), this, &TrayController::quitRequested);
#ifdef Q_OS_MACOS
    status = std::make_unique<MacOSStatusItem>(
        [this]() { menu->popup(QCursor::pos()); }, [this]() { emit showRequested(); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this, window](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && window->isHidden() && !menu->isVisible()
            && !QApplication::activeModalWidget()) emit showRequested();
    });
#else
    icon = new QSystemTrayIcon(QIcon(":/resource/icon.png"), this);
    icon->setToolTip(QApplication::applicationDisplayName());
    icon->setContextMenu(menu);
    connect(icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason != QSystemTrayIcon::Context) emit showRequested();
    });
    connect(icon, &QSystemTrayIcon::messageClicked, this, &TrayController::showRequested);
    icon->show();
#endif
    stats->setToolTip("本次 VPN 连接时长、累计下载和上传。延迟为到当前服务器的 TCP 建连耗时，每分钟测量一次，包含域名解析。");
    connect(session, &ConnectionSession::stateChanged, this, [this](ConnectionState state) {
        setConnected(state == ConnectionState::Running);
        if (!duration.isValid())
            summary->setText(this->session->isActive() ? "连接状态更新中…" : "尚未连接");
    });
    connect(session, &ConnectionSession::trafficTotals, this, &TrayController::sample);
    connect(tick, &QTimer::timeout, this, &TrayController::refresh);
    probe->setProxy(QNetworkProxy::NoProxy);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, this, [this]() { probe->abort(); delay = "超时"; });
    connect(probe, &QTcpSocket::connected, this, [this]() {
        timeout->stop();
        delay = QString::number(latency.elapsed()) + " ms";
        probe->abort();
    });
    connect(probe, &QTcpSocket::errorOccurred, this, [this]() {
        timeout->stop();
        delay = "--";
    });
    setConnected(false);
}

TrayController::~TrayController() = default;

void TrayController::notify(const QString &title, const QString &message, QSystemTrayIcon::MessageIcon type)
{
#ifdef Q_OS_MACOS
    Q_UNUSED(type);
    status->notify(title, message);
#else
    icon->showMessage(title, message, type, 10000);
#endif
}

void TrayController::setConnected(bool connected)
{
    if (connected && duration.isValid()) return;
    timeout->stop();
    probe->abort();
    tick->stop();
    interval.invalidate();
    duration.invalidate();
    received = sent = 0;
    nextProbe = 0;
    delay = "--";
    stats->setVisible(connected);
#ifdef Q_OS_MACOS
    const QString placeholder = connected ? "--" : "0 B/s";
    status->update(connected, placeholder, placeholder);
#endif
    if (connected)
    {
        duration.start();
        refresh();
        tick->start(1000);
    }
}

void TrayController::sample(quint64 down, quint64 up)
{
    if (!duration.isValid()) return;
#ifdef Q_OS_MACOS
    if (interval.isValid() && interval.elapsed() > 0 && down >= received && up >= sent)
    {
        const double scale = 1000.0 / qMax<qint64>(1, interval.elapsed());
        status->update(true, amount((down - received) * scale) + "/s", amount((up - sent) * scale) + "/s");
    }
#endif
    received = down;
    sent = up;
    interval.restart();
}

void TrayController::refresh()
{
    if (!duration.isValid()) return;
    const qint64 seconds = duration.elapsed() / 1000;
    if (seconds >= nextProbe)
    {
        measureLatency();
        nextProbe = seconds + 60;
    }
    const QString text = QString("%1:%2:%3   ↓ %4   ↑ %5   TCP %6")
        .arg(seconds / 3600, 2, 10, QChar('0')).arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0')).arg(amount(received), amount(sent), delay);
    stats->setText(text);
    summary->setText(text);
#ifdef Q_OS_MACOS
    if (interval.isValid() && interval.elapsed() > 3500)
    {
        interval.invalidate();
        status->update(true, "--", "--");
    }
#endif
}

void TrayController::measureLatency()
{
    const auto &endpoint = session->endpoint();
    if (endpoint.server.isEmpty() || endpoint.port < 1 || endpoint.port > 65535) return;
    latency.start();
    timeout->start(5000);
    probe->connectToHost(endpoint.server, quint16(endpoint.port));
}
