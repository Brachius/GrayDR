#include "tray.h"

#include "mainwindow.h"
#include "clientsettings.h"
#include "defaultvalues.h"
#include "textutils.h"

Tray::Tray(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;

    createTrayIcon();

    connect(trayIcon, SIGNAL(messageClicked()), mainWindow, SLOT(showMaximized()));
    connect(trayIcon, SIGNAL(activated(QSystemTrayIcon::ActivationReason)),
            this, SLOT(iconActivated(QSystemTrayIcon::ActivationReason)));
    // Each character window owns its own tray icon; the hover text must
    // say WHICH character, or several icons are indistinguishable.
    const QString character = mainWindow->getCharacterKey();
    trayIcon->setToolTip(character.isEmpty()
                             ? "GrayDR - " + ClientSettings::instanceId()
                             : character + " - GrayDR");
    trayIcon->show();
}

void Tray::createTrayIcon() {    
    trayIcon = new QSystemTrayIcon(mainWindow);

    trayIconMenu = new QMenu(mainWindow);
    trayIcon->setContextMenu(trayIconMenu);

    trayIcon->setIcon(QIcon(":/window/images/shield.png"));

    this->createActions();

    trayIconMenu->addAction(minimizeAction);
    trayIconMenu->addAction(maximizeAction);
    trayIconMenu->addAction(restoreAction);
    trayIconMenu->addSeparator();
    if(!mainWindow->getCharacterKey().isEmpty()) {
        // Multi-session: this menu controls ONE character. Closing it
        // disconnects that session only; the rest keep running.
        QAction* closeSession = new QAction(
            "Close " + mainWindow->getCharacterKey(), mainWindow);
        connect(closeSession, &QAction::triggered,
                mainWindow, &MainWindow::exitApplication);
        trayIconMenu->addAction(closeSession);
    } else {
        trayIconMenu->addAction(exitAction);
    }
}

void Tray::createActions() {
     minimizeAction = new QAction("Hide to Tray", mainWindow);
     connect(minimizeAction, SIGNAL(triggered()), mainWindow, SLOT(hide()));

     maximizeAction = new QAction("Maximize", mainWindow);
     connect(maximizeAction, SIGNAL(triggered()), mainWindow, SLOT(showMaximized()));

     restoreAction = new QAction("Restore", mainWindow);
     connect(restoreAction, SIGNAL(triggered()), mainWindow, SLOT(restoreWindow()));

     exitAction = new QAction("Exit", mainWindow);
     connect(exitAction, SIGNAL(triggered()), mainWindow, SLOT(exitApplication()));

}

void Tray::showMessage(QString title, QString trayEntry) {
    if(title == DOCK_TITLE_CONVERSATIONS) {
        return;
    }
    TextUtils::htmlToPlain(trayEntry);
    trayIcon->showMessage(title, trayEntry, QSystemTrayIcon::NoIcon, 5 * 1000);
}

void Tray::iconActivated(QSystemTrayIcon::ActivationReason reason) {
    switch (reason) {
    case QSystemTrayIcon::Trigger:
    case QSystemTrayIcon::DoubleClick:
        mainWindow->show();
        mainWindow->raise();
        mainWindow->activateWindow();
        break;
    case QSystemTrayIcon::MiddleClick:
    default:
        ;
    }
}

Tray::~Tray() {
}
