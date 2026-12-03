#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QtGui>
#include <QtXml>
#include <QPointer>
#include <QReadWriteLock>

QT_BEGIN_NAMESPACE
class QAction;
class QListWidget;
class QMenu;
class QTextEdit;
class QTextBrowser;
class QTextLine;
class QStringList;
class QVBoxLayout;
QT_END_NAMESPACE

namespace Ui {
    class MainWindow;
}

class WindowFacade;
class TcpClient;
class Toolbar;
class GameWindow;
class CommandLine;
class MenuHandler;
class TimerBar;
class GeneralSettings;
class Tray;
class ClientSettings;
class Session;
class GameWindow;
class GrayTitleBar;
class GameDataContainer;
class ConfigurationStudioManager;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // windowKey names a per-character window: it selects the settings
    // prefix for geometry/layout and the window title. Empty = the
    // classic single-window behavior.
    MainWindow(QWidget *parent = 0, const QString& windowKey = QString());
    ~MainWindow();

    void addDockWidgetMainWindow(Qt::DockWidgetArea, QDockWidget*);
    void removeDockWidgetMainWindow(QDockWidget* dock);
    void addWindowMenuAction(QAction* action);
    void addWidgetMainLayout(QWidget*);
    QAction* addToolbarWidget(QWidget*);
    void insertProfilesMenu(QMenu*);

    void setWindowLocked(bool enabled);

    void setToolbarAllowedAreas(Qt::ToolBarAreas);
    void moveMainToolbarToBottom();
    void toggleFullScreen();
    void toggleMaximized();
    void updateProfileSettings(QString, QString);        
    void openConnectDialog();
    void openConnection(QString host, QString port, QString key);
    void openLocalConnection(QString port);
    void openAppearanceDialog();
    void openConfigurationStudio();
    void saveWindow();

    void restoreLayout(QString state);
    void saveLayout();

    void enableConnectButton(bool enabled);

    MenuHandler* getMenuHandler();
    WindowFacade* getWindowFacade();
    Toolbar* getToolbar();
    TcpClient* getTcpClient();
    Session* getSession();
    CommandLine* getCommandLine();
    TimerBar* getTimerBar();
    Tray* getTray();
    ConfigurationStudioManager* getConfigurationStudioManager();
    GameDataContainer* getGameDataContainer() { return gameDataContainer; }
    // Character this window belongs to; empty in classic single-window
    // mode.
    QString getCharacterKey() const { return characterKey; }
    // True once Exit / Close Session asked this window to go away.
    bool closingRequested() const { return exitRequested || forceClose; }
    // Game socket state of this window's session.
    bool isGameConnected() const;
    
public:
    static bool DEBUG;

private:
    Ui::MainWindow* ui;
    QWidget* mainWidget;
    QVBoxLayout* mainWidgetLayout;
    struct {
        Qt::WindowFlags mainWidgetWindowFlags;
    } distractionFreeModeParams;
    WindowFacade* windowFacade;
    Toolbar* toolBar;
    Session* session;
    ClientSettings* settings;
    GeneralSettings* generalSettings;
    CommandLine* cmdLine;
    MenuHandler* menuHandler;
    Tray* tray;
    TimerBar* timerBar;
    GrayTitleBar* grayTitleBar;
    GameDataContainer* gameDataContainer = nullptr;
    ConfigurationStudioManager* configurationStudioManager;
    QString windowSettingsPrefix;
    QString characterKey;
    // Latest guild published by the engine's INFO parse (empty until
    // observed); replaces direct SessionState reads from GUI code.
    QString observedGuild;
    QPointer<QDockWidget> pendingRedockedDock;
    bool exitRequested;
    bool forceClose = false;
    bool lastNonMinimizedMaximized;
    bool edgeResizeActive;
    bool edgeResizeCursorSet;
    Qt::Edges edgeResizeEdges;
    QPoint edgeResizeStartPosition;
    QRect edgeResizeStartGeometry;

    QReadWriteLock lock;

    void initSettings();
    void loadClient();
    void appSetup();

protected:
    void closeEvent(QCloseEvent*);
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& eventType, void* message, long* result) override;
#endif

signals:
    void profileChanged();
    void writeMainWindow(QByteArray);

public slots:
    void setMainTitle(QString);
    void handleAppMessage(const QString&);
    void reloadSettings();
    void toggleDistractionFreeMode();
    void restoreWindow();
    void dockTopLevelChanged(bool floating);
    void repairRedockedDock();
    void exitApplication();
    // Really close this window (bypasses hide-to-tray). Used by the
    // tray's Close Session action and by session disconnect.
    void forceCloseWindow();
    void onSessionDisconnected();
};

#endif // MAINWINDOW_H
