#include "windowfacade.h"

#include <QHeaderView>

#include "mainwindow.h"
#include "gamewindow.h"
#include "genericwindowfactory.h"
#include "gridwindowfactory.h"
#include "gridwindow.h"
#include "gamedatacontainer.h"
#include "defaultvalues.h"
#include "text/highlight/highlighter.h"
#include "text/highlight/highlightsettings.h"
#include "windowwriterthread.h"
#include "gridwriterthread.h"

#include "window/roomwindow.h"
#include "window/thoughtswindow.h"
#include "window/expwindow.h"
#include "window/conversationswindow.h"
#include "window/spellwindow.h"
#include "window/activescriptswindow.h"

#include "clientsettings.h"
#include "generalsettings.h"
#include "genericwindow.h"
#include "windowwriterthread.h"

QStringList WindowFacade::staticWindows = QStringList() << "inv" << "familiar" << "thoughts"
    << "logons" << "death" << "assess" << "conversation" << "whispers" << "talk" << "experience"
    << "group" << "atmospherics" << "ooc" << "room" << "percWindow" << "chatter" << "dictionary"
    << "combat";

WindowFacade::WindowFacade(QObject *parent) : QObject(parent) {
    mainWindow = (MainWindow*)parent;
    genericWindowFactory = new GenericWindowFactory(parent);
    // Per-window session data (see roomwindow.cpp) — not the singleton.
    gameDataContainer = mainWindow->getGameDataContainer();
    clientSettings = ClientSettings::getInstance();
    settings = HighlightSettings::getInstance();
    generalSettings = GeneralSettings::getInstance();

    rxRemoveTags.setPattern("<[^>]*>");

    dockFontColor_ = generalSettings->dockWindowFontColor();
    dockBackground_ = generalSettings->dockWindowBackground();
    dockFont_ = generalSettings->dockWindowFont();

    writePrompt = true;

    connect(mainWindow, SIGNAL(profileChanged()), this, SLOT(reloadSettings()));
    connect(mainWindow, SIGNAL(writeMainWindow(QByteArray)), this, SLOT(writeGameWindow(QByteArray)));
}

void WindowFacade::reloadSettings() {
    this->reloadWindowSettings();

    settings = HighlightSettings::getInstance();
    generalSettings = GeneralSettings::getInstance();

    this->updateWindowStyle();
    this->updateWindowColors();
}

void WindowFacade::reloadWindowSettings() {
    emit updateWindowSettings();
}

QPlainTextEdit* WindowFacade::getGameWindow() {
    return this->gameWindow;
}

void WindowFacade::updateWindowColors() {   
    this->setGameWindowFontColor(generalSettings->gameWindowFontColor());
    this->setGameWindowFont(generalSettings->gameWindowFont());
    this->setGameWindowBackground(generalSettings->gameWindowBackground());

    this->setDockBackground(generalSettings->dockWindowBackground());
    this->setDockFont(generalSettings->dockWindowFont());
    this->setDockFontColor(generalSettings->dockWindowFontColor());
}

QString WindowFacade::textColor(QString name, QString defaultValue) {
    return settings->getSingleParameter("GeneralHighlight/" + name + "/color", defaultValue)
            .value<QColor>().name();
}

QString WindowFacade::bgColor(QString name) {
    QColor color = settings->getSingleParameter("GeneralHighlight/" + name + "/bgColor", QColor()).value<QColor>();
    return color.isValid() ? color.name() : "none";
}

void WindowFacade::setGameWindowFont(QFont font) {
    gameWindow->setFont(font);
}

void WindowFacade::setGameWindowFontColor(QColor color) {    
    QPalette p = gameWindow->palette();
    p.setColor(QPalette::Text, color);
    gameWindow->setPalette(p);
}

void WindowFacade::setGameWindowBackground(QColor color) {
    QPalette p = gameWindow->viewport()->palette();
    p.setColor(QPalette::Base, color);
    gameWindow->viewport()->setPalette(p);
}

void WindowFacade::setDockFontColor(QColor fontColor) {
    dockFontColor_ = fontColor;
    emit dockAppearanceChanged();
}

void WindowFacade::setDockBackground(QColor backgroundColor) {
    dockBackground_ = backgroundColor;
    emit dockAppearanceChanged();
}

void WindowFacade::setDockFont(QFont font) {
    dockFont_ = font;
    emit dockAppearanceChanged();
}

void WindowFacade::updateWindowStyle() {
    // Optional dedicated echo font/size ("GameWindow/echoFont", user
    // request 2026-08-27): unset means echoes inherit the window font.
    QString echoFontRule;
    const QVariant echoFontValue = generalSettings->getParameter(
        QStringLiteral("GameWindow/echoFont"), QVariant());
    if(!echoFontValue.isNull()) {
        const QFont echoFont = echoFontValue.value<QFont>();
        echoFontRule = QString("font-family:'%1';font-size:%2pt;")
            .arg(echoFont.family()).arg(echoFont.pointSize());
    }

    style = ".speech {color: " + textColor(SPEECH, SPEECH_COLOR_HEX) + ";background:" + bgColor(SPEECH) + ";}\n"
            ".whisper {color: " + textColor(WHISPER, WHISPER_COLOR_HEX) + ";background:" + bgColor(WHISPER) + ";}\n"
            ".bonus {color: " + textColor(BONUS, BOOST_COLOR_HEX) + ";background:" + bgColor(BONUS) + ";}\n"
            ".penalty {color: " + textColor(PENALTY, PENALTY_COLOR_HEX) + ";background:" + bgColor(PENALTY) + ";}\n"
            ".thinking {color: " + textColor(THINKING, THINKING_COLOR_HEX) + ";background:" + bgColor(THINKING) + ";}\n"
            ".room-name {color: " + textColor(ROOM_NAME, ROOM_NAME_COLOR_HEX) + ";background:" + bgColor(ROOM_NAME) + ";}\n"
            ".room-number {color: " + textColor(ROOM_NUMBER, ROOM_NUMBER_COLOR_HEX) + ";background:" + bgColor(ROOM_NUMBER) + ";}\n"
            ".xp {color: " + textColor(XP_GAIN, XP_GAIN_COLOR_HEX) + ";background:" + bgColor(XP_GAIN) + ";}\n"
            ".echo {color: " + textColor(ECHO, ECHO_COLOR_HEX) + ";background:" + bgColor(ECHO) + ";" + echoFontRule + "}\n"
            ".script {color: " + textColor(SCRIPT, SCRIPT_COLOR_HEX) + ";background:" + bgColor(SCRIPT) + ";}\n"
            ".bold {color: " + textColor(GAME_MESSAGE, GAME_MESSAGE_COLOR_HEX) + ";background:" + bgColor(GAME_MESSAGE) + ";}\n"
            ".damage {color: " + textColor(DAMAGE, DAMAGE_COLOR_HEX) + ";background:" + bgColor(DAMAGE) + ";}\n"
            ".link, a {color: " + textColor(LINK, LINK_COLOR_HEX) + ";background:" + bgColor(LINK) + ";text-decoration:underline;}\n"
            "span {white-space:pre-wrap;}";

    foreach(QDockWidget* dock, dockWindows) {
        if(qobject_cast<QPlainTextEdit*>(dock->widget()) != NULL) {
            ((QPlainTextEdit*)dock->widget())->document()->setDefaultStyleSheet(style);
        }
    }
    ((GameWindow*)this->gameWindow)->document()->setDefaultStyleSheet(style);
}

QString WindowFacade::getStyle() {
    return style;
}

void WindowFacade::loadWindows() {
    gameWindow = (QPlainTextEdit*)new GameWindow(mainWindow);
    mainWindow->addWidgetMainLayout(gameWindow);

    mainWriter = new WindowWriterThread(mainWindow, (GameWindow*)gameWindow);
    connect(this, SIGNAL(updateWindowSettings()), mainWriter, SLOT(updateSettings()));
    connect(mainWriter, &WindowWriterThread::visiblePlainText,
            this, &WindowFacade::visibleTextWritten);

    roomWindow = new RoomWindow(mainWindow);
    dockWindows << roomWindow->getDockWidget();

    conversationsWindow = new ConversationsWindow(mainWindow);
    dockWindows << conversationsWindow->getDockWidget();

    thoughtsWindow = new ThoughtsWindow(mainWindow);
    dockWindows << thoughtsWindow->getDockWidget();

    spellWindow = new SpellWindow(mainWindow);
    dockWindows << spellWindow->getDockWidget();

    expWindow = new ExpWindow(mainWindow);
    dockWindows << expWindow->getDockWidget();

    // Active Scripts: GrayDR-native actors/modules tree (list_issues.md;
    // named by the user 2026-08-22). Distinct from any Lich script list.
    activeScriptsWindow = new ActiveScriptsWindow(mainWindow);
    dockWindows << activeScriptsWindow->getDockWidget();

    if(!clientSettings->hasValue("MainWindow/state")) {
        mainWindow->tabifyDockWidget(roomWindow->getDockWidget(), conversationsWindow->getDockWidget());
        mainWindow->splitDockWidget(roomWindow->getDockWidget(), thoughtsWindow->getDockWidget(), Qt::Vertical);
        mainWindow->tabifyDockWidget(thoughtsWindow->getDockWidget(), spellWindow->getDockWidget());
        mainWindow->splitDockWidget(thoughtsWindow->getDockWidget(), expWindow->getDockWidget(), Qt::Vertical);
        mainWindow->tabifyDockWidget(expWindow->getDockWidget(), activeScriptsWindow->getDockWidget());
        roomWindow->getDockWidget()->raise();
        spellWindow->getDockWidget()->raise();
        expWindow->getDockWidget()->raise();
    }

    this->updateWindowStyle();

    if(clientSettings->getParameter("Window/lock", false).toBool()) {
        this->lockWindows();
    }
}


QStringList WindowFacade::getWindowNames() {
    QStringList names;
    names << gameWindow->objectName();
    for(QDockWidget* dock : dockWindows) {
        names << dock->objectName();
    }
    return names;
}

QList<QDockWidget*> WindowFacade::getDockWindows() {
    return this->dockWindows;
}


RoomWindow* WindowFacade::getRoomWindow() {
    return this->roomWindow;
}

ThoughtsWindow* WindowFacade::getThoughtsWindow() {
    return this->thoughtsWindow;
}

ExpWindow* WindowFacade::getExpWindow() {
    return this->expWindow;
}

ActiveScriptsWindow* WindowFacade::getActiveScriptsWindow() {
    return this->activeScriptsWindow;
}

ConversationsWindow* WindowFacade::getConversationsWindow() {
    return this->conversationsWindow;
}

SpellWindow* WindowFacade::getSpellWindow() {
    return this->spellWindow;
}

void WindowFacade::copyDock() {
    foreach(QDockWidget* dock, dockWindows) {
        if(qobject_cast<QPlainTextEdit*>(dock->widget()) != NULL) {
            QTextCursor cursor = ((QPlainTextEdit*)dock->widget())->textCursor();
            if(cursor.hasSelection()) {
                ((QPlainTextEdit*)dock->widget())->copy();
                break;
            }
        }
    }
}

void WindowFacade::setVisibleTextPublicationEnabled(bool enabled) {
    visibleTextPublicationEnabled_ = enabled;
    if (mainWriter != nullptr)
        mainWriter->setVisibleTextPublicationEnabled(enabled);
}

void WindowFacade::publishTypedEcho(const QString& text) {
    if (!visibleTextPublicationEnabled_ || text.isEmpty())
        return;
    // Emitted at paint time, from the GUI thread, so the log keeps the
    // window's order: the echo lands before any game text still queued
    // behind it, exactly as it paints.
    emit visibleTextWritten(QStringLiteral(">") + text);
}

void WindowFacade::writeGameText(QByteArray text, bool prompt) {
    // Lich-parity display (user correction 2026-08-19): the live Lich
    // window DOES show deduped bare prompt lines between blocks (the
    // log strips them) — keep the writePrompt dedupe. What it never
    // shows is whitespace-only filler lines; skip those so combat
    // reads dense, as in Lich. The emptiness test must run on the
    // TAG-STRIPPED text (user correction 2026-08-26): markup residue
    // like the empty bold spans heading every combat chunk trims
    // non-empty but renders blank — and must not re-arm writePrompt,
    // or a bare > paints after a line nobody saw.
    if(!prompt && QString(text).remove(rxRemoveTags).trimmed().isEmpty())
        return;
    if(prompt && writePrompt) {
        mainWriter->addText(text, false);
        writePrompt = false;
    } else if(!prompt) {
        mainWriter->addText(text, true);
        writePrompt = true;
    }

    if(!mainWriter->isRunning()) {
        mainWriter->start();
    }
}

void WindowFacade::writeGameWindow(QByteArray text) {
    mainWriter->addText(text, true);

    if(!mainWriter->isRunning()) {
        mainWriter->start();
    }
}

void WindowFacade::registerStreamWindow(QString id, QString title) {
    // check if a custom window has already been registered or if it's static
    if(streamWindows.contains(id) || staticWindows.contains(id)) return;
    
    QDockWidget* streamWindow = genericWindowFactory->createWindow(title.toLatin1().constData());
    ((GenericWindow*)streamWindow->widget())->setStream(true);
    mainWindow->addDockWidgetMainWindow(Qt::RightDockWidgetArea, streamWindow);
    streamWindows.insert(id, streamWindow);

    WindowWriterThread* streamWriter = new WindowWriterThread(mainWindow, (GenericWindow*)streamWindow->widget());
    connect(this, SIGNAL(updateWindowSettings()), streamWriter, SLOT(updateSettings()));
    streamWriters.insert(id, streamWriter);
}

void WindowFacade::removeStreamWindow(QString id) {
    if(!streamWindows.contains(id)) return;

    WindowWriterThread* writer = streamWriters.value(id);
    streamWriters.remove(id);
    delete writer;


    QDockWidget* window = streamWindows.value(id);
    mainWindow->removeDockWidgetMainWindow(window);
    delete window;
    streamWindows.remove(id);
}

QList<QString> WindowFacade::getStreamWindowNames() {
    return streamWindows.keys();
}

void WindowFacade::writeStreamWindow(QString id, QString text) {
    WindowWriterThread* streamWriter = streamWriters.value(id);
    if(streamWriter == NULL) {
        // Never discard textual output merely because its optional stream
        // window was not created or was removed from GrayDR's layout.
        writeGameWindow(text.toLocal8Bit());
        return;
    }

    streamWriter->addText(text);
    if(!streamWriter->isRunning()) {
        streamWriter->start();
    }
}

void WindowFacade::clearStreamWindow(QString id) {
    // Do not clear static windows
    if (!staticWindows.contains(id)) {
        this->writeStreamWindow(id, "{clear}");
    }
}

void WindowFacade::lockWindows() {
    foreach(QDockWidget* dock, dockWindows) {
        dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    }
}

void WindowFacade::unlockWindows() {
    foreach(QDockWidget* dock, dockWindows) {
        dock->setFeatures(QDockWidget::AllDockWidgetFeatures);
    }
}

WindowFacade::~WindowFacade() {
    foreach(WindowWriterThread* writer, streamWriters) {
        delete writer;
    }
    delete mainWriter;

    foreach(QDockWidget* dock, streamWindows) {
        delete dock;
    }

    delete gameWindow;
}
