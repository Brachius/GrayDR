#include "conversationswindow.h"

#include "mainwindow.h"
#include "windowfacade.h"
#include "windowwriterthread.h"
#include "genericwindow.h"
#include "genericwindowfactory.h"
#include "defaultvalues.h"
#include "windowinterface.h"

ConversationsWindow::ConversationsWindow(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    windowFacade = (WindowFacade*)mainWindow->getWindowFacade();
    visible = false;

    dock = GenericWindowFactory(parent).createWindow(DOCK_TITLE_CONVERSATIONS);
    window = (GenericWindow*)dock->widget();

    writer = new WindowWriterThread(mainWindow, window);

    mainWindow->addDockWidgetMainWindow(Qt::RightDockWidgetArea, dock);

    connect(dock, SIGNAL(visibilityChanged(bool)), this, SLOT(setVisible(bool)));
    connect(windowFacade, SIGNAL(updateWindowSettings()), writer, SLOT(updateSettings()));
}

void ConversationsWindow::setVisible(bool visible) {
    dock->setWindowTitle(DOCK_TITLE_CONVERSATIONS);
    this->visible = visible;
}

QDockWidget* ConversationsWindow::getDockWidget() {
    return dock;
}

void ConversationsWindow::write(QString text) {
    dock->setWindowTitle(visible ? DOCK_TITLE_CONVERSATIONS : DOCK_TITLE_CONVERSATIONS " *");

    writer->addText(text.trimmed());
    if(!writer->isRunning()) writer->start();
}

ConversationsWindow::~ConversationsWindow() {
    delete writer;
}
