#ifndef CONVERSATIONSWINDOW_H
#define CONVERSATIONSWINDOW_H

#include <QObject>
#include <QDockWidget>

class MainWindow;
class WindowFacade;
class GenericWindow;
class WindowWriterThread;

class ConversationsWindow : public QObject {
    Q_OBJECT

public:
    ConversationsWindow(QObject *parent = 0);
    ~ConversationsWindow();

    QDockWidget* getDockWidget();

private:
    MainWindow* mainWindow;
    WindowFacade* windowFacade;
    GenericWindow* window;
    QDockWidget* dock;
    WindowWriterThread* writer;

    bool visible;

public slots:
    void setVisible(bool);
    void write(QString text);

};

#endif // CONVERSATIONSWINDOW_H
