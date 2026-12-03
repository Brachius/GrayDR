#include "menuhandler.h"

#include "mainwindow.h"
#include "windowfacade.h"
#include "connectwizard.h"
#include "text/highlight/highlightdialog.h"
#include "text/alter/alterdialog.h"
#include "appearancedialog.h"
#include "aboutdialog.h"
#include "profileadddialog.h"
#include "clientsettings.h"
#include "tcpclient.h"
#include "session.h"
#include "configurationstudiomanager.h"
#include "../engine/enginesession.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>

MenuHandler::MenuHandler(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    clientSettings = ClientSettings::getInstance();

    connectWizard = new ConnectWizard(qobject_cast<QWidget *>(parent));
    highlightDialog = new HighlightDialog(qobject_cast<QWidget *>(parent));
    alterDialog = new AlterDialog(qobject_cast<QWidget *>(parent));
    appearanceDialog = new AppearanceDialog(qobject_cast<QWidget *>(parent));
    aboutDialog = new AboutDialog(qobject_cast<QWidget *>(parent));
    
    profileAddDialog = new ProfileAddDialog();

    windowFacade = mainWindow->getWindowFacade();

    connect(profileAddDialog, SIGNAL(updateMenu()), this, SLOT(loadProfilesMenu()));

    connect(mainWindow, SIGNAL(profileChanged()), this, SLOT(reloadSettings()));
    connect(mainWindow, SIGNAL(profileChanged()), appearanceDialog, SLOT(reloadSettings()));
    this->loadWindowMenu();

    menuReady = true;
}

void MenuHandler::openConnectDialog() {
    connectWizard->show();
}

void MenuHandler::openAppearanceDialog() {
    appearanceDialog->show();
}

void MenuHandler::reloadSettings() {
    alterDialog->updateSettings();

    highlightDialog->updateSettings();
    highlightDialog->loadSettings();

    this->loadProfilesMenu();
}

void MenuHandler::menuTriggered(QAction* action) {
    if(action->objectName() == "actionConnect") {
        connectWizard->show();
    } else if(action->objectName() == "actionConnectFromSal") {
        const QString salPath = QFileDialog::getOpenFileName(
                    mainWindow,
                    tr("Connect from Simutronics launch file"),
                    QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
                    tr("Simutronics launch files (*.sal);;All files (*)"));
        if(salPath.isEmpty()) return;

        QSettings salSettings(salPath, QSettings::IniFormat);
        const QString host = salSettings.value("GAMEHOST").toString().trimmed();
        const QString port = salSettings.value("GAMEPORT").toString().trimmed();
        const QString key = salSettings.value("KEY").toString().trimmed();
        bool portOk = false;
        const int portNumber = port.toInt(&portOk);

        if(salSettings.status() != QSettings::NoError || host.isEmpty() || key.isEmpty()
                || !portOk || portNumber < 1 || portNumber > 65535) {
            QMessageBox::warning(
                        mainWindow,
                        tr("Invalid launch file"),
                        tr("GrayDR could not read a valid GAMEHOST, GAMEPORT, and KEY from that SAL file."));
            return;
        }

        mainWindow->getTcpClient()->connectToLich(host, port, key);
    } else if(action->objectName() == "actionRun_Engine_Lua") {
        const QString engineScriptDirectory =
                    QDir(QCoreApplication::applicationDirPath()).filePath("scripts");
        // Always show the picker (starting where the user last was):
        // silently re-running the previous script was a trap.
        QString startDirectory = engineScriptDirectory;
        const QString lastPath = clientSettings->getParameter(
                    "EngineLua/lastPath", "").toString();
        if (!lastPath.isEmpty() && QFileInfo::exists(lastPath)) {
            startDirectory = QFileInfo(lastPath).absolutePath();
        }
        const QString path = QFileDialog::getOpenFileName(
                    mainWindow,
                    tr("Run Engine Lua script"),
                    startDirectory,
                    tr("Lua scripts (*.lua);;All files (*)"));
        if(path.isEmpty()) return;

        clientSettings->setParameter("EngineLua/lastPath", path);

        // Run on the engine session's thread; the outcome message hops
        // back to the GUI. Direct calls both ways while everything still
        // shares the GUI thread.
        GrayEngine::EngineSession* engine =
            mainWindow->getSession()->getEngineSession();
        MainWindow* window = mainWindow;
        QMetaObject::invokeMethod(engine, [engine, window, path]() {
            QString error;
            const bool started = engine->runScript(path, &error);
            QMetaObject::invokeMethod(window, [window, started, error, path]() {
                if (!started) {
                    window->getWindowFacade()->writeGameWindow(
                        tr("<br><font color=\"#cc3333\">Engine Lua error: %1</font><br>")
                        .arg(error.toHtmlEscaped()).toLocal8Bit());
                    return;
                }
                window->getWindowFacade()->writeGameWindow(
                    tr("<br><font color=\"#6699cc\">Engine Lua started: %1</font><br>")
                    .arg(QFileInfo(path).fileName().toHtmlEscaped()).toLocal8Bit());
            });
        });
    } else if(action->objectName() == "actionStop_Engine_Lua") {
        GrayEngine::EngineSession* engine =
            mainWindow->getSession()->getEngineSession();
        QMetaObject::invokeMethod(engine, [engine]() { engine->stopScript(); });
        mainWindow->getWindowFacade()->writeGameWindow(
                    tr("<br><font color=\"#6699cc\">Engine Lua stopped.</font><br>").toLocal8Bit());
    } else if (action->objectName() == "actionDisconnect") {
        mainWindow->getTcpClient()->disconnectFromServer();
    } else if(action->objectName() == "actionText_Highlight") {
        highlightDialog->show();
    } else if (action->objectName() == "actionSubstitute") {
        alterDialog->show();
    } else if (action->objectName() == "actionAppearance") {
        appearanceDialog->show();
    } else if (action->objectName() == "actionEngine_Configuration") {
        mainWindow->openConfigurationStudio();
    } else if(action->objectName() == "actionExit") {
        mainWindow->exitApplication();
    } else if(action->objectName() == "actionAbout") {
        aboutDialog->show();
    } else if(action->objectName() == "actionCreate_new_profile") {
        profileAddDialog->show();
    } else if(action->objectName() == "actionReference_Manual") {
        QDesktopServices::openUrl(QUrl(USER_GUIDE_URL));
    } else if(action->objectName() == "actionWindowSave") {
        mainWindow->saveWindow();        
    } else if(action->objectName() == "actionLockWindows") {
        this->lockWindows(action);
    }
}

void MenuHandler::menuHovered(QAction* action) {
    if(action->objectName() == "actionLoad_profile") {
        if(menuReady) {
            QTimer::singleShot(5000, this, SLOT(setMenuReady()));
            this->loadProfilesMenu();
            menuReady = false;
        }
    }
}

void MenuHandler::setMenuReady() {
    menuReady = true;
}

void MenuHandler::profileTriggered(QAction* action) {
    if(action->isChecked()) {
        QPair<QString, QString> profile = action->data().value<QPair<QString, QString>>();
        mainWindow->updateProfileSettings(profile.second, profile.first);
    } else {
        mainWindow->updateProfileSettings("", "");
    }    
    this->loadProfilesMenu();
}

void MenuHandler::lockWindows(QAction* action) {
    if(action->isChecked()) {
        mainWindow->getWindowFacade()->lockWindows();
    } else {
        mainWindow->getWindowFacade()->unlockWindows();
    }
    clientSettings->setParameter("Window/lock", action->isChecked());
}

void MenuHandler::loadProfilesMenu() {
    QList<QPair<QString, QStringList>> profiles;

    QDir dir(QApplication::applicationDirPath() + "/profiles");
    profiles << qMakePair(QString("L"), dir.entryList(QDir::NoDotAndDotDot | QDir::Dirs, QDir::Name));

    QDir homeDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/profiles");
    profiles << qMakePair(QString("H"), homeDir.entryList(QDir::NoDotAndDotDot | QDir::Dirs, QDir::Name));

    profilesMenu = new QMenu(mainWindow);

    QString currentName = clientSettings->getParameter("Profile/name", "").toString();
    QString currentType = clientSettings->getParameter("Profile/type", "").toString();

    QPair<QString, QStringList> profile;
    foreach(profile, profiles) {
        QString type = profile.first;

        foreach(QString name, profile.second) {
            action = new QAction(name + " (" + type + ")", profilesMenu);
            action->setCheckable(true);
            action->setData(QVariant::fromValue(qMakePair(type, name)));

            if(currentName == name && currentType == type) {
                action->setChecked(true);
            }
            profilesMenu->addAction(action);
        }
    }

    mainWindow->insertProfilesMenu(profilesMenu);

    connect(profilesMenu, SIGNAL(triggered(QAction*)), this, SLOT(profileTriggered(QAction*)));
}

void MenuHandler::loadWindowMenu() {
   mainWindow->setWindowLocked(clientSettings->getParameter("Window/lock", false).toBool());
}

MenuHandler::~MenuHandler() {
    delete appearanceDialog;
    delete highlightDialog;
    delete alterDialog;
    delete aboutDialog;
    delete profileAddDialog;
    delete profilesMenu;
}
