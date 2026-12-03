#ifndef EXPWINDOW_H
#define EXPWINDOW_H

#include <QObject>
#include <QDockWidget>
#include <QTextEdit>
#include <QMap>

#include "windowinterface.h"

class MainWindow;
class WindowFacade;
class GridWriterThread;
class GameDataContainer;
class GeneralSettings;
class Snapshot;
class ContextMenu;
class QAction;

typedef QMap<QString, QString> GridItems;

class ExperienceTextWindow : public QTextEdit, public WindowInterface {
public:
    explicit ExperienceTextWindow(QString title, QWidget *parent = 0);
    ~ExperienceTextWindow();

    QColor getBgColor();
    QColor getTextColor();
    QTextDocument* getDocument();
    QString getObjectName();
    QPlainTextEdit* getMainWindow();

    void setAppend(bool append);
    bool append();
    void setStream(bool stream);
    bool stream();

    void reloadSettings();

protected:
    void contextMenuEvent(QContextMenuEvent* event);

private:
    void buildContextMenu();
    void copySelected();
    void saveAsHtml();
    void changeAppearance();
    void selectFont();
    void clearFont();

    MainWindow* mainWindow;
    WindowFacade* windowFacade;
    GeneralSettings* settings;
    Snapshot* snapshot;
    ContextMenu* menu;
    QAction* appearanceAct;
    QAction* copyAct;
    QAction* selectAct;
    QAction* saveAct;
    QAction* clearAct;
    QAction* fontAct;
    QAction* clearFontAct;
    QString windowId;
    bool appendEnabled;
    bool streamEnabled;
};

class QTimer;

class ExpWindow : public QObject {
    Q_OBJECT

public:
    ExpWindow(QObject *parent = 0);
    ~ExpWindow();

    QDockWidget* getDockWidget();

private:
    MainWindow* mainWindow;
    WindowFacade* windowFacade;
    ExperienceTextWindow* window;
    GridWriterThread* writer;
    GameDataContainer* gameDataContainer;

    QDockWidget* dock;
    GridItems currentItems;

    // Profiler-convicted hotspot (2026-08-26): every exp pulse rebuilt
    // and re-laid-out the full skill table (~26ms each on the GUI
    // thread). Pulses coalesce into one rebuild per interval, and a
    // rebuild whose rendered output is unchanged is skipped entirely.
    QTimer* rebuildTimer;
    QString lastRenderedHtml;
    QString lastRenderedStyle;

    void refresh();
    void scheduleRebuild();

public slots:
    void write(QString name, QString text);
    void writeExpWindow(GridItems items);
    void renderNow();
};

#endif // EXPWINDOW_H
