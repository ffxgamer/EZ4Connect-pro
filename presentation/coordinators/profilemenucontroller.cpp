#include "profilemenucontroller.h"

#include <QHBoxLayout>
#include <QListWidget>
#include <QToolButton>
#include "application/profileservice.h"
#include "presentation/coordinators/traycontroller.h"
#include "ui_mainwindow.h"

ProfileMenuController::ProfileMenuController(QWidget *window, Ui::MainWindow *ui,
                                             ProfileService *profileService, TrayController *tray)
    : QObject(window), ui(ui), profileService(profileService), tray(tray)
{
    ui->profileMenu->addSeparator();
    auto *newProfileAction = ui->profileMenu->addAction("新建配置");
    renameProfileAction = ui->profileMenu->addAction("重命名当前配置");
    deleteProfileAction = ui->profileMenu->addAction("删除当前配置");
    ui->profileMenu->addSeparator();

    connect(newProfileAction, &QAction::triggered, this, &ProfileMenuController::createRequested);
    connect(renameProfileAction, &QAction::triggered, this, &ProfileMenuController::renameRequested);
    connect(deleteProfileAction, &QAction::triggered, this, &ProfileMenuController::deleteRequested);
}

void ProfileMenuController::refresh()
{
    const auto currentProfileId = profileService->currentProfileId();
    for (auto *action : profileActions)
    {
        ui->profileMenu->removeAction(action);
        action->deleteLater();
    }
    profileActions.clear();
    tray->profiles->clear();
    tray->quickConnect->clear();
    QStringList names = profileService->profiles();
    if (profileService->hasLegacyProfile()) names.prepend(QString());
    for (const auto &id : names)
    {
        const QString label = id.isEmpty() ? "旧配置" : id;
        for (auto *menu : {ui->profileMenu, tray->profiles})
        {
            auto *action = menu->addAction(label);
            action->setCheckable(true);
            action->setChecked(!profileService->usesOverrideConfiguration() && id == currentProfileId);
            if (menu == ui->profileMenu) profileActions << action;
            connect(action, &QAction::triggered, this, [this, id]() {
                emit selected(id, false, false);
            }, Qt::QueuedConnection);
        }
        auto *quick = tray->quickConnect->addAction(label);
        connect(quick, &QAction::triggered, this, [this, id]() {
            emit quickConnectRequested(id);
        }, Qt::QueuedConnection);
    }
    tray->quickConnect->setEnabled(!names.isEmpty());

    const bool currentProfileIsManaged =
        profileService->hasSelectedProfile() && !profileService->usesOverrideConfiguration();
    renameProfileAction->setEnabled(currentProfileIsManaged);
    deleteProfileAction->setEnabled(currentProfileIsManaged);
    ui->deleteProfileButton->setEnabled(currentProfileIsManaged);
    ui->renameProfileButton->setEnabled(currentProfileIsManaged);
    const bool hasProfile = profileService->hasSelectedProfile();
    ui->pushButton1->setEnabled(hasProfile);
    tray->connectAction->setEnabled(hasProfile);
    ui->settingAction->setEnabled(hasProfile);
    ui->settingPushButton->setEnabled(hasProfile);

    ui->profileList->clear();
    const auto addRow = [this, currentProfileId](const QString &id, const QString &label, bool overrideTarget)
    {
        auto *item = new QListWidgetItem(ui->profileList);
        auto *row = new QWidget(ui->profileList);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(2, 1, 2, 1);
        layout->setSpacing(4);
        auto *select = new QPushButton(label, row);
        select->setObjectName("profileSelectButton");
        select->setCheckable(true);
        select->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        select->setChecked(overrideTarget
            ? profileService->usesOverrideConfiguration()
            : !profileService->usesOverrideConfiguration() && id == currentProfileId);
        select->setToolTip("切换到 " + label);
        auto *edit = new QToolButton(row);
        edit->setObjectName("profileEditButton");
        edit->setText(QStringLiteral("⚙"));
        edit->setToolTip("修改 " + label);
        edit->setAccessibleName("修改 " + label);
        layout->addWidget(select, 1);
        layout->addWidget(edit);
        item->setSizeHint(row->sizeHint());
        ui->profileList->setItemWidget(item, row);
        connect(select, &QPushButton::clicked, this, [this, id, overrideTarget]()
        {
            emit selected(id, false, overrideTarget);
        });
        connect(edit, &QToolButton::clicked, this, [this, id, overrideTarget]()
        {
            emit selected(id, true, overrideTarget);
        });
    };
    if (profileService->usesOverrideConfiguration())
        addRow(currentProfileId, QStringLiteral("自定义配置"), true);
    if (profileService->hasLegacyProfile())
        addRow(QString(), QStringLiteral("旧配置"), false);
    for (const QString &id : profileService->profiles())
        addRow(id, id, false);
}
