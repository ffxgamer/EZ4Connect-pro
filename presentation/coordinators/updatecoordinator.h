#pragma once

#include <QObject>
#include <functional>

class ConnectionUiController;
class MainWindowCoordinator;
class QWidget;

class UpdateCoordinator : public QObject
{
    Q_OBJECT
public:
    explicit UpdateCoordinator(QWidget *window, MainWindowCoordinator *services,
                               ConnectionUiController *connectionUi);
    void check();
    void resume(const QString &version, const QString &error,
                const std::function<bool(const QString &)> &switchProfile);
signals:
    void quitRequested();
    void connectRequested();

private:
    QWidget *window;
    MainWindowCoordinator *services;
    ConnectionUiController *connectionUi;
};
