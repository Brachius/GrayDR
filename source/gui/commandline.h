#ifndef COMMANDLINE_H
#define COMMANDLINE_H

#include <QLineEdit>

class RoundTimeDisplay;
class WordCompleter;
class GenieUtils;
class KeyboardFilter;
class MainWindow;
class WindowFacade;
class GeneralSettings;

class CommandLine : public QLineEdit {
    Q_OBJECT

public:
    CommandLine(QWidget *parent = 0);
    ~CommandLine();

    void focus();
    void insertRt(QPixmap segmentDisplay, QPixmap numericDisplay);
    RoundTimeDisplay* getRoundtimeDisplay();

    void clearRt();
    void historyBack();
    void historyForward();
    // Echo style by default (user request 2026-08-26): command echoes are
    // the story window's block boundaries — Warlock sets them apart
    // typographically, and unstyled echoes disappear into the page.
    void writeCommand(QString, QString style = "echo");
    void write(QString, QString style = "echo");
    void moveCursor(int);
    void completeCommand();
    void clearCommand();    
    void doCopy();    
    void windowControl(int key);


    void loadSettings();

    void setCmdFont(QFont font);
    void setCmdFontColor(QColor color);
    void setCmdBgColor(QColor color);

    int historyCounter;

private:
    MainWindow* mainWindow;
    RoundTimeDisplay* roundtimeDisplay;
    WindowFacade* windowFacade;
    WordCompleter* wordCompleter;
    KeyboardFilter* keyboardFilter;        
    GeneralSettings* settings;
    GenieUtils* genieUtils;

    void resizeEvent(QResizeEvent  *event);
    void paintEvent(QPaintEvent* event) override;
    //void keyPressEvent(QKeyEvent *event);
    bool filterCommand(QString);

    void addHistory();    
    QVector<QString> history;

    QColor backgroundColor;
    QColor fontColor;

signals:

public slots:
    virtual void sendCommand();

private slots:
    void resetCompleter(const QString&);
    void reloadSettings();
};

#endif // COMMANDLINE_H
