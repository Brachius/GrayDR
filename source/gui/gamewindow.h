#ifndef GAMEWINDOW_H
#define GAMEWINDOW_H

#include <QPlainTextEdit>
#include <QMouseEvent>
#include <QResizeEvent>

#include "session.h"
#include "windowinterface.h"

class MainWindow;
class WindowFacade;
class Snapshot;
class Compass;
class GeneralSettings;
class ContextMenu;
class Session;

class GameWindow : public QPlainTextEdit, public WindowInterface {
    Q_OBJECT

public:
    explicit GameWindow(QWidget *parent = 0);
    ~GameWindow();

    QColor getBgColor();
    QColor getTextColor();
    QTextDocument* getDocument();
    QString getObjectName();
    QPlainTextEdit* getMainWindow();

    void setAppend(bool append);
    bool append();

    void setStream(bool stream);
    bool stream();

    QAction* getUnstuck();

private:
    void contextMenuEvent(QContextMenuEvent* event);
    void resizeEvent(QResizeEvent* event);
    void loadSettings();
    void buildContextMenu();

    void showEvent(QShowEvent*);
    
    MainWindow* mainWindow;
    WindowFacade* windowFacade;
    GeneralSettings* settings;

    Snapshot* snapshot;

    QAction* appearanceAct;
    QAction* copyAct;
    QAction* selectAct;
    QAction* clearAct;
    QAction* saveAct;
    QAction* unstuckAct;
    QAction* distractionFreeModeAct;
    ContextMenu* menu;

    bool _append;
    bool _stream;

signals:

private slots:
    void copySelected();
    void enableCopy(bool);
    void saveAsHtml();
    void changeAppearance();

public slots:

};

#endif // GAMEWINDOW_H
