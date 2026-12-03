#include "session.h"

#include "../engine/clockdebug.h"
#include "../engine/traveldebug.h"
#include "mainwindow.h"

#include <QPointer>
#include "tcpclient.h"
#include "xml/xmlparserthread.h"
#include "lich/lich.h"
#include "gamedatacontainer.h"
#include "configurationstudiomanager.h"
#include "sessionlaunchdialog.h"
#include "sharedtravelpack.h"
#include "../engine/enginesession.h"
#include "../engine/scriptsupervisor.h"
#include "../engine/luaengine.h"
#include "../engine/parsersignalbridge.h"
#include "../engine/sessionlogger.h"
#include "../engine/travelresponsecatalog.h"
#include "../engine/travelsession.h"
#include "../engine/travelexecutor.h"
#include "../engine/roommarks.h"
#include "../engine/userconfigurationservice.h"
#include "../engine/workflowhub.h"
#include "../travelpack/travelpackruntime.h"
#include "../gamedata/packagedgamedataruntime.h"
#include "../engine/luaexecutionguard.h"
#include "memtracker.h"

#include <QApplication>
#include <QAtomicInteger>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <utility>

#ifdef Q_OS_WIN
// PSAPI_VERSION 2 binds GetProcessMemoryInfo to kernel32's
// K32GetProcessMemoryInfo, avoiding an extra psapi link dependency.
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif

// classes we connect events from xmlparser to
#include "toolbar/toolbar.h"
#include "commandline.h"
#include "roundtimedisplay.h"
#include "windowfacade.h"
#include "window/conversationswindow.h"
#include "window/roomwindow.h"
#include "window/expwindow.h"
#include "lnetclient.h"
#include "mappicturewindow.h"
#include "window/thoughtswindow.h"
#include "window/spellwindow.h"
#include "window/activescriptswindow.h"

// One travel pack and message catalog per process, shared by every
// session, exactly like the headless host composition. Absence is not
// an error: dr.travel then reports "unavailable". The pack is also the
// Configuration Studio's map for its Save check (sharedtravelpack.h).
GrayEngine::TravelPackRuntime& sharedTravelPack(bool* available) {
    static GrayEngine::TravelPackRuntime runtime;
    static bool attempted = false;
    static bool ok = false;
    if (!attempted) {
        attempted = true;
        const QString path = QCoreApplication::applicationDirPath()
            + QStringLiteral("/game-data/travel-map.sqlite3");
        ok = QFileInfo::exists(path) && runtime.load(path).ok;
        // Event-island rooms come with no number; the map names them.
        if (ok) {
            GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(
                [](const QString& title, const QString& description) {
                    return runtime.unnumberedRoomKey(title, description);
                });
            GrayEngine::ParserSignalBridge::setKnownRoomCheck(
                [](qint64 room) { return runtime.graph().containsRoom(room); });
        }
    }
    if (available) *available = ok;
    return runtime;
}

namespace {

// The learned water/dark rooms, one file per install shared by every
// character (logs/map-room-marks.json beside map-learned.jsonl).
GrayEngine::RoomMarkStore& sharedRoomMarks() {
    static GrayEngine::RoomMarkStore store;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        store.setPath(QDir::cleanPath(QCoreApplication::applicationDirPath()
                                      + QStringLiteral("/../logs/map-room-marks.json")));
        store.load();
    }
    return store;
}

GrayEngine::TravelResponseCatalog& sharedTravelResponses(bool* available) {
    static GrayEngine::TravelResponseCatalog catalog;
    static bool attempted = false;
    static bool ok = false;
    if (!attempted) {
        attempted = true;
        const QString path = QCoreApplication::applicationDirPath()
            + QStringLiteral("/game-data/travel-responses.yaml");
        ok = QFileInfo::exists(path) && catalog.loadFile(path).ok;
    }
    if (available) *available = ok;
    return catalog;
}

GrayEngine::CrossingProcedureCatalog& sharedTravelCrossings(bool* available) {
    static GrayEngine::CrossingProcedureCatalog catalog;
    static bool attempted = false;
    static bool ok = false;
    if (!attempted) {
        attempted = true;
        const QString path = QCoreApplication::applicationDirPath()
            + QStringLiteral("/game-data/travel-crossings.yaml");
        ok = QFileInfo::exists(path) && catalog.loadFile(path).ok;
    }
    if (available) *available = ok;
    return catalog;
}

GrayEngine::WorkflowHub& sharedWorkflowHub() {
    static GrayEngine::WorkflowHub hub;
    return hub;
}

} // namespace

Session::Session(MainWindow* parent, bool debug)
    : QObject(parent), mainWindow(static_cast<MainWindow*>(parent)) {
    lich = new Lich(mainWindow);
    tcpClient = new TcpClient(this, lich, debug);
    // The window owns the container so every widget in that window
    // reads/writes THIS session's data — never a process-wide one.
    gameDataContainer = mainWindow->getGameDataContainer();
    xmlParser = new XmlParserThread(mainWindow, gameDataContainer);
    // Engine objects are parentless so moveToThread is legal; the
    // destructor owns the teardown order instead of QObject parentage.
    engineSession = new GrayEngine::EngineSession(nullptr);
    engineSession->setIngressSequenceProvider(
        [client = tcpClient]() { return client->ingressSequence(); });
    engineSession->setAutomaticSkillBootstrap(true);
    updateAutomaticStartupScripts();
    // The GUI streams Debug records directly when requested. Keeping a second
    // 8 MB raw transport history per character while Debug is off wastes
    // memory, so the GUI ledger retains no payloads by default.
    engineSession->transportLedger()->setRetentionEnabled(false);
    // ONE handler for every line of game text, with the order written
    // into it as a fixed recipe (Warlock's appendToStream shape):
    // display first, engine second. The bridge deliberately does NOT
    // subscribe to writeText itself — dispatchGameText below is the
    // only feed, so the order cannot drift (effect-before-cause bug,
    // live 2026-08-16).
    engineBridge = new GrayEngine::ParserSignalBridge(xmlParser, gameDataContainer,
                                                       engineSession->state(),
                                                       nullptr,
                                                       /*connectTextSignal=*/false);
    connect(xmlParser, SIGNAL(writeText(QByteArray, bool)),
            this, SLOT(dispatchGameText(QByteArray, bool)));
    connect(xmlParser, SIGNAL(writeEngineText(QByteArray, bool, qint64)),
            engineBridge,
            SLOT(onTextWithProvenance(QByteArray, bool, qint64)));
    connect(xmlParser, SIGNAL(ingressBatchStarted()),
            engineSession, SLOT(beginIngressBatch()));
    connect(xmlParser, SIGNAL(ingressBatchFinished()),
            engineSession, SLOT(endIngressBatch()));
    // Response-presentation grouping RETIRED (2026-08-26): the display is
    // a pass-through — see dispatchGameText. The engine's presentation
    // signals remain for the transaction diagnostics.

    reconnect_ = new GrayEngine::ReconnectController(this);
    bindParserAndClient();
    bindReconnect();
    bindChat();
    bindTravelRuntime();
    bindToolBar();
    bindCommandLine();
    bindWindowFacade();
    bindWindows();
    bindMainWindow();

    if (!xmlParser->isRunning()) {
        xmlParser->start();
    }

    tcpClient->init();

    connect(this, SIGNAL(flushCache()), xmlParser, SLOT(requestFlushStream()));

    // All wiring above used auto connections, so moving the engine
    // objects now turns every GUI<->engine hop queued at emission
    // time. The parser keeps its own worker; display windows keep
    // receiving straight from it, so the story-window pass-through
    // is untouched. A display line is queued to the GUI before the
    // engine ever sees its copy, so an engine-triggered echo can
    // never paint ahead of its cause.
    engineThread = new QThread(this);
    engineThread->setObjectName(QStringLiteral("engine-session"));
    engineSession->moveToThread(engineThread);
    engineBridge->moveToThread(engineThread);
    if (travelSession != nullptr)
        travelSession->moveToThread(engineThread);
    engineThread->start();
    QMetaObject::invokeMethod(engineSession, [this]() {
        // Runs on the engine thread: the SQLite game-data service
        // captures this thread as its owner, which is where every
        // dr.spell/dr.recipe query will run.
        perSessionGameData = new GrayEngine::PackagedGameDataRuntime(
            QCoreApplication::applicationDirPath());
        engineSession->luaEngine()->setGameDataService(
            perSessionGameData->service());
    });
}

Session::~Session() {
    if (engineThread == nullptr) return;
    // Stop claiming these threads for this character's journals before the
    // objects behind the logger go away; the parser thread outlives this
    // object, so leaving it registered would point at a dead logger.
    for (QThread* thread : { engineThread, static_cast<QThread*>(xmlParser) }) {
        GrayEngine::TravelDebug::unregisterSink(thread);
        GrayEngine::ClockDebug::unregisterSink(thread);
    }
    // The parser (owned by mainWindow) outlives this object and its
    // worker may still be parsing: cut its feeds into the engine objects
    // before stopping their thread so nothing new lands mid-teardown.
    disconnect(xmlParser, nullptr, engineSession, nullptr);
    disconnect(xmlParser, nullptr, engineBridge, nullptr);
    engineThread->quit();
    engineThread->wait(5000);
    delete travelSession;
    travelSession = nullptr;
    delete engineBridge;
    engineBridge = nullptr;
    delete engineSession;
    engineSession = nullptr;
    delete roomMarkWatcher;
    roomMarkWatcher = nullptr;
    delete mapComposer;
    mapComposer = nullptr;
    delete perSessionGameData;
    perSessionGameData = nullptr;
}

void Session::dispatchGameText(QByteArray text, bool prompt) {
    // The parser publishes writeText before writeEngineText. This slot is
    // therefore the display half of the fixed display-before-engine recipe.
    // PASS-THROUGH by design (settled 2026-08-26 against Lich session
    // logs, Warlock 3 source, and Frostbite): every reference client
    // paints each line the moment it arrives, in arrival order, with no
    // display-side holding, grouping, or reordering. Each variant we
    // layered on top (receipt promotion, group holds, deferred echoes)
    // re-broke the story in a new way. Readability comes from the ENGINE
    // sending commands at the right moments, not from display surgery.
    mainWindow->getWindowFacade()->writeGameText(text, prompt);
}

void Session::writePresentationLines(
        const QList<ResponsePresentationQueue::Line>& lines) {
    for (const ResponsePresentationQueue::Line& line : lines) {
        if (line.echoWindow)
            mainWindow->getWindowFacade()->writeGameWindow(line.text);
        else
            mainWindow->getWindowFacade()->writeGameText(line.text, line.prompt);
    }
}

void Session::bindParserAndClient() {
    // Connect XML parses and TCP Client
    connect(tcpClient, SIGNAL(addToQueue(GrayEngine::IngressBatch)), xmlParser,
            SLOT(addDataWithProvenance(GrayEngine::IngressBatch)));
    connect(tcpClient, SIGNAL(diconnected()), xmlParser, SLOT(requestFlushStream()));
    connect(xmlParser, SIGNAL(writeSettings()), tcpClient, SLOT(writeSettings()));
    connect(xmlParser, SIGNAL(writeModeSettings()), tcpClient, SLOT(writeModeSettings()));
    connect(xmlParser, SIGNAL(writeDefaultSettings(QString)), tcpClient,
            SLOT(writeDefaultSettings(QString)));
    connect(xmlParser, SIGNAL(gameModeIsCmgr(bool)), tcpClient, SLOT(setGameModeCmgr(bool)));      

    // Reconnect bookkeeping FIRST: this queued lambda runs on the engine
    // thread ahead of notifyDisconnected (same signal, connected earlier,
    // so it is posted earlier), reading the running-scripts registry
    // before the disconnect can end a master-train that was waiting on
    // a command. The answer crosses back to the GUI thread queued.
    connect(tcpClient, &TcpClient::diconnected, engineSession, [this]() {
        // The script a reconnect logs back in for and restarts: master-train,
        // or zasele (the Hollow Eve loop resumes where it was, Brachius
        // 2026-11-01).
        QString restartable;
        const auto records = engineSession->runningScripts();
        for (const auto& record : records) {
            const QString base = QFileInfo(record.name).completeBaseName();
            for (const QString name : {QStringLiteral("master-train"), QStringLiteral("zasele")}) {
                if (base.compare(name, Qt::CaseInsensitive) == 0) {
                    restartable = name;
                    break;
                }
            }
            if (!restartable.isEmpty()) break;
        }
        QMetaObject::invokeMethod(this, [this, restartable]() {
            if (!restartable.isEmpty()) reconnectScript_ = restartable;
            handleDisconnected(!restartable.isEmpty());
        });
    });
    connect(tcpClient, &TcpClient::diconnected,
            engineSession, &GrayEngine::EngineSession::notifyDisconnected);
    // The window stays open in a visible disconnected state (2026-09-12);
    // reconnecting is the ReconnectController's decision.
    connect(tcpClient, &TcpClient::diconnected,
            mainWindow, &MainWindow::onSessionDisconnected);
    connect(tcpClient, &TcpClient::transportConnected, this, [this]() {
        engineSession->notifyTransportConnected(QDateTime::currentMSecsSinceEpoch());
    });
    connect(tcpClient, &TcpClient::transportDisconnected, this, [this]() {
        engineSession->notifyTransportDisconnected(QDateTime::currentMSecsSinceEpoch());
    });
    connect(tcpClient, &TcpClient::transportBytesRead, this,
            [this](QByteArray payload) {
        engineSession->recordInboundBytes(
            std::move(payload), QDateTime::currentMSecsSinceEpoch());
    });
    connect(tcpClient, &TcpClient::transportBytesWritten, this,
            [this](QByteArray payload, qint64 commandId, int commandSource,
                   bool containsAuthenticationSecret, QString purpose,
                   QString commandOwner) {
        engineSession->recordOutboundBytes(
            std::move(payload), QDateTime::currentMSecsSinceEpoch(), commandId,
            commandSource, containsAuthenticationSecret, std::move(purpose),
            std::move(commandOwner));
    });
    connect(engineBridge, SIGNAL(castRoundtimeChanged(int)), engineSession,
            SLOT(notifyCastRoundtime(int)));
    connect(engineBridge, SIGNAL(combatChanged(QString)), engineSession,
            SLOT(notifyCombat(QString)));
    connect(engineBridge, SIGNAL(vitalChanged(QString, QString)), engineSession,
            SLOT(notifyVital(QString, QString)));
    connect(engineBridge, SIGNAL(statusChanged(QString, QString)), engineSession,
            SLOT(notifyStatus(QString, QString)));
    connect(engineBridge, SIGNAL(handChanged(QString, QString, QString, QString)),
            engineSession, SLOT(notifyHand(QString, QString, QString, QString)));
    connect(engineBridge, SIGNAL(creaturesChanged(QStringList)),
            engineSession, SLOT(notifyCreatures(QStringList)));
    connect(engineBridge, SIGNAL(activeSpellsChanged(QStringList)),
            engineSession, SLOT(notifyActiveSpells(QStringList)));
    connect(engineBridge, SIGNAL(preparedSpellChanged(QString)),
            engineSession, SLOT(notifyPreparedSpell(QString)));
    connect(engineBridge, SIGNAL(roomUpdatedWithProvenance(qint64)), engineSession,
            SLOT(notifyRoomWithProvenance(qint64)));
    connect(engineBridge, SIGNAL(inventoryChanged(QStringList)), engineSession,
            SLOT(notifyInventory()));
    connect(engineBridge, SIGNAL(containerChanged(QStringList)), engineSession,
            SLOT(notifyContainer()));
    // Before the prompt connection: a gain and the prompt that follows it
    // in the same packet reach the engine in this order, so the gain line
    // prints at that prompt.
    connect(engineBridge, SIGNAL(skillGained(QString, int, int)), engineSession,
            SLOT(notifySkillGained(QString, int, int)));
    connect(engineBridge, SIGNAL(promptReceivedWithProvenance(qint64)), engineSession,
            SLOT(notifyPromptWithProvenance(qint64)));
    // A socket connection is not yet a game-ready session. Match the
    // headless path and release queued commands only after a parsed prompt.
    connect(engineBridge, SIGNAL(promptReceived()), engineSession, SLOT(notifyConnected()));
    connect(engineBridge,
            SIGNAL(rawTextWithProvenance(QByteArray, bool, qint64, qint64)),
            engineSession,
            SLOT(notifyTextWithProvenance(QByteArray, bool, qint64)));
    // No trailing <br/> on ANY announcement below (user law 2026-08-26,
    // same lesson as the script echo on 2026-08-19): every append is
    // already its own line, so a trailing break paints a blank line
    // after the message — which Lich's window never shows.
    connect(engineSession, &GrayEngine::EngineSession::scriptOutput, this,
            [this](QString text) {
        mainWindow->getWindowFacade()->writeGameWindow(
            QString("[Lua] %1").arg(text.toHtmlEscaped()).toUtf8());
    });
    // "[XP] First Aid +2": its own line and its own highlight entry
    // ("Experience gains" in the Highlight window), no [Lua] tag.
    connect(engineSession, &GrayEngine::EngineSession::experienceGainOutput, this,
            [this](QString text) {
        mainWindow->getWindowFacade()->writeGameWindow(
            QString("<span class=\"xp\">%1</span>").arg(text.toHtmlEscaped()).toUtf8());
    });
    // A script's end must be unmistakable: without this line a hung
    // script and a finished one look identical (user, 2026-08-16).
    // User-initiated stops must announce too — a silent .ka looks like a
    // script that vanished on its own (user, 2026-08-19).
    // ".map" opens the community map window, and the window follows you
    // as you walk. Both are free while the window is closed.
    connect(engineSession, &GrayEngine::EngineSession::chatCommandRequested,
            this, &Session::onChatCommand);
    connect(engineSession, &GrayEngine::EngineSession::mapWindowRequested,
            this, &Session::openMapWindow);
    connect(engineBridge, &GrayEngine::ParserSignalBridge::roomUpdated,
            this, &Session::refreshMapWindow);
    connect(engineSession, &GrayEngine::EngineSession::scriptStopped, this,
            [this](QString name) {
        const QString label = name.isEmpty()
            ? QStringLiteral("Engine Lua stopped.")
            : QStringLiteral("Engine Lua stopped: %1.").arg(name.toHtmlEscaped());
        mainWindow->getWindowFacade()->writeGameWindow(
            ("<font color=\"#6699cc\">" + label + "</font>").toUtf8());
    });
    // .quit [close]: log out through the same path as the Disconnect menu
    // (its "disconnect" purpose marks the drop as the user's own, so no
    // reconnect fires) and close the window only when asked.
    connect(engineSession, &GrayEngine::EngineSession::quitRequested, this,
            [this](bool closeWindow) {
        if (closeWindow) {
            mainWindow->exitApplication();
            return;
        }
        if (reconnect_) reconnect_->noteUserQuit();
        if (tcpClient) tcpClient->disconnectFromServer();
    });
    // .testdc (Brachius 2026-09-20): a line-cut drop, deliberately WITHOUT the
    // user-quit mark, so the reconnect controller treats it like the game
    // or the ISP dropping the link.
    connect(engineSession, &GrayEngine::EngineSession::linkDropRequested, this,
            [this]() {
        writeReconnectNote(QStringLiteral(
            "testdc: dropping the game link without a quit."));
        if (tcpClient) tcpClient->dropLink();
    });
    // The script's NAME is part of the line (2026-09-16): an anonymous
    // "Engine Lua finished." made an hourly helper's end read as
    // master-train's on the Account Board.
    connect(engineSession, &GrayEngine::EngineSession::scriptFinished, this,
            [this](bool success, QString error, QString name) {
        // Supervisor names are paths; the base name reads better and is
        // what the board matches ("master-train").
        const QString who = name.isEmpty()
            ? QString() : ": " + QFileInfo(name).completeBaseName().toHtmlEscaped();
        const QString text = success
            ? QString("<font color=\"#6699cc\">Engine Lua finished%1.</font>").arg(who)
            : QString("<font color=\"#cc3333\">Engine Lua FAILED%1: %2</font>")
                  .arg(who, error.toHtmlEscaped());
        mainWindow->getWindowFacade()->writeGameWindow(text.toUtf8());
    });
    connect(engineSession, &GrayEngine::EngineSession::commandDispatched, this,
            [this](qint64 commandId, qint64, QString text, int source, QString owner) {
        // Engine-originated commands (travel steps, script sends) are
        // echoed like typed input so the user can see what the engine is
        // doing; manual commands are already echoed by the command line.
        // Lich-style echo (user comparison 2026-08-19): owner-tagged
        // ("[hunt]>attack") and WITHOUT a trailing <br/> — that break
        // painted a blank line after every script echo, which Lich's
        // window never shows.
        // A quit/exit from ANY source makes the coming disconnect
        // deliberate: typed by the user, or sent by a script (afk's
        // junk-yard exit, 2026-09-16 - the reconnect used to fire, land
        // the character back in the junk yard, and loop). Any other
        // typed command clears the note (the game may have refused the
        // quit); script commands never clear it.
        const QString sent = text.trimmed().toLower();
        if (sent == QStringLiteral("quit") || sent == QStringLiteral("exit")) {
            reconnect_->noteUserQuit();
        } else if (source == static_cast<int>(GrayEngine::CommandSource::Manual)) {
            reconnect_->noteUserCommand();
        }
        if (source != static_cast<int>(GrayEngine::CommandSource::Manual)
                && owner != QStringLiteral("engine:skill-bootstrap")) {
            QString label = owner;
            if (owner.startsWith(QStringLiteral("script:"))) {
                const qint64 scriptId = owner.mid(7).toLongLong();
                const auto records = engineSession->runningScripts();
                for (const auto& record : records) {
                    if (record.id == scriptId) {
                        label = QFileInfo(record.name).completeBaseName();
                        break;
                    }
                }
            }
            // Echo at dispatch, Lich/Warlock-style (Warlock 3's
            // sendCommand prints the echo before the wire send; Lich
            // echoes at send). The command goes out when the engine is
            // ready, so its response follows closely in the stream.
            // Echo style class (user request 2026-08-26): same visual
            // treatment as typed-command echoes, so script commands mark
            // block boundaries the way Warlock's echoes do.
            mainWindow->getWindowFacade()->writeGameWindow(
                QString("<span class=\"echo\">[%1]&gt;%2</span>")
                    .arg(label.toHtmlEscaped(), text.toHtmlEscaped())
                    .toUtf8());
        }
        tcpClient->writeDispatchedCommand(
            std::move(text), commandId, source, std::move(owner));
    });
}

// Per-session travel conductor over the shared graph, mirroring the
// HeadlessConnection wiring: room identity from the parser bridge, game
// lines as typed evidence only while an attempt is active, transaction
// settlement from the engine session, and a tick timer that runs only
// during travel so idle sessions pay nothing.
void Session::bindTravelRuntime() {
    bool graphAvailable = false;
    GrayEngine::TravelPackRuntime& pack = sharedTravelPack(&graphAvailable);
    if (!graphAvailable)
        return;

    travelSession = new GrayEngine::TravelSession(nullptr);
    travelSession->setGraph(&pack.graph());
    travelSession->setCommandOwner(engineSession);
    engineSession->setTravelSession(travelSession);
    // Map issues land in the SHARED logs dir (package root), surviving
    // package updates like the profiles do.
    travelSession->setMapIssuesPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-issues.jsonl")));
    travelSession->setMapLearnedPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-learned.jsonl")));
    // ".automap" (Brachius 2026-10-10): hand-walked moves for the Data Editor.
    travelSession->setMapAutomapPath(QDir::cleanPath(
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../logs/map-automap.jsonl")));
    connect(engineSession, &GrayEngine::EngineSession::commandDispatched, travelSession,
            [travel = travelSession](qint64, qint64, QString text, int source, QString) {
        travel->onCommandDispatched(text, source);
    });
    bool responsesAvailable = false;
    GrayEngine::TravelResponseCatalog& responses =
        sharedTravelResponses(&responsesAvailable);
    if (responsesAvailable) {
        travelSession->setResponseClassifier(
            [&responses](const QString& line) { return responses.match(line); });
    }
    bool crossingsAvailable = false;
    GrayEngine::CrossingProcedureCatalog& crossings =
        sharedTravelCrossings(&crossingsAvailable);
    if (crossingsAvailable)
        travelSession->setCrossingCatalog(&crossings);
    // Burst confirmations come only from completed room pushes
    // (nav-then-compass, Lich's rule), never from the room number. The
    // push carries its own nav rm id so pairing survives bunched rooms.
    connect(xmlParser, &XmlParserThread::roomPushCompleted,
            travelSession, &GrayEngine::TravelSession::onRoomPushCompleted);
    connect(xmlParser, &XmlParserThread::roomPushCompletedWithProvenance,
            engineSession,
            &GrayEngine::EngineSession::notifyRoomPushCompletedWithProvenance);
    // Crossing play-by-play in the main window, dimmer than game text.
    connect(travelSession, &GrayEngine::TravelSession::crossingNote, this,
            [this](QString note) {
        mainWindow->getWindowFacade()->writeGameWindow(
            QString("[travel] %1").arg(note.toHtmlEscaped()).toUtf8());
    });
    connect(engineSession,
            &GrayEngine::EngineSession::responseTransactionFinished,
            travelSession, &GrayEngine::TravelSession::onTransactionFinished);
    connect(tcpClient, &TcpClient::diconnected,
            travelSession, &GrayEngine::TravelSession::onDisconnected);
    travelSession->setArrivalSequenceProvider(
        [bridge = engineBridge]() { return bridge->emittedSequence(); });
    // Context = travelSession: the line feed executes on the travel
    // session's own thread (the GUI thread today, the engine thread when
    // GRAYDR_ENGINE_THREAD moves it), never as a cross-thread direct call.
    connect(engineBridge, &GrayEngine::ParserSignalBridge::rawText,
            travelSession,
            [travel = travelSession](QByteArray payload, bool, qint64 sequence) {
        if (!travel->active() && !travel->recording())
            return;
        const QStringList lines = QString::fromUtf8(payload)
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (const QString& line : lines)
            travel->onGameLine(line, sequence);
    });
    // Water and dark rooms are learned from every line, travel or not:
    // three prefix checks per line, nothing more (Brachius 2026-10-11).
    roomMarkWatcher = new GrayEngine::RoomMarkWatcher(&sharedRoomMarks());
    engineSession->setRoomMarkWatcher(roomMarkWatcher);
    connect(engineBridge, &GrayEngine::ParserSignalBridge::rawText,
            travelSession,
            [watcher = roomMarkWatcher](QByteArray payload, bool, qint64) {
        const QStringList lines = QString::fromUtf8(payload)
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (const QString& line : lines)
            watcher->onGameLine(line);
    });
    connect(engineSession, &GrayEngine::EngineSession::commandDispatched, travelSession,
            [watcher = roomMarkWatcher](qint64, qint64, QString text, int, QString) {
        watcher->onCommandDispatched(text);
    });
    travelTickTimer = new QTimer(this);
    travelTickTimer->setObjectName(QStringLiteral("travel-tick"));
    travelTickTimer->setInterval(250);
    // The timer itself stays a GUI object (start/stop must happen on its
    // own thread); each timeout ticks the travel session on ITS thread.
    // travelTickLastMs is only ever touched from travelSession-context
    // lambdas, so it stays single-threaded in both modes.
    connect(travelTickTimer, &QTimer::timeout, travelSession, [this]() {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        travelSession->tick(nowMs - travelTickLastMs);
        travelTickLastMs = nowMs;
    });
    connect(travelSession, &GrayEngine::TravelSession::travelStarted,
            travelSession, [this]() {
        travelTickLastMs = QDateTime::currentMSecsSinceEpoch();
    });
    connect(travelSession, &GrayEngine::TravelSession::travelStarted, this,
            [this]() { travelTickTimer->start(); });
    connect(travelSession, &GrayEngine::TravelSession::travelFinished, this,
            [this](bool) { travelTickTimer->stop(); });

    engineSession->luaEngine()->setTravelGraph(&pack.graph());

    // Traveler facts are read per trip so Configuration Studio edits apply to
    // the next go2. The common facts have dedicated character fields; the
    // free-form field remains available for uncommon travel-pack conditions.
    auto travelerFacts = [this]() {
        QHash<QString, QString> facts;
        ConfigurationStudioManager* studioManager =
            mainWindow->getConfigurationStudioManager();
        const QString character = gameDataContainer->getCharName().trimmed();
        if (studioManager != nullptr && studioManager->service() != nullptr
            && !character.isEmpty()) {
            const GrayEngine::ConfigurationLookupResult result =
                studioManager->service()->lookup(
                    QStringLiteral("character:%1").arg(character),
                    QStringLiteral("traveler.facts"));
            if (result.ok()) {
                const QStringList pairs = result.value.toString().split(
                    QLatin1Char(';'), QString::SkipEmptyParts);
                for (const QString& pair : pairs) {
                    const int equals = pair.indexOf(QLatin1Char('='));
                    if (equals <= 0)
                        continue;
                    const QString key = pair.left(equals).trimmed();
                    const QString value = pair.mid(equals + 1).trimmed();
                    if (!key.isEmpty() && !value.isEmpty())
                        facts.insert(key, value);
                }
            }
            const auto addSetting = [studioManager, &facts, &character](
                    const QString &field, const QString &fact) {
                const GrayEngine::ConfigurationLookupResult value =
                    studioManager->service()->lookup(
                        QStringLiteral("character:%1").arg(character), field);
                const QString text = value.ok()
                    ? value.value.toString().trimmed() : QString();
                if (!text.isEmpty()) facts.insert(fact, text);
            };
            addSetting(QStringLiteral("traveler.citizenship"),
                       QStringLiteral("citizenship"));
            addSetting(QStringLiteral("traveler.shard_thief_password"),
                       QStringLiteral("shard_thief_password"));
            addSetting(QStringLiteral("traveler.typeahead"),
                       QStringLiteral("typeahead"));
            addSetting(QStringLiteral("character.subscription_tier"),
                       QStringLiteral("account"));
        }
        // Discovered game facts win: parsed skill ranks flow in as
        // facts automatically once skill capture observes them.
        return GrayEngine::TravelSession::travelerFactsFromState(
            *engineSession->state(), std::move(facts));
    };
    travelSession->setTravelerFactsProvider(travelerFacts);
    engineSession->luaEngine()->setTravelerFactsProvider(travelerFacts);
}

TcpClient* Session::getTcpClient() {
    return tcpClient;
}

GrayEngine::EngineSession* Session::getEngineSession() {
    return engineSession;
}

bool Session::submitCommand(QString text, bool scripted) {
    if (!scripted && handleLoggerCommand(text))
        return true;
    // Typed-input routing (accepted design 2026-08-13) and intent
    // construction moved into EngineSession::submitFrontendInput so this
    // hop is one-way: a direct call today, a queued invocation once the
    // engine session lives on its own thread. Echo and the socket write
    // flow back through commandDispatched exactly as before.
    GrayEngine::EngineSession* engine = engineSession;
    QMetaObject::invokeMethod(engine, [engine, text, scripted]() {
        engine->submitFrontendInput(text, scripted);
    });
    return true;
}

void Session::configureLogger(
        GrayEngine::UserConfigurationService* configuration,
        const QString& characterId) {
    if (sessionLogger != nullptr || configuration == nullptr)
        return;
    loggerConfiguration = configuration;
    const QString character = characterId.trimmed().isEmpty()
        ? QStringLiteral("session") : characterId.trimmed();
    GrayEngine::WorkflowHub* workflowHub = &sharedWorkflowHub();
    // Presence is published on connection transitions; the hub must never
    // call back into this session from another character's script context.
    const GrayEngine::WorkflowSessionIdentity workflowSession =
        workflowHub->beginSession(character, this);
    connect(engineSession, &GrayEngine::EngineSession::connectionStateChanged,
            this, [workflowHub, workflowSession](bool online) {
        workflowHub->setSessionOnline(workflowSession, online);
    });
    workflowHub->setSessionOnline(
        workflowSession, engineSession->commandRouter()->isConnected());
    engineSession->setWorkflowClientFactory(
        [workflowHub, workflowSession](qint64 scriptId,
                                       const QString& scriptName,
                                       QObject* owner) {
            return workflowHub->createClient(workflowSession, scriptId,
                                             scriptName, owner);
        });
    loggerScopeId = QStringLiteral("character:%1").arg(character);
    // The character is known and its settings are readable: chat may
    // now connect if this character's Studio box is ticked.
    maybeAutoConnectChat();
    memoryDiagnosticsCharacter = character;
    memoryDiagnosticsFallbackDirectory =
        QFileInfo(configuration->documentPath()).dir().path()
        + QStringLiteral("/logs");
    // Engine-side memory numbers arrive over a queued signal; the engine
    // lives on its own thread and is never read directly from here.
    connect(engineSession, &GrayEngine::EngineSession::memoryDiagnosticsReady,
            this, &Session::appendMemoryDiagnosticsLines);
    sessionLogger = new GrayEngine::SessionLogger(
        character, QFileInfo(configuration->documentPath()).dir().path(), this);
    // Travel decisions land in THIS character's debug log as TRAVEL records
    // (user law 2026-09-17: no switch). Routing is per thread, not per
    // process (fixed 2026-09-21): this process runs ten-plus characters, and
    // a single process-wide sink meant the last character to log in received
    // everyone else's journal. Register the threads this Session owns - the
    // engine thread and its own XML parser thread - so each character's
    // lines reach its own logger and nobody else's. Travel logs from both of
    // those threads, so the write is queued onto the logger.
    {
        QPointer<GrayEngine::SessionLogger> logger(sessionLogger);
        travelJournalSink = [logger](const QString& line) {
            if (logger.isNull())
                return;
            QMetaObject::invokeMethod(logger, [logger, line]() {
                if (!logger.isNull())
                    logger->recordTravelDebug(line);
            }, Qt::QueuedConnection);
        };
        // Roundtime-clock decisions ride the same door as CLOCK records
        // (2026-09-17: the early "...wait 1 seconds" on every assess).
        clockJournalSink = [logger](const QString& line) {
            if (logger.isNull())
                return;
            QMetaObject::invokeMethod(logger, [logger, line]() {
                if (!logger.isNull())
                    logger->recordClockDebug(line);
            }, Qt::QueuedConnection);
        };
        for (QThread* thread : { engineThread, static_cast<QThread*>(xmlParser) }) {
            GrayEngine::TravelDebug::registerSink(thread, travelJournalSink);
            GrayEngine::ClockDebug::registerSink(thread, clockJournalSink);
        }
    }
    connect(sessionLogger, &GrayEngine::SessionLogger::requirementsChanged,
            this, [this](bool, bool) { rewireLoggerConnections(); });
    connect(sessionLogger, &GrayEngine::SessionLogger::modeFailed,
            this, [this](const QString& mode, const QString& error) {
        writeLoggerMessage(
            QStringLiteral("%1 logging stopped after a write failure: %2")
                .arg(mode, error), true);
    });
    // The character's own settings are only known here; recompute the
    // login-script list before the connection reaches the login point
    // that starts them.
    updateAutomaticStartupScripts();
    reloadLoggerSettings();
}

void Session::updateAutomaticStartupScripts() {
    if (engineSession == nullptr) return;
    QStringList names;
    // "Print experience gains": read at print time, so a Studio change
    // applies at once. Installed on the engine's own thread.
    if (loggerConfiguration != nullptr && !loggerScopeId.isEmpty()) {
        GrayEngine::UserConfigurationService* configuration =
            loggerConfiguration;
        const QString scope = loggerScopeId;
        GrayEngine::EngineSession* engine = engineSession;
        QMetaObject::invokeMethod(engine, [engine, configuration, scope]() {
            engine->setExperienceGainPrintReader([configuration, scope]() {
                const GrayEngine::ConfigurationLookupResult result =
                    configuration->lookup(
                        scope,
                        QStringLiteral("character.print_experience_gains"));
                return result.ok() && result.value.isValid()
                    ? result.value.toBool() : true;
            });
        });
    }
    names.append(QStringLiteral("afk"));
    names.append(QStringLiteral("profit-tracker-service"));
    engineSession->setAutomaticStartupScripts(names);
}

void Session::reloadLoggerSettings() {
    if (sessionLogger == nullptr || loggerConfiguration == nullptr)
        return;
    auto boolean = [this](const QString& field, bool fallback) {
        const GrayEngine::ConfigurationLookupResult result =
            loggerConfiguration->lookup(loggerScopeId, field);
        return result.ok() ? result.value.toBool() : fallback;
    };
    auto text = [this](const QString& field) {
        const GrayEngine::ConfigurationLookupResult result =
            loggerConfiguration->lookup(loggerScopeId, field);
        return result.ok() ? result.value.toString() : QString();
    };

    GrayEngine::SessionLoggerSettings settings;
    settings.normalEnabled = boolean(
        QStringLiteral("logging.normal_enabled"), true);
    settings.errorEnabled = boolean(
        QStringLiteral("logging.error_enabled"), false);
    settings.debugEnabled = boolean(
        QStringLiteral("logging.debug_enabled"), false);
    settings.directory = text(QStringLiteral("logging.directory"));
    sessionLogger->applySettings(settings);

    memoryDiagnosticsDirectory = settings.directory.isEmpty()
        ? memoryDiagnosticsFallbackDirectory : settings.directory;
    // Global-only switches (user decision 2026-09-01: one master toggle
    // for all accounts): read from the global scope, not the character's.
    auto globalBoolean = [this](const QString& field, bool fallback) {
        const GrayEngine::ConfigurationLookupResult result =
            loggerConfiguration->lookup(QStringLiteral("global"), field);
        return result.ok() ? result.value.toBool() : fallback;
    };
    applyMemoryDiagnosticsSettings(
        globalBoolean(
            QStringLiteral("memory_diagnostics.heap_watch_enabled"), true),
        globalBoolean(
            QStringLiteral("memory_diagnostics.engine_snapshot_enabled"),
            true),
        globalBoolean(
            QStringLiteral("memory_diagnostics.deep_trace_enabled"),
            false));

    rewireLoggerConnections();
}

void Session::applyMemoryDiagnosticsSettings(bool heapWatch,
                                             bool engineSnapshot,
                                             bool deepTrace) {
    memoryHeapWatchEnabled = heapWatch;
    memoryEngineSnapshotEnabled = engineSnapshot;
    // The tracker patches the process's import tables; arming is one-way
    // for the life of the process, so it installs only when the Studio
    // toggle is on. Turning the toggle off takes effect at next start
    // (the report section stops immediately either way).
    if (deepTrace) {
        MemTracker::install();
        // Tracing slows every heap operation ~3x; scale the Lua
        // runaway-script guard to match so ordinary code (live: the
        // combat loot scan, 278 ms observed under tracing) is not
        // executed for exceeding a budget set for untraced speed.
        GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(3);
    }
    const bool anyEnabled = (heapWatch || engineSnapshot)
        && !memoryDiagnosticsDirectory.isEmpty()
        && !memoryDiagnosticsCharacter.isEmpty();
    if (anyEnabled && memoryDiagnosticsTimer == nullptr) {
        memoryDiagnosticsTimer = new QTimer(this);
        memoryDiagnosticsTimer->setInterval(60000);
        connect(memoryDiagnosticsTimer, &QTimer::timeout,
                this, &Session::writeMemoryDiagnostics);
        memoryDiagnosticsTimer->start();
    } else if (!anyEnabled && memoryDiagnosticsTimer != nullptr) {
        memoryDiagnosticsTimer->stop();
    } else if (anyEnabled && !memoryDiagnosticsTimer->isActive()) {
        memoryDiagnosticsTimer->start();
    }
}

namespace {

// One program, ONE whole-process measurement (2026-09-01). The survey
// below (process counters, address-space sweep, heap walk, Qt census,
// allocation ledger) describes the whole application, but it was wired
// to each Session's timer — so six characters each surveyed the entire
// process every minute and wrote the same numbers six times. Five of
// those six were pure waste, and the survey is NOT cheap (a heap walk
// plus a ~26,000-object census). Whichever session's timer fires first
// in a given minute claims the survey; the rest skip it.
QAtomicInteger<qint64> processSurveyClaimMs{0};
QString processSurveyFileDate;
QString processSurveyFileStamp;

bool claimProcessSurvey() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 previous = processSurveyClaimMs.loadAcquire();
    if (now - previous < 55000) return false;
    return processSurveyClaimMs.testAndSetOrdered(previous, now);
}

} // namespace

QString Session::memoryProcessDiagnosticsPath() {
    const QString today =
        QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    if (processSurveyFileDate != today) {
        processSurveyFileDate = today;
        processSurveyFileStamp = today + QLatin1Char('_')
            + QTime::currentTime().toString(QStringLiteral("HH-mm-ss"));
    }
    return QStringLiteral("%1/memory-process-%2.log")
        .arg(memoryDiagnosticsDirectory, processSurveyFileStamp);
}

QString Session::memoryDiagnosticsPath() {
    // File-per-start plus midnight rollover (user directive 2026-08-28,
    // matching Lich's file-per-session logging).
    const QString today =
        QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    if (memoryDiagnosticsFileDate != today) {
        memoryDiagnosticsFileDate = today;
        memoryDiagnosticsFileStamp = today + QLatin1Char('_')
            + QTime::currentTime().toString(QStringLiteral("HH-mm-ss"));
    }
    return QStringLiteral("%1/memory-engine-%2-%3.log")
        .arg(memoryDiagnosticsDirectory, memoryDiagnosticsCharacter,
             memoryDiagnosticsFileStamp);
}

void Session::appendMemoryDiagnosticsLines(const QStringList& lines) {
    if (memoryDiagnosticsDirectory.isEmpty() || lines.isEmpty())
        return;
    QFile file(memoryDiagnosticsPath());
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream out(&file);
    const QString stamp =
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    for (const QString& line : lines)
        out << stamp << " engine " << line << "\n";
}

void Session::writeMemoryDiagnostics() {
    if (memoryDiagnosticsDirectory.isEmpty()
            || memoryDiagnosticsCharacter.isEmpty()
            || mainWindow == nullptr)
        return;

    // Engine-side numbers: request them from the engine thread; they are
    // appended by appendMemoryDiagnosticsLines when the signal lands.
    if (memoryEngineSnapshotEnabled && engineSession != nullptr) {
        QMetaObject::invokeMethod(engineSession, "publishMemoryDiagnostics",
                                  Qt::QueuedConnection);
    }
    if (!memoryHeapWatchEnabled)
        return;

    const QString stamp =
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));

    // Per-character part: this session's own windows and their text.
    {
        QFile characterFile(memoryDiagnosticsPath());
        if (characterFile.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream characterOut(&characterFile);
            qint64 totalCharacters = 0;
            QStringList perWindow;
            auto recordDocument = [&](const QString& name,
                                      QTextDocument* document) {
                if (document == nullptr)
                    return;
                totalCharacters += document->characterCount();
                perWindow.append(name + QLatin1Char('=')
                                 + QString::number(document->characterCount()));
            };
            WindowFacade* facade = mainWindow->getWindowFacade();
            if (QPlainTextEdit* game = facade->getGameWindow())
                recordDocument(QStringLiteral("main"), game->document());
            for (QDockWidget* dock : facade->getDockWindows()) {
                QWidget* widget = dock->widget();
                if (widget == nullptr)
                    continue;
                const QString name = dock->objectName().isEmpty()
                    ? dock->windowTitle() : dock->objectName();
                if (QPlainTextEdit* edit =
                        qobject_cast<QPlainTextEdit*>(widget)) {
                    recordDocument(name, edit->document());
                    continue;
                }
                if (QTextEdit* rich = qobject_cast<QTextEdit*>(widget)) {
                    recordDocument(name, rich->document());
                    continue;
                }
                int index = 0;
                const auto plainChildren =
                    widget->findChildren<QPlainTextEdit*>();
                for (QPlainTextEdit* edit : plainChildren) {
                    recordDocument(index == 0 ? name
                                              : name + QString::number(index),
                                   edit->document());
                    ++index;
                }
                const auto richChildren = widget->findChildren<QTextEdit*>();
                for (QTextEdit* edit : richChildren) {
                    recordDocument(index == 0 ? name
                                              : name + QString::number(index),
                                   edit->document());
                    ++index;
                }
            }
            characterOut << stamp << " documents total_kb="
                         << (totalCharacters * 2) / 1024;
            if (!perWindow.isEmpty())
                characterOut << " " << perWindow.join(QLatin1Char(' '));
            characterOut << "\n";
        }
    }

    // Whole-process survey: one measurement for the whole application,
    // claimed by whichever session's timer gets there first this minute.
    if (!claimProcessSurvey())
        return;
    QFile file(memoryProcessDiagnosticsPath());
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream out(&file);

#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters;
    memset(&counters, 0, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
            sizeof(counters))) {
        out << stamp << " process private_mb="
            << QString::number(
                   counters.PrivateUsage / (1024.0 * 1024.0), 'f', 1)
            << " working_set_mb="
            << QString::number(
                   counters.WorkingSetSize / (1024.0 * 1024.0), 'f', 1)
            << "\n";
    }
#endif

#ifdef Q_OS_WIN
    // Whole-address-space sweep (comprehensive pass, 2026-08-28): every
    // committed byte lands in a bucket, so growth cannot hide in an
    // unmeasured container - ours, Frostbite-inherited, or Qt-internal.
    {
        MEMORY_BASIC_INFORMATION info;
        quint64 commitPrivate = 0;
        quint64 commitImage = 0;
        quint64 commitMapped = 0;
        quint64 reservePrivate = 0;
        quint64 address = 0;
        int regions = 0;
        while (VirtualQuery(reinterpret_cast<LPCVOID>(
                   static_cast<quintptr>(address)), &info, sizeof(info))
               == sizeof(info)) {
            const quint64 size = quint64(info.RegionSize);
            if (info.State == MEM_COMMIT) {
                if (info.Type == MEM_PRIVATE) commitPrivate += size;
                else if (info.Type == MEM_IMAGE) commitImage += size;
                else if (info.Type == MEM_MAPPED) commitMapped += size;
            } else if (info.State == MEM_RESERVE
                       && info.Type == MEM_PRIVATE) {
                reservePrivate += size;
            }
            ++regions;
            const quint64 next =
                quint64(reinterpret_cast<quintptr>(info.BaseAddress)) + size;
            if (next <= address || regions > 200000) break;
            address = next;
        }
        out << stamp << " vmem regions=" << regions
            << " commit_private_mb="
            << QString::number(commitPrivate / (1024.0 * 1024.0), 'f', 1)
            << " commit_image_mb="
            << QString::number(commitImage / (1024.0 * 1024.0), 'f', 1)
            << " commit_mapped_mb="
            << QString::number(commitMapped / (1024.0 * 1024.0), 'f', 1)
            << " reserve_private_mb="
            << QString::number(reservePrivate / (1024.0 * 1024.0), 'f', 1)
            << "\n";
    }

    // Live-vs-held per heap: flat allocated + growing committed means the
    // allocator retains freed memory (fragmentation); growing allocated
    // means genuinely live data is accumulating somewhere.
    {
        struct GraySummary {
            DWORD cb;
            SIZE_T cbAllocated;
            SIZE_T cbCommitted;
            SIZE_T cbReserved;
            SIZE_T cbMaxReserve;
        };
        typedef BOOL(WINAPI* HeapSummaryFn)(HANDLE, DWORD, GraySummary*);
        static HeapSummaryFn heapSummaryFn =
            reinterpret_cast<HeapSummaryFn>(reinterpret_cast<void*>(
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                               "HeapSummary")));
        if (heapSummaryFn != nullptr) {
            HANDLE heaps[64];
            const DWORD heapCount = GetProcessHeaps(64, heaps);
            quint64 allocated = 0;
            quint64 committed = 0;
            QStringList perHeap;
            for (DWORD index = 0; index < heapCount && index < 64; ++index) {
                GraySummary summary;
                memset(&summary, 0, sizeof(summary));
                summary.cb = sizeof(summary);
                if (heapSummaryFn(heaps[index], 0, &summary)) {
                    allocated += summary.cbAllocated;
                    committed += summary.cbCommitted;
                    // Per-heap split (2026-08-28): the growing heap names
                    // the owning allocator family (CRT default heap vs a
                    // library's private heap).
                    perHeap.append(QStringLiteral("h%1=%2/%3")
                        .arg(index)
                        .arg(summary.cbAllocated / (1024.0 * 1024.0), 0,
                             'f', 1)
                        .arg(summary.cbCommitted / (1024.0 * 1024.0), 0,
                             'f', 1));
                }
            }
            out << stamp << " heaps count=" << heapCount
                << " allocated_mb="
                << QString::number(allocated / (1024.0 * 1024.0), 'f', 1)
                << " committed_mb="
                << QString::number(committed / (1024.0 * 1024.0), 'f', 1);
            if (!perHeap.isEmpty())
                out << " " << perHeap.join(QLatin1Char(' '));
            out << "\n";
        }
    }
#endif

    // Qt object census: leaked per-event QObjects (the classic Qt leak)
    // climb here in lockstep with memory even when no named container grows.
    {
        int objectCount = 0;
        const QWidgetList topLevels = QApplication::topLevelWidgets();
        for (QWidget* top : topLevels)
            objectCount += 1 + top->findChildren<QObject*>().size();
        out << stamp << " qt widgets=" << QApplication::allWidgets().size()
            << " top_levels=" << topLevels.size()
            << " objects=" << objectCount << "\n";
    }

    // Allocation ledger: the top unfreed call sites. The growth's owner
    // is whichever stacks' live_kb climbs minute over minute.
    if (MemTracker::installed()) {
        MemTracker::Totals totals;
        const QStringList sites = MemTracker::reportTop(12, &totals);
        out << stamp << " alloc tracked_live_mb="
            << QString::number(totals.liveBytes / (1024.0 * 1024.0), 'f', 1)
            << " live_count=" << totals.liveCount
            << " sites=" << totals.siteCount
            << " untracked_frees=" << totals.untrackedFrees << "\n";
        for (const QString& site : sites)
            out << stamp << " alloc " << site << "\n";
    }
}

void Session::rewireLoggerConnections() {
    for (const QMetaObject::Connection& connection : loggerDataConnections)
        disconnect(connection);
    loggerDataConnections.clear();
    if (sessionLogger == nullptr)
        return;

    mainWindow->getWindowFacade()->setVisibleTextPublicationEnabled(
        sessionLogger->needsVisibleText());
    if (sessionLogger->needsVisibleText()) {
        loggerDataConnections.append(connect(
            mainWindow->getWindowFacade(), &WindowFacade::visibleTextWritten,
            sessionLogger, &GrayEngine::SessionLogger::recordVisibleText));
    }
    if (!sessionLogger->needsDebugTransport())
        return;

    loggerDataConnections.append(connect(
        tcpClient, &TcpClient::transportConnected,
        sessionLogger, &GrayEngine::SessionLogger::recordTransportConnected));
    loggerDataConnections.append(connect(
        tcpClient, &TcpClient::transportDisconnected,
        sessionLogger, &GrayEngine::SessionLogger::recordTransportDisconnected));
    loggerDataConnections.append(connect(
        tcpClient, &TcpClient::transportBytesRead,
        sessionLogger, &GrayEngine::SessionLogger::recordInboundBytes));
    loggerDataConnections.append(connect(
        tcpClient, &TcpClient::transportBytesWritten,
        sessionLogger, &GrayEngine::SessionLogger::recordOutboundBytes));
    loggerDataConnections.append(connect(
        getEngineSession(),
        &GrayEngine::EngineSession::commandTransactionCompleted,
        sessionLogger, &GrayEngine::SessionLogger::recordCommandTransaction));
}

bool Session::persistLoggerSetting(const QString& fieldId,
                                   const QVariant& value, QString* error) {
    if (loggerConfiguration == nullptr) {
        if (error)
            *error = QStringLiteral("Logger configuration is unavailable.");
        return false;
    }
    QString snapshotError;
    const GrayEngine::ConfigurationScopeSnapshot snapshot =
        loggerConfiguration->snapshot(loggerScopeId, &snapshotError);
    if (!snapshotError.isEmpty()) {
        if (error)
            *error = snapshotError;
        return false;
    }
    const GrayEngine::ConfigurationCommitResult result =
        loggerConfiguration->commit(
            loggerScopeId, snapshot.revision,
            {{fieldId, value, false}});
    if (!result.committed) {
        QString message = result.error;
        if (message.isEmpty() && !result.issues.isEmpty())
            message = result.issues.first().message;
        if (error)
            *error = message.isEmpty()
                ? QStringLiteral("Logger setting could not be saved.") : message;
        return false;
    }
    reloadLoggerSettings();
    return true;
}

void Session::writeLoggerMessage(const QString& text, bool error) {
    QString html = text.toHtmlEscaped();
    html.replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
    const QString color = error ? QStringLiteral("#cc3333")
                                : QStringLiteral("#6699cc");
    mainWindow->getWindowFacade()->writeGameWindow(
        QStringLiteral("<font color=\"%1\">[Logger] %2</font>")
            .arg(color, html).toUtf8());
}

bool Session::handleLoggerCommand(const QString& text) {
    const QString command = text.trimmed();
    if (command.compare(QStringLiteral(".logger"), Qt::CaseInsensitive) != 0
        && !command.startsWith(QStringLiteral(".logger "),
                               Qt::CaseInsensitive)) {
        return false;
    }
    if (sessionLogger == nullptr) {
        writeLoggerMessage(QStringLiteral("Logger is unavailable."), true);
        return true;
    }

    const QString arguments = command.mid(QStringLiteral(".logger").size()).trimmed();
    if (arguments.isEmpty()
        || arguments.compare(QStringLiteral("status"), Qt::CaseInsensitive) == 0) {
        writeLoggerMessage(sessionLogger->statusText());
        return true;
    }
    if (arguments.compare(QStringLiteral("open"), Qt::CaseInsensitive) == 0) {
        const QString directory = sessionLogger->rootDirectory();
        QDir().mkpath(directory);
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
            writeLoggerMessage(QStringLiteral("Could not open %1").arg(directory), true);
        return true;
    }

    const int separator = arguments.indexOf(QLatin1Char(' '));
    const QString action = (separator < 0 ? arguments : arguments.left(separator))
        .trimmed().toLower();
    QString value = separator < 0 ? QString() : arguments.mid(separator + 1).trimmed();
    QString field;
    if (action == QStringLiteral("normal"))
        field = QStringLiteral("logging.normal_enabled");
    else if (action == QStringLiteral("error")
             || action == QStringLiteral("errors"))
        field = QStringLiteral("logging.error_enabled");
    else if (action == QStringLiteral("debug"))
        field = QStringLiteral("logging.debug_enabled");

    if (!field.isEmpty()) {
        const QString lower = value.toLower();
        if (lower != QStringLiteral("on") && lower != QStringLiteral("off")) {
            writeLoggerMessage(
                QStringLiteral("Use .logger %1 on or .logger %1 off").arg(action),
                true);
            return true;
        }
        QString error;
        if (!persistLoggerSetting(field, lower == QStringLiteral("on"), &error))
            writeLoggerMessage(error, true);
        else
            writeLoggerMessage(QStringLiteral("%1 logging is %2.")
                .arg(action, lower));
        return true;
    }

    if (action == QStringLiteral("path")) {
        if (value.isEmpty()) {
            writeLoggerMessage(QStringLiteral("Directory: %1")
                .arg(QDir::toNativeSeparators(sessionLogger->rootDirectory())));
            return true;
        }
        if (value.size() >= 2
            && ((value.startsWith(QLatin1Char('"'))
                 && value.endsWith(QLatin1Char('"')))
                || (value.startsWith(QLatin1Char('\''))
                    && value.endsWith(QLatin1Char('\''))))) {
            value = value.mid(1, value.size() - 2);
        }
        QString error;
        if (!persistLoggerSetting(QStringLiteral("logging.directory"),
                                  value, &error))
            writeLoggerMessage(error, true);
        else
            writeLoggerMessage(QStringLiteral("Directory: %1")
                .arg(QDir::toNativeSeparators(sessionLogger->rootDirectory())));
        return true;
    }

    writeLoggerMessage(QStringLiteral(
        "Commands: .logger status | normal on/off | errors on/off | "
        "debug on/off | path \"folder\" | open"), true);
    return true;
}

bool Session::openConnection(QString host, QString port, QString key) {
    const bool connected = tcpClient->connectToHost(host, port, key);
    if (!connected && reconnectInFlight_) {
        reconnectInFlight_ = false;
        reconnect_->onAttemptFailed(
            QStringLiteral("the game socket did not connect"));
    }
    return connected;
}

// ---- Automatic reconnect -------------------------------------------------

void Session::bindReconnect() {
    // Menu Disconnect and Exit both send "quit" with purpose "disconnect".
    connect(tcpClient, &TcpClient::transportBytesWritten, this,
            [this](QByteArray, qint64, int, bool, QString purpose, QString) {
        if (purpose == QStringLiteral("disconnect"))
            reconnect_->noteUserQuit();
    });
    // Application shutdown: nothing reconnects.
    connect(qApp, &QCoreApplication::aboutToQuit, this,
            [this]() { reconnect_->noteShutdown(); });
    // Game-ready on the new link (first prompt) and the first room.
    connect(engineSession, &GrayEngine::EngineSession::connectionStateChanged,
            this, [this](bool online) {
        if (online) {
            reconnectInFlight_ = false;
            reconnect_->onConnected();
        }
    });
    connect(engineBridge, &GrayEngine::ParserSignalBridge::roomUpdatedWithProvenance,
            this, [this](qint64) { reconnect_->onRoomObserved(); });

    connect(reconnect_, &GrayEngine::ReconnectController::note,
            this, &Session::writeReconnectNote);
    connect(reconnect_, &GrayEngine::ReconnectController::reconnectRequested,
            this, &Session::startReconnectAttempt);
    connect(reconnect_, &GrayEngine::ReconnectController::recoveryRequested,
            this, &Session::runReconnectRecovery);
    connect(reconnect_,
            &GrayEngine::ReconnectController::masterTrainRestartRequested,
            this, &Session::restartMasterTrain);
}

void Session::noteUserClose() {
    reconnect_->noteUserQuit();
}

void Session::reconnectAttemptFailed(const QString& reason) {
    reconnectInFlight_ = false;
    reconnect_->onAttemptFailed(reason);
}

void Session::writeReconnectNote(const QString& line) {
    mainWindow->getWindowFacade()->writeGameWindow(
        QStringLiteral("<font color=\"#6699cc\">[Reconnect] %1</font>")
            .arg(line.toHtmlEscaped()).toUtf8());
    if (sessionLogger != nullptr)
        sessionLogger->recordNote(QStringLiteral("RECONNECT"), line);
}

void Session::handleDisconnected(bool masterTrainWasRunning) {
    // Settings are read at the drop so Studio edits apply to the next one.
    bool enabled = false;
    int grace = 45;
    int attempts = 5;
    int perHour = 0;
    if (loggerConfiguration != nullptr && !loggerScopeId.isEmpty()) {
        const auto lookup = [this](const QString& field) {
            return loggerConfiguration->lookup(loggerScopeId, field);
        };
        const GrayEngine::ConfigurationLookupResult on =
            lookup(QStringLiteral("connection.auto_reconnect"));
        if (on.ok() && on.value.isValid()) enabled = on.value.toBool();
        const GrayEngine::ConfigurationLookupResult graceValue =
            lookup(QStringLiteral("connection.reconnect_grace_seconds"));
        if (graceValue.ok() && graceValue.value.isValid())
            grace = graceValue.value.toInt();
        const GrayEngine::ConfigurationLookupResult attemptsValue =
            lookup(QStringLiteral("connection.reconnect_max_attempts"));
        if (attemptsValue.ok() && attemptsValue.value.isValid())
            attempts = attemptsValue.value.toInt();
        const GrayEngine::ConfigurationLookupResult perHourValue =
            lookup(QStringLiteral("connection.reconnects_per_hour"));
        if (perHourValue.ok() && perHourValue.value.isValid())
            perHour = perHourValue.value.toInt();
    }
    // A window without a saved character (classic single-window mode)
    // has nothing to log back in with.
    if (mainWindow->getCharacterKey().isEmpty()) enabled = false;
    if (mainWindow->closingRequested()) reconnect_->noteUserQuit();
    reconnectInFlight_ = false;
    reconnect_->configure(enabled, grace, attempts, perHour);
    reconnect_->onDisconnected(masterTrainWasRunning);
}

bool Session::characterConnectedElsewhere() const {
    const QString key = mainWindow->getCharacterKey();
    if (key.isEmpty()) return false;
    const QWidgetList tops = QApplication::topLevelWidgets();
    for (QWidget* top : tops) {
        MainWindow* other = qobject_cast<MainWindow*>(top);
        if (other == nullptr || other == mainWindow) continue;
        if (other->getCharacterKey().compare(key, Qt::CaseInsensitive) == 0
                && other->isGameConnected())
            return true;
    }
    return false;
}

void Session::startReconnectAttempt(int attempt) {
    Q_UNUSED(attempt);
    if (QCoreApplication::closingDown()) {
        reconnect_->noteShutdown();
        return;
    }
    if (characterConnectedElsewhere()) {
        reconnect_->cancel(QStringLiteral(
            "%1 is already connected in another window")
            .arg(mainWindow->getCharacterKey()));
        return;
    }
    SessionLaunchDialog* launcher = SessionLaunchDialog::instance();
    if (launcher == nullptr) {
        reconnect_->onAttemptFailed(
            QStringLiteral("the Sessions window is not available"));
        return;
    }
    QString error;
    reconnectInFlight_ = true;
    if (!launcher->reconnect(mainWindow, &error)) {
        reconnectInFlight_ = false;
        reconnect_->onAttemptFailed(error);
    }
}

void Session::runReconnectRecovery() {
    // Started exactly like the engine's own login scripts (afk,
    // profit-tracker-service): by name through runScriptByName on the engine
    // thread. The outcome is read from the supervisor record on that
    // same thread when the script's lifecycle ends.
    GrayEngine::EngineSession* engine = engineSession;
    QMetaObject::invokeMethod(engine, [this, engine]() {
        QString error;
        qint64 scriptId = 0;
        if (!engine->runScriptByName(QStringLiteral("reconnect-recovery"),
                                     {}, &error, &scriptId)) {
            QMetaObject::invokeMethod(this, [this, error]() {
                reconnect_->onRecoveryFinished(false, error);
            });
            return;
        }
        const auto report = [this, engine, scriptId]() {
            const GrayEngine::ScriptRecord record =
                engine->scriptSupervisor()->record(scriptId);
            const bool ok =
                record.state == GrayEngine::ScriptLifecycleState::Finished
                && record.error.isEmpty();
            QString detail = record.error;
            if (!ok && detail.isEmpty())
                detail = record.state == GrayEngine::ScriptLifecycleState::Stopped
                    ? QStringLiteral("reconnect-recovery was stopped")
                    : QStringLiteral("reconnect-recovery did not finish cleanly");
            QMetaObject::invokeMethod(this, [this, ok, detail]() {
                reconnect_->onRecoveryFinished(ok, detail);
            });
        };
        // A recovery with nothing to send (already standing, a crafting
        // record present) runs to its end INSIDE runScriptByName, before
        // any listener exists: the end was never heard and the reconnect
        // sat at "recovering" with master-train never restarted (Braxa,
        // live 2026-09-21, twice). Look at the record first.
        const GrayEngine::ScriptLifecycleState now =
            engine->scriptSupervisor()->record(scriptId).state;
        if (now != GrayEngine::ScriptLifecycleState::Running
                && now != GrayEngine::ScriptLifecycleState::Unknown) {
            report();
            return;
        }
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection = connect(engine,
                &GrayEngine::EngineSession::scriptLifecycleEnded, engine,
                [scriptId, connection, report](qint64 endedId) {
            if (endedId != scriptId) return;
            disconnect(*connection);
            report();
        });
    });
}

void Session::restartMasterTrain() {
    GrayEngine::EngineSession* engine = engineSession;
    const QString name = reconnectScript_.isEmpty()
        ? QStringLiteral("master-train") : reconnectScript_;
    QMetaObject::invokeMethod(engine, [this, engine, name]() {
        QString error;
        const bool started = engine->runScriptByName(name, {}, &error);
        QMetaObject::invokeMethod(this, [this, started, error, name]() {
            writeReconnectNote(started
                ? QStringLiteral("%1 restarted.").arg(name)
                : QStringLiteral("%1 could not be restarted: %2").arg(name, error));
        });
    });
}

void Session::openLocalConnection(QString port) {
    tcpClient->connectToLocalPort(port);
}

void Session::bindToolBar() {
    // GrayDR keeps only the five compact vitals indicators in the toolbar.
    connect(xmlParser, SIGNAL(updateVitals(QString, QString)), mainWindow->getToolbar(),
            SLOT(updateVitals(QString, QString)));
}

void Session::bindCommandLine() {
    // The engine bridge publishes the endpoint immediately and computes its
    // aligned remainder; the UI and scripts therefore see the same clock.
    connect(engineBridge, SIGNAL(roundtimeChanged(int)), mainWindow->getCommandLine()->getRoundtimeDisplay(),
            SLOT(setTimer(int)));
    connect(xmlParser, SIGNAL(setCastTimer(int)),
            mainWindow->getCommandLine()->getRoundtimeDisplay(), SLOT(setCastTimer(int)));
}

void Session::bindWindowFacade() {
    // Connect events from xmlparser to WindowFacade.
    // NOTE: writeText -> writeGameText is connected in the constructor
    // BEFORE the engine bridge exists (display-before-engine law).
    connect(xmlParser, SIGNAL(registerStreamWindow(QString, QString)),
            mainWindow->getWindowFacade(), SLOT(registerStreamWindow(QString, QString)));
    connect(xmlParser, SIGNAL(writeStreamWindow(QString, QString)), mainWindow->getWindowFacade(),
            SLOT(writeStreamWindow(QString, QString)));
    connect(xmlParser, SIGNAL(clearStreamWindow(QString)), mainWindow->getWindowFacade(),
            SLOT(clearStreamWindow(QString)));
}

void Session::bindWindows() {
    // Connect events from xmlparser to stand-alone windows
    connect(xmlParser, SIGNAL(updateConversationsWindow(QString)),
            mainWindow->getWindowFacade()->getConversationsWindow(), SLOT(write(QString)));
    connect(xmlParser, SIGNAL(updateRoomWindow()), mainWindow->getWindowFacade()->getRoomWindow(),
            SLOT(write()));
    connect(xmlParser, SIGNAL(updateRoomWindowTitle(QString)),
            mainWindow->getWindowFacade()->getRoomWindow(), SLOT(setTitle(QString)));
    connect(xmlParser, SIGNAL(updateExpWindow(QString, QString)),
            mainWindow->getWindowFacade()->getExpWindow(), SLOT(write(QString, QString)));
    connect(xmlParser, SIGNAL(updateThoughtsWindow(QString)),
            mainWindow->getWindowFacade()->getThoughtsWindow(), SLOT(write(QString)));
    connect(xmlParser, SIGNAL(updateSpellWindow(QString)),
            mainWindow->getWindowFacade()->getSpellWindow(), SLOT(write(QString)));

    // Active Scripts: rebuild the tree on any module-status change or
    // script lifecycle boundary, plus a 1s tick so elapsed clocks move.
    // The window and .list read the SAME registry, so they cannot
    // disagree (list_issues.md acceptance). The renderer consumes the
    // engine's published value snapshot, never the live registries —
    // the read stays valid when engines move to their own threads.
    connect(engineSession, &GrayEngine::EngineSession::activeScriptsStatus,
            this, &Session::renderActiveScripts);
    connect(engineSession->moduleStatusRegistry(),
            &GrayEngine::ModuleStatusRegistry::changed,
            this, &Session::refreshActiveScripts);
    connect(engineSession, &GrayEngine::EngineSession::scriptLifecycleEnded,
            this, [this](qint64) { refreshActiveScripts(); });
    activeScriptsTimer = new QTimer(this);
    activeScriptsTimer->setObjectName(QStringLiteral("active-scripts-tick"));
    activeScriptsTimer->setInterval(1000);
    connect(activeScriptsTimer, &QTimer::timeout,
            this, &Session::refreshActiveScripts);
    activeScriptsTimer->start();
}

void Session::refreshActiveScripts() {
    ActiveScriptsWindow* window =
        mainWindow->getWindowFacade()->getActiveScriptsWindow();
    if (window == nullptr) return;
    // Skip the per-second rebuild while the dock is hidden; the next
    // tick after it becomes visible repaints current state.
    if (!window->getDockWidget()->isVisible()) return;
    // Direct call today; a queued invocation once the engine session
    // lives on its own thread. The reply arrives via activeScriptsStatus.
    QMetaObject::invokeMethod(engineSession,
                              &GrayEngine::EngineSession::publishActiveScriptsStatus);
}

void Session::renderActiveScripts(
        QList<GrayEngine::ActiveScriptStatusRow> statusRows) {
    ActiveScriptsWindow* window =
        mainWindow->getWindowFacade()->getActiveScriptsWindow();
    if (window == nullptr) return;
    if (!window->getDockWidget()->isVisible()) return;
    QList<ActiveScriptRow> rows;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto clock = [nowMs](qint64 sinceMs) {
        const qint64 seconds = qMax<qint64>(0, (nowMs - sinceMs) / 1000);
        return QStringLiteral("%1:%2:%3")
            .arg(seconds / 3600, 2, 10, QLatin1Char('0'))
            .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    };
    for (const GrayEngine::ActiveScriptStatusRow& status : statusRows) {
        ActiveScriptRow row;
        row.depth = status.depth;
        row.label = status.isScript
            ? QFileInfo(status.label).completeBaseName() : status.label;
        row.state = status.state;
        if (status.state == QStringLiteral("cooldown")
                && status.deadlineMs > nowMs) {
            const qint64 left = (status.deadlineMs - nowMs) / 1000;
            row.state += QStringLiteral(" %1:%2")
                .arg(left / 60, 2, 10, QLatin1Char('0'))
                .arg(left % 60, 2, 10, QLatin1Char('0'));
        }
        row.elapsed = clock(status.activatedAtMs);
        row.detail = status.detail;
        rows.append(row);
    }
    window->setRows(rows);
}

void Session::bindMainWindow() {
    // Connect events from xmlparser to MainWindow.
    connect(xmlParser, SIGNAL(setMainTitle(QString)), mainWindow, SLOT(setMainTitle(QString)));
}

void Session::connectAvailable(bool enable) {
    mainWindow->enableConnectButton(enable);
}

void Session::connectStarted() {
    mainWindow->getWindowFacade()->writeGameWindow("Connecting ...");
}

void Session::connectSucceeded() {
    mainWindow->getWindowFacade()->writeGameWindow("Connection established.");
}

void Session::writeMessage(QString reason) {
    mainWindow->getWindowFacade()->writeGameWindow("<br><br>"
                                                   "*<br>"
                                                   "* "
                                                   + reason.toLocal8Bit()
                                                   + "<br>"
                                                     "*<br>"
                                                     "<br><br>");
}

void Session::unstuck() {
    mainWindow->getWindowFacade()->writeGameWindow("Attempting to unstuck ...");
    emit flushCache();
}


// One place for the window's own messages, so a missing map or a refused
// route reads like every other engine line in the story window.
void Session::writeMapLine(const QString& text) {
    mainWindow->getWindowFacade()->writeGameWindow(
        QStringLiteral("[map] %1").arg(text.toHtmlEscaped()).toUtf8());
}

// --------------------------------------------------------------- map window
// ".map" shows the community-drawn picture your room is on, with your room
// ringed and every other room clickable to travel there. Where no picture
// exists (about a quarter of the game), or when the "Drawn" button is
// down, a map is drawn from the travel data instead (engine/drawnmap.h).
//
// MapComposer (gui/mapcomposer.h) does the resolving so the window never
// touches the travel pack, and so a test can render the same picture
// without a game session.

MapComposer* Session::composer() {
    if (mapComposer == nullptr) {
        bool graphAvailable = false;
        GrayEngine::TravelPackRuntime& pack = sharedTravelPack(&graphAvailable);
        if (!graphAvailable) return nullptr;
        mapComposer = new MapComposer(&pack, &sharedRoomMarks());
        mapComposer->setPictureDirectory(QDir::cleanPath(
            QCoreApplication::applicationDirPath() + QStringLiteral("/game-data/maps")));
    }
    return mapComposer;
}

void Session::openMapWindow(QString argument) {
    Q_UNUSED(argument)  // reserved for ".map <name>" search
    if (composer() == nullptr) {
        writeMapLine(
            QStringLiteral("the travel map is not loaded"));
        return;
    }
    if (mapWindow == nullptr) {
        mapWindow = new MapPictureWindow();
        mapWindow->setKeyboardTarget(mainWindow->getCommandLine());
        connect(mapWindow, &MapPictureWindow::travelRequested,
                this, &Session::travelToMapRoom);
        connect(mapWindow, &MapPictureWindow::pictureRequested,
                this, &Session::showMapPicture);
        connect(mapWindow, &MapPictureWindow::homeRequested,
                this, &Session::mapHome);
        connect(mapWindow, &MapPictureWindow::drawnMapToggled,
                this, &Session::onDrawnMapToggled);
        connect(mapWindow, &MapPictureWindow::waterRoomsSeen,
                this, &Session::rememberWaterRooms);
        connect(mapWindow, &MapPictureWindow::commandRequested,
                this, &Session::onMapCommand);
    }
    mapWindow->show();
    mapWindow->raise();
    mapWindow->activateWindow();
    mapWindow->setFocus();  // so keys typed over the map reach the game
    refreshMapWindow();
}

void Session::refreshMapWindow() {
    // Costs nothing while the window is closed, which is almost always.
    if (mapWindow == nullptr || !mapWindow->isVisible()) return;
    MapComposer* maps = composer();
    if (maps == nullptr) return;

    const qint64 roomId = currentMapRoom();
    if (roomId <= 0) {
        mapWindow->showNoMap(tr("Waiting for a room number"));
        return;
    }

    QString image = maps->imageOfRoom(roomId);
    // One move off a picture (a yard behind "go gate", a stable): stay on
    // that picture, ringed on its dashed square, instead of switching to
    // a two-room drawing (Brachius 2026-10-11).
    if (image.isEmpty()) image = maps->nearbyPicture(roomId);
    const bool onPicture = !image.isEmpty();

    // A neighbouring map the user asked for stays up until the character
    // reaches it (or "Where I am").
    if (pinnedDrawnRoot > 0) {
        if (drawnMap.contains(roomId) && drawnMap.rootRoomId == pinnedDrawnRoot)
            pinnedDrawnRoot = 0;
        else {
            showDrawnMapFor(pinnedDrawnRoot);
            return;
        }
    }
    if (!pinnedMapImage.isEmpty()) {
        if (onPicture && image == pinnedMapImage)
            pinnedMapImage.clear();
        else {
            showPictureMap(pinnedMapImage, roomId);
            return;
        }
    }
    if (mapWindow->drawnMapWanted() || !onPicture) {
        showDrawnMapFor(roomId);
        return;
    }
    showPictureMap(image, roomId);
}

void Session::showPictureMap(const QString& image, qint64 roomId) {
    MapComposer* maps = composer();
    if (maps == nullptr) return;
    const MapComposition map = maps->compose(image, roomId);
    const QString picturePath = QDir::cleanPath(
        QCoreApplication::applicationDirPath()
        + QStringLiteral("/game-data/maps/") + image);
    mapWindow->setExits(maps->exits(roomId));
    mapWindow->showMap(image, picturePath, map.boxes, map.links, roomId);
    mapWindow->setNeighbourMaps(map.neighbours);
}

void Session::onMapCommand(QString command) {
    // Exactly as if typed on the command line: echoed, sent, in history.
    if (command.trimmed().isEmpty()) return;
    mainWindow->getCommandLine()->writeCommand(command.trimmed());
}

void Session::showDrawnMapFor(qint64 roomId) {
    bool graphAvailable = false;
    GrayEngine::TravelPackRuntime& pack = sharedTravelPack(&graphAvailable);
    MapComposer* maps = composer();
    if (!graphAvailable || maps == nullptr) return;
    // Keep the drawing anchored while the character stays inside it, so
    // the squares do not shuffle with every step; re-root when they leave.
    const qint64 root = drawnMap.contains(roomId) && drawnMap.rootRoomId > 0
        ? drawnMap.rootRoomId : roomId;
    drawnMap = GrayEngine::buildDrawnMap(
        pack.graph(), root,
        [maps](qint64 id) { return maps->imageOfRoom(id); },
        &sharedRoomMarks());
    const qint64 current = currentMapRoom();
    mapWindow->setExits(current > 0 ? maps->exits(current) : QList<MapExit>());
    mapWindow->showDrawnMap(drawnMap, current);
}

qint64 Session::currentMapRoom() {
    // Andreshlew sends "(**)" (or a number the map lacks): the same room
    // the engine settled on (Brachius 2026-11-01).
    bool numeric = false;
    const qint64 room = GrayEngine::ParserSignalBridge::resolvedRoomNumber(
        gameDataContainer->getRoomNumber(), gameDataContainer->getRoomName(),
        gameDataContainer->getRoomDesc()).toLongLong(&numeric);
    return numeric && room > 0 ? room : 0;
}

void Session::showMapPicture(QString image) {
    if (mapWindow == nullptr) return;
    pinnedMapImage = image;
    pinnedDrawnRoot = 0;
    refreshMapWindow();
}

void Session::mapHome() {
    pinnedMapImage.clear();
    pinnedDrawnRoot = 0;
    refreshMapWindow();
}

void Session::onDrawnMapToggled(bool wanted) {
    Q_UNUSED(wanted)
    pinnedMapImage.clear();
    pinnedDrawnRoot = 0;
    drawnMap = GrayEngine::DrawnMap();
    refreshMapWindow();
}

void Session::rememberWaterRooms(QList<qint64> roomIds) {
    sharedRoomMarks().markMany(roomIds, GrayEngine::RoomMark::WaterFromPicture);
}

void Session::travelToMapRoom(qint64 roomId) {
    if (travelSession == nullptr) {
        writeMapLine(
            QStringLiteral("travel is not available"));
        return;
    }
    // Map-window travel is the one place a Session calls straight into the
    // travel session from the GUI thread instead of going through the engine
    // thread. The GUI thread is shared by every character, so lend it to
    // this one for the call; without this the plan/bench lines it writes
    // would be dropped (2026-09-21).
    const GrayEngine::TravelDebug::ScopedSink journal(
        GrayEngine::TravelDebug::registry(), travelJournalSink);
    const GrayEngine::TravelStartResult result =
        travelSession->startToRoom(roomId);
    if (!result.started) {
        writeMapLine(
            QStringLiteral("cannot travel to room %1: %2")
                .arg(roomId)
                .arg(result.diagnostic.isEmpty() ? QStringLiteral("no route")
                                              : result.diagnostic));
    }
}


// ------------------------------------------------------------- LNet chat
// The engine owns the ".chat" word (EngineSession::handleChatCommand);
// this owns the connection. Incoming chat goes to the Thoughts window in
// Lich's display form; our own status lines go to the story window.

void Session::bindChat() {
    chatClient = new LnetClient(this);
    connect(chatClient, &LnetClient::thought, this, [this](QString line) {
        mainWindow->getWindowFacade()->getThoughtsWindow()->write(line);
    });
    connect(chatClient, &LnetClient::status, this, &Session::writeChatLine);
}

void Session::writeChatLine(const QString& text) {
    mainWindow->getWindowFacade()->writeGameWindow(
        QStringLiteral("[chat] %1").arg(text.toHtmlEscaped()).toUtf8());
}

// Identity on LNet is just the character name, which is only known once
// the game has told us who we are; so this runs when the character scope
// is set, never in the constructor.
void Session::applyChatSettings() {
    if (chatClient == nullptr) return;
    // The game only reports the character name after login (xml parser,
    // "char" attribute), but the startup check runs earlier, while the
    // logger is configured. The scope id already carries the name, so
    // fall back to it (live 2026-09-15: "connect at startup" did nothing
    // because the name was still empty at that moment).
    QString name = gameDataContainer->getCharName();
    if (name.isEmpty() && loggerScopeId.startsWith(QStringLiteral("character:")))
        name = loggerScopeId.mid(QStringLiteral("character:").size());
    chatClient->setIdentity(name, QStringLiteral("DR"));
    chatClient->setDefaultChannel(QStringLiteral("dr"));
    if (loggerConfiguration == nullptr || loggerScopeId.isEmpty()) return;
    const GrayEngine::ConfigurationLookupResult password =
        loggerConfiguration->lookup(loggerScopeId, QStringLiteral("chat.lnet_password"));
    if (password.ok() && password.value.isValid())
        chatClient->setPassword(password.value.toString());
}

void Session::maybeAutoConnectChat() {
    applyChatSettings();
    if (chatClient == nullptr || loggerConfiguration == nullptr || loggerScopeId.isEmpty())
        return;
    const GrayEngine::ConfigurationLookupResult on =
        loggerConfiguration->lookup(loggerScopeId, QStringLiteral("chat.connect_at_startup"));
    if (on.ok() && on.value.isValid() && on.value.toBool())
        chatClient->connectToNetwork();
}

void Session::onChatCommand(QString argument) {
    if (chatClient == nullptr) return;
    const QString arg = argument.trimmed();
    if (arg.isEmpty() || arg.compare(QStringLiteral("help"), Qt::CaseInsensitive) == 0) {
        writeChatLine(QStringLiteral("LNet chat. Messages arrive in the Thoughts window."));
        writeChatLine(QStringLiteral(".chat connect | .chat disconnect | .chat who"));
        writeChatLine(QStringLiteral(".chat <message>            say it on the dr channel"));
        writeChatLine(QStringLiteral(".chat :<channel> <message>  say it on another channel"));
        writeChatLine(QStringLiteral(".chat to <name> <message>   private message (also ::<name> <message>)"));
        writeChatLine(QStringLiteral(".chat reply <message>       answer the last private message"));
        writeChatLine(QStringLiteral(".chat tune <channel> | .chat untune <channel>"));
        writeChatLine(QStringLiteral(".chat password <word>       reserve this name on LNet"));
        writeChatLine(QStringLiteral("Connect at startup: Configuration Studio, Character page."));
        return;
    }
    const QString head = arg.section(QLatin1Char(' '), 0, 0).toLower();
    const QString rest = arg.section(QLatin1Char(' '), 1).trimmed();

    if (head == QLatin1String("connect")) {
        applyChatSettings();
        chatClient->connectToNetwork();
    } else if (head == QLatin1String("disconnect")) {
        chatClient->disconnectFromNetwork();
    } else if (head == QLatin1String("who")) {
        chatClient->queryConnected();
    } else if (head == QLatin1String("tune")) {
        if (rest.isEmpty()) writeChatLine(QStringLiteral("tune which channel?"));
        else chatClient->tune(rest.section(QLatin1Char(' '), 0, 0));
    } else if (head == QLatin1String("untune")) {
        if (rest.isEmpty()) writeChatLine(QStringLiteral("untune which channel?"));
        else chatClient->untune(rest.section(QLatin1Char(' '), 0, 0));
    } else if (head == QLatin1String("password")) {
        // Lich stores the password the moment you type it and sends it on
        // the next login; connected or not (live 2026-09-15, Brachius:
        // "password required" with no way to supply one). Saved through the
        // same door Configuration Studio uses, into this character's
        // "Chat: LNet password" field, then used immediately.
        const QString word = rest.section(QLatin1Char(' '), 0, 0);
        if (word.isEmpty()) {
            writeChatLine(QStringLiteral("usage: .chat password <word>"));
        } else if (loggerConfiguration == nullptr || loggerScopeId.isEmpty()) {
            writeChatLine(QStringLiteral("cannot save yet: character settings are not loaded"));
        } else {
            QString error;
            const auto fresh = loggerConfiguration->snapshot(loggerScopeId, &error);
            bool saved = error.isEmpty();
            if (saved) {
                const auto result = loggerConfiguration->commit(
                    loggerScopeId, fresh.revision,
                    { GrayEngine::ConfigurationEdit(
                          QStringLiteral("chat.lnet_password"), word, false) });
                saved = result.committed;
                if (!saved) error = result.error;
            }
            if (!saved) {
                writeChatLine(QStringLiteral("could not save the password: %1")
                              .arg(error.isEmpty() ? QStringLiteral("unknown error") : error));
            } else {
                chatClient->setPassword(word);
                writeChatLine(QStringLiteral("password saved for this character; "
                                             "every login will use it"));
                if (chatClient->isConnected()) {
                    chatClient->reservePassword(word);
                } else {
                    applyChatSettings();
                    chatClient->setPassword(word);
                    chatClient->connectToNetwork();
                }
            }
        }
    } else if (head == QLatin1String("reply")) {
        if (chatClient->lastPrivateFrom().isEmpty())
            writeChatLine(QStringLiteral("nobody has messaged you yet"));
        else if (rest.isEmpty())
            writeChatLine(QStringLiteral("reply with what?"));
        else
            chatClient->sendPrivate(chatClient->lastPrivateFrom(), rest);
    } else if (head == QLatin1String("to")) {
        const QString name = rest.section(QLatin1Char(' '), 0, 0);
        const QString message = rest.section(QLatin1Char(' '), 1).trimmed();
        if (name.isEmpty() || message.isEmpty())
            writeChatLine(QStringLiteral("usage: .chat to <name> <message>"));
        else
            chatClient->sendPrivate(name, message);
    } else if (arg.startsWith(QStringLiteral("::"))) {
        const QString body = arg.mid(2);
        const QString name = body.section(QLatin1Char(' '), 0, 0);
        const QString message = body.section(QLatin1Char(' '), 1).trimmed();
        if (name.isEmpty() || message.isEmpty())
            writeChatLine(QStringLiteral("usage: .chat ::<name> <message>"));
        else
            chatClient->sendPrivate(name, message);
    } else if (arg.startsWith(QLatin1Char(':'))) {
        const QString body = arg.mid(1);
        const QString channel = body.section(QLatin1Char(' '), 0, 0);
        const QString message = body.section(QLatin1Char(' '), 1).trimmed();
        if (channel.isEmpty() || message.isEmpty())
            writeChatLine(QStringLiteral("usage: .chat :<channel> <message>"));
        else
            chatClient->sendChannel(channel, message);
    } else {
        chatClient->sendChannel(QStringLiteral("dr"), arg);
    }
}
