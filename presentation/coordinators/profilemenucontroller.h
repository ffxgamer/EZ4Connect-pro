#pragma once

#include <QObject>

namespace Ui { class MainWindow; }
class ProfileService;
class TrayController;
class QAction;
class QWidget;

class ProfileMenuController : public QObject
{
    Q_OBJECT
public:
    ProfileMenuController(QWidget *window, Ui::MainWindow *ui, ProfileService *profileService, TrayController *tray);
    void refresh();

signals:
    void createRequested();
    void renameRequested();
    void deleteRequested();
    void selected(const QString &id, bool edit, bool external);
    void quickConnectRequested(const QString &id);

private:
    Ui::MainWindow *ui;
    ProfileService *profileService;
    TrayController *tray;
    QList<QAction *> profileActions;
    QAction *renameProfileAction;
    QAction *deleteProfileAction;
};
