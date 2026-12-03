#include "gamewindow.h"

#include "mainwindow.h"
#include "windowfacade.h"
#include "generalsettings.h"
#include "defaultvalues.h"
#include "globaldefines.h"
#include "snapshot.h"
#include "custom/contextmenu.h"
#include "copysource.h"

GameWindow::GameWindow(QWidget *parent) : QPlainTextEdit(parent) {
    mainWindow = (MainWindow*)parent;       
    windowFacade = mainWindow->getWindowFacade();
    settings = GeneralSettings::getInstance();    
    snapshot = new Snapshot(this);

    this->setObjectName(WINDOW_TITLE_MAIN);

    this->loadSettings();   
    this->buildContextMenu();

    this->setFocusPolicy(Qt::NoFocus);
    this->setReadOnly(true);
    this->setUndoRedoEnabled(false);
    this->document()->setMaximumBlockCount(GAME_WINDOW_LIMIT);

    _append = true;
    _stream = false;

    connect(this, SIGNAL(copyAvailable(bool)), this, SLOT(enableCopy(bool)));
    connect(this, &QPlainTextEdit::selectionChanged, this, [this]() {
        if (textCursor().hasSelection())
            CopySource::note(this, [this]() { copySelected(); });
        else
            CopySource::forget(this);
    });

    /* workaround for bottom margin */
    setViewportMargins(0, 0, 0, -6);
}

void GameWindow::setAppend(bool append) {
    this->_append = append;
}

bool GameWindow::append() {
    return this->_append;
}

void GameWindow::setStream(bool stream) {
    this->_stream = stream;
}

bool GameWindow::stream() {
    return this->_stream;
}

void GameWindow::showEvent(QShowEvent* event) {
    QPlainTextEdit::showEvent(event);
}

void GameWindow::loadSettings() {
    QFont font = settings->gameWindowFont();
    font.setStyleStrategy(QFont::PreferAntialias);
    this->setFont(font);

    QPalette p = this->palette();
    p.setColor(QPalette::Text, settings->gameWindowFontColor());
    p.setColor(QPalette::Base, settings->gameWindowBackground());
    this->setPalette(p);

}

QColor GameWindow::getBgColor() {
    return viewport()->palette().color(QPalette::Base);
}

QColor GameWindow::getTextColor() {
    return viewport()->palette().color(QPalette::Text);
}

QTextDocument* GameWindow::getDocument() {
    return this->document();
}

QString GameWindow::getObjectName() {
    return this->objectName();
}

QPlainTextEdit* GameWindow::getMainWindow() {
    return this;
}

void GameWindow::buildContextMenu() {      
    menu = new ContextMenu(this);

    distractionFreeModeAct = new QAction(tr("Distraction free mode\t"), this);
    distractionFreeModeAct->setCheckable(true);
    distractionFreeModeAct->setChecked(false);
    menu->addAction(distractionFreeModeAct);

    menu->addSeparator();

    appearanceAct = new QAction(tr("&Appearance\t"), this);
    menu->addAction(appearanceAct);
    connect(appearanceAct, SIGNAL(triggered()), this, SLOT(changeAppearance()));

    menu->addSeparator();

    copyAct = new QAction(tr("&Copy\t"), this);
    menu->addAction(copyAct);
    copyAct->setEnabled(false);
    connect(copyAct, SIGNAL(triggered()), this, SLOT(copySelected()));

    selectAct = new QAction(tr("&Select all\t"), this);
    menu->addAction(selectAct);
    connect(selectAct, SIGNAL(triggered()), this, SLOT(selectAll()));

    menu->addSeparator();

    saveAct = new QAction(tr("&Save as HTML\t"), this);
    menu->addAction(saveAct);
    connect(saveAct, SIGNAL(triggered()), this, SLOT(saveAsHtml()));

    menu->addSeparator();

    unstuckAct = new QAction(tr("&Unstuck\t"), this);
    menu->addAction(unstuckAct);

    menu->addSeparator();

    clearAct = new QAction(tr("&Clear\t"), this);
    menu->addAction(clearAct);
    connect(clearAct, SIGNAL(triggered()), this, SLOT(clear()));

    connect(distractionFreeModeAct, SIGNAL(changed()), mainWindow, SLOT(toggleDistractionFreeMode()));
}

QAction* GameWindow::getUnstuck() {
    return unstuckAct;
}

void GameWindow::changeAppearance() {
    mainWindow->openAppearanceDialog();
}

void GameWindow::saveAsHtml() {
    snapshot->save();
}

void GameWindow::contextMenuEvent(QContextMenuEvent *event) {
    QPoint point = event->globalPos();
    point.rx()--; point.ry()--;
    menu->exec(point);
}

void GameWindow::resizeEvent(QResizeEvent *event) {
    QPlainTextEdit::resizeEvent(event);
}

void GameWindow::enableCopy(bool enabled) {
    copyAct->setEnabled(enabled);
}

void GameWindow::copySelected() {
    this->copy();

    QTextCursor textCursor = this->textCursor();
    textCursor.clearSelection();
    this->setTextCursor(textCursor);
}

GameWindow::~GameWindow() {
    delete distractionFreeModeAct;
    delete appearanceAct;
    delete copyAct;
    delete selectAct;
    delete clearAct;
    delete saveAct;
    delete unstuckAct;
    delete menu;
    delete snapshot;
}
