#ifndef ROOMWINDOW_H
#define ROOMWINDOW_H

#include <QObject>
#include <QDockWidget>

class MainWindow;
class WindowFacade;
class GenericWindow;
class WindowWriterThread;
class GameDataContainer;
class QTimer;

class RoomWindow : public QObject {
    Q_OBJECT

public:
    RoomWindow(QObject *parent = 0);
    ~RoomWindow();

    QDockWidget* getDockWidget();

private:
    MainWindow* mainWindow;
    WindowFacade* windowFacade;
    GenericWindow* window;
    WindowWriterThread* writer;
    GameDataContainer* gameDataContainer;

    QDockWidget* dock;

    // Profiler finding (2026-08-26): the parser calls write() once per
    // room COMPONENT, so burst walking rendered the full room text ~190
    // times per second across sessions. Renders coalesce to the latest
    // state at most every 100ms; content is idempotent full-state, so
    // only the newest render matters.
    QTimer* renderTimer;

public slots:
    void write();
    void renderNow();
    void setTitle(QString title);

};

#endif // ROOMWINDOW_H
