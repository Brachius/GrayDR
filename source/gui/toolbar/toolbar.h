#ifndef TOOLBAR_H
#define TOOLBAR_H

#include <QObject>
#include <QAction>

class MainWindow;
class GameDataContainer;
class VitalsIndicator;

class Toolbar : public QObject {
    Q_OBJECT

public:
    Toolbar(QObject *parent = 0);
    ~Toolbar();

    MainWindow* getMainWindow();

    void loadToolbar();

private:
    MainWindow* mainWindow;
    VitalsIndicator* vitalsIndicator;
    GameDataContainer* gameDataContainer;

public slots:
    void updateVitals(QString name, QString value);
};

#endif // TOOLBAR_H
