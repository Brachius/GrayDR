#ifndef THOUGHTSWINDOW_H
#define THOUGHTSWINDOW_H

#include <QObject>
#include <QDockWidget>

class MainWindow;
class WindowFacade;
class GenericWindow;
class WindowWriterThread;

class ThoughtsWindow : public QObject {
    Q_OBJECT

public:
    ThoughtsWindow(QObject *parent = 0);
    ~ThoughtsWindow();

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

#endif // THOUGHTSWINDOW_H
