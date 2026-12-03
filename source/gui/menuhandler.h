#ifndef MENUHANDLER_H
#define MENUHANDLER_H

#include <QObject>
#include <QAction>
#include <QDebug>
#include <QMenu>

class ConnectWizard;
class MainWindow;
class HighlightDialog;
class AppearanceDialog;
class AlterDialog;
class AboutDialog;
class ProfileAddDialog;
class ClientSettings;
class WindowFacade;

// Help > User Guide: the GrayDR manual (Brachius 2026-10-10), built by the
// Engine Lab Tool's build-manual from the settings sheets and pushed to
// github.com/Brachius/GrayDRmanual on every finalize-package.
#define USER_GUIDE_URL "https://brachius.github.io/GrayDRmanual/"

class MenuHandler : public QObject {
    Q_OBJECT

public:
    MenuHandler(QObject *parent = 0);
    ~MenuHandler();

    void openConnectDialog();
    void openAppearanceDialog();

private:
    MainWindow* mainWindow;
    ClientSettings* clientSettings;

    ConnectWizard* connectWizard;
    HighlightDialog* highlightDialog;
    AlterDialog* alterDialog;
    AppearanceDialog* appearanceDialog;
    AboutDialog* aboutDialog;
    ProfileAddDialog* profileAddDialog;
    WindowFacade* windowFacade;

    QMenu* profilesMenu;
    QAction* action;

    bool menuReady;

    void loadWindowMenu();

public slots:
    void menuTriggered(QAction*);
    void menuHovered(QAction*);
    void setMenuReady();
    void profileTriggered(QAction* action);
    void loadProfilesMenu();    
    void reloadSettings();
    void lockWindows(QAction* action);
};

#endif // MENUHANDLER_H
