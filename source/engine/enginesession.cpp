#include "enginesession.h"
#include "roommarks.h"

#include "commanddispatcher.h"
#include "commandrouter.h"
#include "gamedataservice.h"
#include "luaengine.h"
#include "skillcatalogparser.h"
#include "supervisionstate.h"
#include "travelsession.h"
#include "workflowclient.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QMutex>
#include <QThread>
#include <QRegularExpression>
#include <QTimer>

#include <utility>

namespace GrayEngine {

namespace {
// Cascade registry (.gka cascade): every live EngineSession in the
// process, so one typed command can queue a graceful stop onto each
// session's own thread. Guarded because sessions live on different
// threads; entries are removed in ~EngineSession before teardown.
QMutex gracefulCascadeMutex;
QList<EngineSession*> gracefulCascadeSessions;
} // namespace

EngineSession::EngineSession(QObject* parent)
    : QObject(parent), responseJournal_(ResponseJournal::DefaultMaximumEvents, &eventSequence_),
      transportLedger_(&eventSequence_) {
    qRegisterMetaType<QList<GrayEngine::ActiveScriptStatusRow>>(
        "QList<GrayEngine::ActiveScriptStatusRow>");
    {
        QMutexLocker locker(&gracefulCascadeMutex);
        gracefulCascadeSessions.append(this);
    }
    router_ = new CommandRouter(this);
    router_->setLeaseManager(&resourceLeases_);
    router_->setSessionState(&state_);
    scriptSupervisor_.reset(new ScriptSupervisor(router_, &resourceLeases_));
    lua_ = new LuaEngine(router_, &state_, &responseJournal_, this);
    lua_->setCommandResponseOwner(this);
    lua_->setCooperativeTaskOrchestrator(&cooperativeTasks_);
    lua_->setResourceLeaseManager(&resourceLeases_);
    dispatcher_ = new CommandDispatcher(router_, this);
    responseTransactionTimer_ = new QTimer(this);
    responseTransactionTimer_->setInterval(25);
    blockerRecoveryTimer_ = new QTimer(this);
    blockerRecoveryTimer_->setInterval(100);
    connect(blockerRecoveryTimer_, &QTimer::timeout,
            this, &EngineSession::tickBlockerRecovery);

    connect(router_, &CommandRouter::commandQueued,
            dispatcher_, &CommandDispatcher::onCommandQueued);
    connect(dispatcher_, &CommandDispatcher::commandDispatched,
            this, &EngineSession::onCommandDispatched);
    connect(responseTransactionTimer_, &QTimer::timeout,
            this, &EngineSession::evaluateResponseTransactions);
    connectScriptActor(lua_);
    // startScriptOn finds a session by its character; the name arrives
    // through the Lua engine's script-vars setup (the same value
    // dr.character() reports).
    lua_->setCharacterNameObserver([this](QString name) {
        QMutexLocker locker(&gracefulCascadeMutex);
        characterName_ = std::move(name);
        if (travelSession_ != nullptr)
            travelSession_->setCharacterName(characterName_);
    });
    lua_->setRemoteScriptStarter(
        [this](QString character, QString name, QStringList arguments,
               QString unlessRunning, QString* error) {
            {
                QMutexLocker locker(&gracefulCascadeMutex);
                if (characterName_.compare(character, Qt::CaseInsensitive) == 0) {
                    if (error) *error = QStringLiteral(
                        "dr.scripts.start_on cannot target this session's own character");
                    return QString();
                }
            }
            return EngineSession::startScriptOn(
                character, name, arguments, unlessRunning, error);
        });
    lua_->setScriptHostCallbacks(
        [this](QString name, QStringList arguments, QString* error) {
            qint64 scriptId = 0;
            if (!runScriptByName(name, arguments, error, &scriptId)) return qint64(0);
            return scriptId;
        },
        [this](QString name) {
            int matches = 0;
            const QString wanted = QFileInfo(name).completeBaseName();
            for (const ScriptRecord& record : runningScripts()) {
                if (QFileInfo(record.name).completeBaseName().compare(
                        wanted, Qt::CaseInsensitive) == 0)
                    ++matches;
            }
            if (matches > 0) {
                QTimer::singleShot(0, this, [this, name]() {
                    stopScriptsByName(name);
                });
            }
            return matches;
        },
        [this]() {
            QJsonArray result;
            for (const ScriptRecord& record : runningScripts()) {
                QJsonObject item;
                item.insert(QStringLiteral("id"),
                            static_cast<double>(record.id));
                item.insert(QStringLiteral("name"), record.name);
                item.insert(QStringLiteral("owner"), record.owner);
                item.insert(QStringLiteral("active"),
                            record.id == activeScriptId_);
                result.append(item);
            }
            return result;
        });
}

EngineSession::~EngineSession() {
    {
        QMutexLocker locker(&gracefulCascadeMutex);
        gracefulCascadeSessions.removeAll(this);
    }
    // QObject destroys children after EngineSession's value members. Detach
    // Lua while the transaction maps still exist so a suspended command is
    // cancelled without retaining a dangling owner during Lua destruction.
    for (LuaEngine* actor : luaActors()) {
        actor->setWorkflowClient(nullptr);
        actor->setCooperativeTaskOrchestrator(nullptr);
        actor->setCommandResponseOwner(nullptr);
    }
}

SessionState* EngineSession::state() {
    return &state_;
}

const SessionState* EngineSession::state() const {
    return &state_;
}

ResponseJournal* EngineSession::responseJournal() {
    return &responseJournal_;
}

const ResponseJournal* EngineSession::responseJournal() const {
    return &responseJournal_;
}

TransportLedger* EngineSession::transportLedger() {
    return &transportLedger_;
}

const TransportLedger* EngineSession::transportLedger() const {
    return &transportLedger_;
}

ResourceLeaseManager* EngineSession::resourceLeases() {
    return &resourceLeases_;
}

const ResourceLeaseManager* EngineSession::resourceLeases() const {
    return &resourceLeases_;
}

CooperativeTaskOrchestrator* EngineSession::cooperativeTasks() {
    return &cooperativeTasks_;
}

const CooperativeTaskOrchestrator* EngineSession::cooperativeTasks() const {
    return &cooperativeTasks_;
}

ScriptSupervisor* EngineSession::scriptSupervisor() {
    return scriptSupervisor_.get();
}

const ScriptSupervisor* EngineSession::scriptSupervisor() const {
    return scriptSupervisor_.get();
}

ModuleStatusRegistry* EngineSession::moduleStatusRegistry() {
    return &moduleStatus_;
}

const ModuleStatusRegistry* EngineSession::moduleStatusRegistry() const {
    return &moduleStatus_;
}

qint64 EngineSession::activeScriptId() const {
    return activeScriptId_;
}

QJsonObject EngineSession::supervisionState() {
    return SupervisionStateProjection::toJson(
        activeScriptId_, *scriptSupervisor_, cooperativeTasks_,
        resourceLeases_, *router_,
        QDateTime::currentMSecsSinceEpoch());
}

qint64 EngineSession::notifyTransportConnected(qint64 timestampMs) {
    return transportLedger_.beginConnection(timestampMs);
}

qint64 EngineSession::notifyTransportDisconnected(qint64 timestampMs) {
    return transportLedger_.endConnection(timestampMs);
}

qint64 EngineSession::recordInboundBytes(QByteArray payload, qint64 timestampMs) {
    return transportLedger_.appendInbound(std::move(payload), timestampMs);
}

qint64 EngineSession::recordOutboundBytes(QByteArray payload, qint64 timestampMs,
                                          qint64 commandId, int commandSource,
                                          bool containsAuthenticationSecret,
                                          QString purpose, QString commandOwner) {
    return transportLedger_.appendOutbound(
        std::move(payload), timestampMs, commandId, commandSource,
        containsAuthenticationSecret, std::move(purpose), std::move(commandOwner));
}

bool EngineSession::submitCommand(QString text, CommandSource source) {
    if (source == CommandSource::Manual) {
        QString replacement;
        if (routeManualInput(text, &replacement))
            return true;  // consumed by a claim or a script decision
        text = replacement;
        if (text.isEmpty())
            return false;
    }
    return router_->submit(std::move(text), source) != 0;
}

// Returns true when the typed line was consumed (input claim, script
// start, or a script-not-found reply); otherwise *replacement holds the
// text to send to the game (alias-expanded when an alias applied).
bool EngineSession::routeManualInput(const QString& text, QString* replacement) {
    *replacement = text;
    refreshInputRouting();
    if (handleScriptLifecycleCommand(text))
        return true;
    if (handleChatCommand(text))
        return true;
    if (handleMapCommand(text))
        return true;
    if (handleActiveMasterTrainCommand(text))
        return true;
    const QList<LuaEngine*> actors = luaActors();
    for (auto iterator = actors.crbegin(); iterator != actors.crend(); ++iterator) {
        if ((*iterator)->offerTypedInput(text)) return true;
    }
    const TypedInputDecision decision = inputRouter_.route(text);
    switch (decision.action) {
    case TypedInputAction::RunScript: {
        QString error;
        if (!runScriptByName(decision.scriptName, decision.scriptArguments,
                             &error))
            emit scriptOutput(error);
        return true;
    }
    case TypedInputAction::ScriptNotFound:
        emit scriptOutput(QStringLiteral("script %1 not found")
                              .arg(decision.scriptName));
        return true;
    case TypedInputAction::SendToGame:
        break;
    }
    *replacement = decision.gameText;
    return false;
}

// Shared by the .memory command (visible output) and the periodic
// memory-diagnostics publisher (log file only). Runs on the session's
// engine thread; every actor lives there, so the reads are same-thread.
QStringList EngineSession::memoryReportLines() {
    QStringList lines;
    qint64 accounted = 0;
    lines.append(QStringLiteral("[Memory] this character's engine:"));
    const int baseKb = lua_->luaMemoryKb();
    accounted += qint64(baseKb) * 1024;
    lines.append(QStringLiteral("  base Lua actor: %1 KB%2")
                     .arg(baseKb)
                     .arg(lua_->isRunning()
                              ? QString()
                              : QStringLiteral(" (idle)")));
    for (auto it = scriptActors_.constBegin();
         it != scriptActors_.constEnd(); ++it) {
        if (it.value() == lua_) continue;
        const ScriptRecord script = scriptSupervisor_->record(it.key());
        const int kb = it.value()->luaMemoryKb();
        accounted += qint64(kb) * 1024;
        lines.append(QStringLiteral("  script %1: %2 KB Lua heap")
                         .arg(QFileInfo(script.name).completeBaseName())
                         .arg(kb));
    }
    const qint64 journalBytes = responseJournal_.retainedTextBytes();
    accounted += journalBytes;
    lines.append(QStringLiteral(
        "  response journal: %1 KB retained text (%2 events)")
                     .arg(journalBytes / 1024)
                     .arg(responseJournal_.size()));
    const qint64 ledgerBytes = transportLedger_.retainedPayloadBytes();
    accounted += ledgerBytes;
    lines.append(QStringLiteral(
        "  transport ledger: %1 KB retained payload (%2 events)")
                     .arg(ledgerBytes / 1024)
                     .arg(transportLedger_.size()));
    if (GameDataService* gameData = lua_->gameDataService()) {
        const qint64 cacheBytes = gameData->cacheRetainedBytes();
        accounted += cacheBytes;
        lines.append(QStringLiteral(
            "  game-data cache: %1 KB (%2 entries; the SQLite pack "
            "itself is opened per character)")
                         .arg(cacheBytes / 1024)
                         .arg(gameData->cacheEntries()));
    }
    lines.append(QStringLiteral(
        "  accounted here: %1 KB. Whole app (all characters + GUI): "
        "see Task Manager; the gap is Qt, windows, scrollback, and "
        "allocator overhead.")
                     .arg(accounted / 1024));
    return lines;
}

// Invoked (queued) from the GUI-side memory diagnostics timer; the
// result travels back over a signal so no cross-thread reads happen.
void EngineSession::publishMemoryDiagnostics() {
    emit memoryDiagnosticsReady(memoryReportLines());
}

bool EngineSession::handleScriptLifecycleCommand(const QString &text) {
    const QString prefix = inputRouter_.scriptPrefix();
    const QString typed = text.trimmed();
    QString command;
    if (!prefix.isEmpty() && typed.startsWith(prefix)) {
        command = typed.mid(prefix.size()).trimmed();
    } else {
        // A promoted bare command ("master-train cascade", user
        // 2026-09-15) takes the same engine check as its dotted form;
        // promotion only spares the typist the prefix.
        const int space = typed.indexOf(QLatin1Char(' '));
        const QString first = space < 0 ? typed : typed.left(space);
        if (first.isEmpty() || !inputRouter_.isPromoted(first)) return false;
        command = typed;
    }
    const int separator = command.indexOf(QLatin1Char(' '));
    const QString action = (separator < 0 ? command : command.left(separator))
            .toLower();
    const QString target = separator < 0
            ? QString() : command.mid(separator + 1).trimmed();

    if (action == QStringLiteral("memory")) {
        // RAM measurement pass (2026-08-31): name the owners instead of
        // guessing from Task Manager. Read-only; same-thread access to
        // every actor because they all live on this session's thread.
        for (const QString& line : memoryReportLines())
            emit scriptOutput(line);
        return true;
    }
    if (action == QStringLiteral("testdc")) {
        // Test disconnect (Brachius 2026-09-20): drop the game socket the way
        // a line cut would, so the automatic reconnect can be exercised.
        emit scriptOutput(QStringLiteral(
            "[Engine] testdc: dropping the game link without a quit; the"
            " reconnect will run if it is enabled"));
        emit linkDropRequested();
        return true;
    }
    // "<script> cascade [arguments]" (Brachius 2026-09-24: cascade belongs to
    // every script, not to master-train alone): the script starts on
    // every logged-in character with the remaining words as its
    // arguments. quit and gka keep their own cascade handling below.
    if (action != QStringLiteral("quit") && action != QStringLiteral("gka")) {
        const int targetSpace = target.indexOf(QLatin1Char(' '));
        const QString firstTargetWord = targetSpace < 0
                ? target : target.left(targetSpace);
        if (!target.isEmpty()
                && firstTargetWord.compare(QStringLiteral("cascade"),
                                           Qt::CaseInsensitive) == 0) {
            const QString scriptName = separator < 0
                    ? command : command.left(separator);
            const QStringList arguments = targetSpace < 0
                    ? QStringList()
                    : target.mid(targetSpace + 1).trimmed().split(
                          QLatin1Char(' '), QString::SkipEmptyParts);
            emit scriptOutput(QStringLiteral(
                "[Engine] %1 cascade: starting it on every character%2")
                .arg(scriptName, arguments.isEmpty()
                     ? QString()
                     : QStringLiteral(" with: ") + arguments.join(QLatin1Char(' '))));
            broadcastStartScriptAll(scriptName, arguments);
            return true;
        }
    }
    if (action == QStringLiteral("quit")) {
        // .quit [cascade] [close], words in any order.
        bool cascade = false;
        bool closeWindow = false;
        bool usage = false;
        const QStringList words = target.split(QLatin1Char(' '),
                                               QString::SkipEmptyParts);
        for (const QString& word : words) {
            if (word.compare(QStringLiteral("cascade"), Qt::CaseInsensitive) == 0)
                cascade = true;
            else if (word.compare(QStringLiteral("close"), Qt::CaseInsensitive) == 0)
                closeWindow = true;
            else
                usage = true;
        }
        if (usage) {
            emit scriptOutput(QStringLiteral(
                "[Engine] usage: %1quit [cascade] [close]").arg(prefix));
            return true;
        }
        if (cascade) {
            emit scriptOutput(closeWindow
                ? QStringLiteral("[Engine] quit cascade: every character logs "
                                 "out and closes its window")
                : QStringLiteral("[Engine] quit cascade: every character logs "
                                 "out; windows stay open"));
            broadcastQuitAll(closeWindow);
        } else {
            emit scriptOutput(closeWindow
                ? QStringLiteral("[Engine] quit: logging out and closing "
                                 "this window")
                : QStringLiteral("[Engine] quit: logging out"));
            emit quitRequested(closeWindow);
        }
        return true;
    }
    if (action == QStringLiteral("gka")) {
        if (target.compare(QStringLiteral("cascade"),
                           Qt::CaseInsensitive) == 0) {
            broadcastGracefulStopAll();
            emit scriptOutput(QStringLiteral(
                "[Engine] graceful stop cascade requested for every character"));
        } else if (target.compare(QStringLiteral("master-train"),
                                  Qt::CaseInsensitive) == 0) {
            // .gka master-train: the current activity completes fully,
            // then EVERYTHING non-immune exits and winds down.
            const int boundary =
                requestGracefulStop(QStringLiteral("master-train"));
            const int marked = requestGracefulStopAll();
            emit scriptOutput(boundary > 0
                ? QStringLiteral(
                      "[Engine] graceful stop: master-train finishes its "
                      "current activity, %1 script(s) winding down")
                      .arg(marked)
                : QStringLiteral(
                      "[Engine] master-train is not running; %1 script(s) "
                      "winding down")
                      .arg(marked));
        } else if (!target.isEmpty()) {
            emit scriptOutput(QStringLiteral(
                "[Engine] usage: %1gka [cascade|master-train]").arg(prefix));
        } else {
            const int marked = requestGracefulStopAll();
            emit scriptOutput(marked > 0
                ? QStringLiteral(
                      "[Engine] graceful stop: %1 script(s) winding down")
                      .arg(marked)
                : QStringLiteral("[Engine] no scripts to stop"));
        }
        return true;
    }
    if (action == QStringLiteral("gk")) {
        if (target.isEmpty()) {
            emit scriptOutput(QStringLiteral("[Engine] usage: %1gk <script>")
                                  .arg(prefix));
            return true;
        }
        const int marked = requestGracefulStop(target);
        emit scriptOutput(marked > 0
            ? QStringLiteral("[Engine] graceful stop: %1 winding down")
                  .arg(target)
            : QStringLiteral("[Engine] no running script matches %1")
                  .arg(target));
        return true;
    }
    if ((action == QStringLiteral("ka") && target.isEmpty())
            || ((action == QStringLiteral("kill")
                 || action == QStringLiteral("stop"))
                && target.compare(QStringLiteral("all"),
                                  Qt::CaseInsensitive) == 0)
            || ((action == QStringLiteral("killall")
                 || action == QStringLiteral("stopall"))
                && target.isEmpty())) {
        const bool stoppedTravel = stopTravel();
        const int killed = stopAllScripts(false);
        // A successful kill must say so: a silent .ka is indistinguishable
        // from a script that vanished on its own (live 2026-08-19).
        if (killed > 0 && stoppedTravel) {
            emit scriptOutput(QStringLiteral(
                "[Engine] killed %1 script(s) and stopped travel").arg(killed));
        } else if (killed > 0) {
            emit scriptOutput(
                QStringLiteral("[Engine] killed %1 script(s)").arg(killed));
        } else if (stoppedTravel) {
            emit scriptOutput(QStringLiteral("[Engine] stopped travel"));
        } else {
            emit scriptOutput(QStringLiteral("[Engine] no scripts or travel to kill"));
        }
        return true;
    }
    if (action == QStringLiteral("kd") && target.isEmpty()) {
        const bool stoppedTravel = stopTravel();
        const int killed = stopAllScripts(true);
        if (killed > 0 && stoppedTravel) {
            emit scriptOutput(QStringLiteral(
                "[Engine] killed %1 script(s) and stopped travel").arg(killed));
        } else if (killed > 0) {
            emit scriptOutput(
                QStringLiteral("[Engine] killed %1 script(s)").arg(killed));
        } else if (stoppedTravel) {
            emit scriptOutput(QStringLiteral("[Engine] stopped travel"));
        } else {
            emit scriptOutput(QStringLiteral("[Engine] no scripts or travel to kill"));
        }
        return true;
    }
    if (action == QStringLiteral("list")) {
        if (!target.isEmpty()
                && target.compare(QStringLiteral("all"),
                                  Qt::CaseInsensitive) != 0) {
            emit scriptOutput(QStringLiteral("[Engine] usage: %1list [all]")
                                  .arg(prefix));
            return true;
        }
        listRunningScripts(!target.isEmpty());
        return true;
    }
    if (action != QStringLiteral("k")
            && action != QStringLiteral("kill")
            && action != QStringLiteral("stop")) {
        return false;
    }

    const QList<ScriptRecord> scripts = runningScripts();
    if (target.isEmpty()) {
        if (travelSession_ != nullptr && travelSession_->active()) {
            stopTravel();
            // Bare go2 is a small Lua policy wrapper over native travel. Stop
            // that wrapper too; other actors may use travel as one step and
            // remain available to handle the cancelled result themselves.
            for (auto iterator = scripts.crbegin(); iterator != scripts.crend();
                 ++iterator) {
                if (QFileInfo(iterator->name).completeBaseName().compare(
                        QStringLiteral("go2"), Qt::CaseInsensitive) == 0) {
                    stopScript(iterator->id);
                    break;
                }
            }
            emit scriptOutput(QStringLiteral("[Engine] stopped travel"));
        } else if (scripts.isEmpty()) {
            emit scriptOutput(QStringLiteral("[Engine] no scripts to kill"));
        } else {
            stopScript(scripts.last().id);
        }
        dispatcher_->dispatchReady();
        return true;
    }

    if (target.compare(QStringLiteral("travel"), Qt::CaseInsensitive) == 0) {
        emit scriptOutput(stopTravel()
            ? QStringLiteral("[Engine] stopped travel")
            : QStringLiteral("[Engine] travel does not appear to be running"));
        dispatcher_->dispatchReady();
        return true;
    }

    qint64 matchedId = 0;
    for (const ScriptRecord &script : scripts) {
        if (QFileInfo(script.name).completeBaseName() == target) {
            matchedId = script.id;
            break;
        }
    }
    if (matchedId == 0) {
        for (const ScriptRecord &script : scripts) {
            if (QFileInfo(script.name).completeBaseName().startsWith(
                    target, Qt::CaseInsensitive)) {
                matchedId = script.id;
                break;
            }
        }
    }
    if (matchedId == 0) {
        if (target.compare(QStringLiteral("go2"), Qt::CaseInsensitive) == 0
                && stopTravel()) {
            emit scriptOutput(QStringLiteral("[Engine] stopped travel"));
        } else {
            emit scriptOutput(QStringLiteral(
                "[Engine] %1 does not appear to be running").arg(target));
        }
    } else {
        stopScript(matchedId);
        if (target.compare(QStringLiteral("go2"), Qt::CaseInsensitive) == 0)
            stopTravel();
    }
    dispatcher_->dispatchReady();
    return true;
}

bool EngineSession::activeScriptIsMasterTrain() const {
    if (activeScriptId_ <= 0 || scriptSupervisor_ == nullptr) return false;
    const ScriptRecord record = scriptSupervisor_->record(activeScriptId_);
    return QFileInfo(record.name).completeBaseName().compare(
               QStringLiteral("master-train"), Qt::CaseInsensitive) == 0;
}


// ".map" opens the community map window; ".map <text>" is reserved for a
// name search. Deliberately a dot command, matching .weargear and
// .master-train: a bare "map" would be sent to the game, and inventing
// silent interceptions of plain words is how stray commands get born.

// ".chat ..." drives the LNet chat client. Same shape as .map: the engine
// owns the word, the GUI owns the connection. Dot-prefixed so nothing a
// player might type at the game is ever swallowed.
bool EngineSession::handleChatCommand(const QString &text) {
    const QString command = text.trimmed();
    if (command.compare(QStringLiteral(".chat"), Qt::CaseInsensitive) != 0
            && !command.startsWith(QStringLiteral(".chat "),
                                   Qt::CaseInsensitive)) {
        return false;
    }
    emit chatCommandRequested(
            command.mid(QStringLiteral(".chat").size()).trimmed());
    return true;
}

bool EngineSession::handleMapCommand(const QString &text) {
    const QString command = text.trimmed();
    if (command.compare(QStringLiteral(".map"), Qt::CaseInsensitive) != 0
            && !command.startsWith(QStringLiteral(".map "),
                                   Qt::CaseInsensitive)) {
        return false;
    }
    const QString argument =
            command.mid(QStringLiteral(".map").size()).trimmed();
    emit mapWindowRequested(argument);
    return true;
}

bool EngineSession::handleActiveMasterTrainCommand(const QString &text) {
    const QString command = text.trimmed();
    if (command.compare(QStringLiteral(".master-train"),
                        Qt::CaseInsensitive) != 0
            && !command.startsWith(QStringLiteral(".master-train "),
                                   Qt::CaseInsensitive)) {
        return false;
    }
    if (!activeScriptIsMasterTrain()) return false;
    LuaEngine* actor = actorForScript(activeScriptId_);
    if (actor == nullptr) return false;

    const QString action = command.mid(
                QStringLiteral(".master-train").size()).trimmed().toLower();
    if (action.isEmpty() || action == QStringLiteral("status")) {
        emit scriptOutput(QStringLiteral("[Master Train] %1")
                          .arg(actor->masterTrainStatusText()));
        return true;
    }
    if (action == QStringLiteral("skip")) {
        actor->requestMasterTrainControl(QStringLiteral("skip"));
        emit scriptOutput(QStringLiteral(
            "[Master Train] Skip requested; it will apply at the next safe activity boundary."));
        return true;
    }
    if (action == QStringLiteral("handoff-test")) {
        actor->requestMasterTrainControl(QStringLiteral("handoff-test"));
        emit scriptOutput(QStringLiteral(
            "[Master Train] Test handoff requested; it will start at the next safe boundary."));
        return true;
    }
    if (action == QStringLiteral("stop")) {
        emit scriptOutput(QStringLiteral("[Master Train] Stopping."));
        stopScript();
        return true;
    }

    emit scriptOutput(QStringLiteral(
        "[Master Train] Commands: .master-train status | skip | handoff-test | stop"));
    return true;
}

void EngineSession::refreshInputRouting() {
    if (!inputRoutingConfigReader_) {
        // Built-in defaults per the accepted design.
        inputRouter_.setScriptPrefix(QStringLiteral("."));
        inputRouter_.setPromotedCommands({QStringLiteral("go2")});
        inputRouter_.setAliases({});
        return;
    }
    inputRouter_.setScriptPrefix(
        inputRoutingConfigReader_(QStringLiteral("commands.script_prefix")));
    inputRouter_.setPromotedCommands(
        inputRoutingConfigReader_(QStringLiteral("commands.promoted"))
            .split(QLatin1Char(' '), QString::SkipEmptyParts));
    QMap<QString, QString> aliases;
    const QStringList pairs =
        inputRoutingConfigReader_(QStringLiteral("commands.aliases"))
            .split(QLatin1Char(';'), QString::SkipEmptyParts);
    for (const QString& pair : pairs) {
        const int equals = pair.indexOf(QLatin1Char('='));
        if (equals <= 0)
            continue;
        aliases.insert(pair.left(equals).trimmed(),
                       pair.mid(equals + 1).trimmed());
    }
    inputRouter_.setAliases(aliases);
}

void EngineSession::setScriptsRoot(QString directory) {
    scriptsRoot_ = std::move(directory);
}

void EngineSession::setInputRoutingConfigReader(
        std::function<QString(const QString&)> reader) {
    inputRoutingConfigReader_ = std::move(reader);
}

void EngineSession::setExperienceGainPrintReader(
        std::function<bool()> reader) {
    experienceGainPrintReader_ = std::move(reader);
}

void EngineSession::notifySkillGained(QString name, int change, int from) {
    Q_UNUSED(from);
    if (change <= 0 || !experienceGainPrintReader_)
        return;
    pendingExperienceGains_[name] += change;
}

void EngineSession::setAutomaticStartupScripts(QStringList names) {
    automaticStartupScripts_.clear();
    for (QString name : names) {
        name = name.trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char('/'))
                || name.contains(QLatin1Char('\\')))
            continue;
        bool duplicate = false;
        for (const QString& existing : automaticStartupScripts_) {
            if (existing.compare(name, Qt::CaseInsensitive) == 0) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) automaticStartupScripts_.append(name);
    }
    if (router_->isConnected()) {
        automaticStartupScriptsAttempted_ = false;
        startAutomaticScriptsOnce();
    }
}

void EngineSession::setTravelSession(TravelSession* session) {
    travelSession_ = session;
    if (travelSession_ != nullptr) {
        // EngineSession owns the authoritative per-character state boundary.
        // Embedders cannot accidentally wire travel to a different snapshot
        // or omit the room authority entirely.
        travelSession_->setSessionState(&state_);
        travelSession_->onRoomNumber(state_.roomNumber());
        travelSession_->setCharacterName(characterName_);
    }
    lua_->setTravelSession(session);
}

void EngineSession::setIngressSequenceProvider(
        std::function<qint64()> provider) {
    ingressSequenceProvider_ = std::move(provider);
}

bool EngineSession::runScriptByName(const QString& name,
                                    const QStringList& arguments,
                                    QString* error, qint64* scriptId) {
    const QString root = scriptsRoot_.isEmpty()
        ? QCoreApplication::applicationDirPath() + QStringLiteral("/scripts")
        : scriptsRoot_;
    const QString path = root + QStringLiteral("/") + name
        + QStringLiteral(".lua");
    if (!QFile::exists(path)) {
        if (error)
            *error = QStringLiteral("script %1 not found").arg(name);
        return false;
    }
    return runScript(path, error, arguments, scriptId);
}

bool EngineSession::submitCommandIntent(CommandIntent intent) {
    return router_->submit(std::move(intent)) != 0;
}

qint64 EngineSession::submitCommandResponse(QString text, QList<ResponsePattern> patterns,
                                            ResponseTransactionOptions options,
                                            QString* error, CommandSource source) {
    CommandIntent intent;
    if (source == CommandSource::Script && activeScriptId_ > 0) {
        intent = scriptSupervisor_->commandIntent(
            activeScriptId_, std::move(text), CommandClass::General,
            CommandCompletionPolicy::Response);
    } else {
        intent.text = std::move(text);
        intent.source = source;
        switch (source) {
        case CommandSource::Manual: intent.owner = QStringLiteral("manual"); break;
        case CommandSource::Script:
            intent.owner = QStringLiteral("lua");
            intent.cancellationContext = QStringLiteral("lua-script");
            break;
        case CommandSource::Control: intent.owner = QStringLiteral("control"); break;
        }
    }
    return submitCommandResponseIntent(
        std::move(intent), std::move(patterns), options, error);
}

qint64 EngineSession::submitCommandResponseIntent(CommandIntent intent,
                                                  QList<ResponsePattern> patterns,
                                                  ResponseTransactionOptions options,
                                                  QString* error) {
    pruneCompletedResponseTransactions(QDateTime::currentMSecsSinceEpoch());
    if (intent.text.isEmpty()) {
        if (error) *error = QStringLiteral("command cannot be empty");
        return 0;
    }

    const qint64 submissionSequence = responseJournal_.sequence();
    ResponseTransaction validation(submissionSequence, patterns, options);
    if (validation.result().reason == ResponseReason::InvalidPattern) {
        if (error) *error = validation.result().error;
        return 0;
    }

    const qint64 submissionTimestampMs = QDateTime::currentMSecsSinceEpoch();
    intent.completionPolicy = options.allowPipelinedDispatch
        ? CommandCompletionPolicy::Immediate
        : CommandCompletionPolicy::Response;
    intent.allowPipelinedDispatch = options.allowPipelinedDispatch;
    const qint64 commandId = router_->submit(std::move(intent));
    if (commandId == 0) {
        if (error) *error = router_->lastRejection().isEmpty()
            ? QStringLiteral("command could not be queued") : router_->lastRejection();
        return 0;
    }

    const qint64 transactionId = ++nextResponseTransactionId_;
    responseTransactions_.emplace(
        transactionId,
        std::unique_ptr<CommandResponseTransaction>(new CommandResponseTransaction(
            transactionId, commandId, submissionSequence, submissionTimestampMs,
            std::move(patterns), options)));
    if (!responseTransactionTimer_->isActive()) responseTransactionTimer_->start();
    evaluateResponseTransactions();
    return transactionId;
}

bool EngineSession::takeResponseTransactionResult(qint64 transactionId,
                                                  ResponseTransactionResult* result) {
    pruneCompletedResponseTransactions(QDateTime::currentMSecsSinceEpoch());
    const auto iterator = completedResponseTransactions_.find(transactionId);
    if (iterator == completedResponseTransactions_.end()) return false;
    if (result) *result = iterator.value().result;
    completedResponseTransactions_.erase(iterator);
    return true;
}

bool EngineSession::cancelResponseTransaction(qint64 transactionId) {
    bool removedPending = false;
    const auto pending = responseTransactions_.find(transactionId);
    if (pending != responseTransactions_.end()) {
        const ResponseTransactionResult result = pending->second->result();
        // Travel cancels its step's transaction as the first act of a
        // recovery. Remember that the caller owns the retry so a rebuff
        // line arriving after the cancel still leaves it to travel.
        if (pending->second->callerOwnsRebuff()
                && result.commandId == lastDispatchedCommandId_)
            lastDispatchedCallerOwnsRebuff_ = true;
        releaseCommandLane(result);
        emit responsePresentationFinished(result.commandId, 0, false);
        responseTransactions_.erase(pending);
        removedPending = true;
        // The script gave up (stop / kill) mid-recovery: nothing is resent.
        if (blockerRecovery_.active
                && blockerRecovery_.heldTransactionId == transactionId) {
            const BlockerRecovery recovery = blockerRecovery_;
            clearBlockerRecovery();
            if (recovery.resendCommandId > 0) router_->cancel(recovery.resendCommandId);
            if (recovery.standCommandId > 0 && !recovery.standDispatched)
                router_->cancel(recovery.standCommandId);
        }
    }
    const bool removedComplete = completedResponseTransactions_.remove(transactionId) > 0;
    if (responseTransactions_.empty()) responseTransactionTimer_->stop();
    dispatcher_->dispatchReady();
    return removedPending || removedComplete;
}

bool EngineSession::responseTransactionDispatched(qint64 transactionId) {
    const auto pending = responseTransactions_.find(transactionId);
    if (pending == responseTransactions_.end()) return true;
    const ResponseTransactionResult& result = pending->second->result();
    if (result.dispatchSequence != 0) return true;
    // The transaction learns its dispatch on its next evaluation; the
    // router's queue knows at once whether the command is still waiting.
    for (const QueuedCommand& queued : router_->pendingCommands()) {
        if (queued.id == result.commandId) return false;
    }
    return true;
}

bool EngineSession::run(QString source, QString* error) {
    LuaEngine* actor = nullptr;
    qint64 scriptId = 0;
    if (!beginScript(QStringLiteral("inline"), error, &actor, &scriptId)) return false;
    const bool success = actor->run(std::move(source), error);
    if (!success && actorScriptIds_.contains(actor))
        finishScriptActor(actor, false, error ? *error : QString(), false);
    return success;
}

void EngineSession::beginIngressBatch() {
    ++ingressBatchDepth_;
    dispatcher_->beginIngressBatch();
}

void EngineSession::endIngressBatch() {
    if (ingressBatchDepth_ > 0) --ingressBatchDepth_;
    if (ingressBatchDepth_ == 0 && !deferredFinishedTransactions_.isEmpty()) {
        // Every tag and prompt from the batch is in SessionState now; hand
        // the completed commands back to their scripts. Their follow-up
        // commands still queue behind the dispatcher's own batch fence,
        // which releases right after this.
        const QList<qint64> finished = deferredFinishedTransactions_;
        deferredFinishedTransactions_.clear();
        for (const qint64 transactionId : finished)
            emit responseTransactionFinished(transactionId);
    }
    dispatcher_->endIngressBatch();
}

bool EngineSession::runScript(QString path, QString* error,
                              QStringList arguments, qint64* startedScriptId) {
    LuaEngine* actor = nullptr;
    qint64 scriptId = 0;
    if (!beginScript(path, error, &actor, &scriptId)) return false;
    if (startedScriptId) *startedScriptId = scriptId;
    const bool success = actor->runFile(std::move(path), error,
                                       std::move(arguments));
    if (!success && actorScriptIds_.contains(actor))
        finishScriptActor(actor, false, error ? *error : QString(), false);
    return success;
}

void EngineSession::stopScript() {
    stopScript(activeScriptId_);
    dispatcher_->dispatchReady();
}

bool EngineSession::stopScript(qint64 scriptId) {
    LuaEngine* actor = actorForScript(scriptId);
    if (actor == nullptr) return false;
    const ScriptRecord script = scriptSupervisor_->record(scriptId);
    router_->cancelContext(script.cancellationContext);
    cooperativeTasks_.cancelOwner(script.owner,
                                  QDateTime::currentMSecsSinceEpoch());
    // Cleanup is a real cooperative phase, not code running under an already
    // cancelled owner. Give stop hooks their own lane so they can wait out RT
    // and complete command/response exchanges before lifecycle end.
    actor->setCommandContext(
        script.owner + QStringLiteral(":cleanup"),
        script.cancellationContext + QStringLiteral(":cleanup"),
        script.priority);
    actor->stop();
    return true;
}

int EngineSession::requestGracefulStop(const QString& name) {
    const QString wanted = QFileInfo(name).completeBaseName();
    const bool boundary = wanted.compare(
        QStringLiteral("master-train"), Qt::CaseInsensitive) == 0;
    int marked = 0;
    for (const ScriptRecord& record : scriptSupervisor_->records()) {
        if (record.state != ScriptLifecycleState::Running) continue;
        if (QFileInfo(record.name).completeBaseName().compare(
                wanted, Qt::CaseInsensitive) != 0) continue;
        LuaEngine* actor = actorForScript(record.id);
        if (actor == nullptr) continue;
        actor->requestGracefulStop(boundary ? QStringLiteral("boundary")
                                            : QStringLiteral("full"));
        ++marked;
    }
    return marked;
}

int EngineSession::requestGracefulStopAll() {
    // Mirrors .ka: kill-all-immune scripts are exempt. Naming a script
    // via .gk overrides immunity, exactly like .k does. When master-train
    // was already granted the boundary courtesy (.gka master-train), do
    // not downgrade it to a mid-activity stop.
    int marked = 0;
    for (const ScriptRecord& record : scriptSupervisor_->records()) {
        if (record.state != ScriptLifecycleState::Running) continue;
        LuaEngine* actor = actorForScript(record.id);
        if (actor == nullptr || actor->protectedFromKillAll()) continue;
        if (QFileInfo(record.name).completeBaseName().compare(
                QStringLiteral("master-train"), Qt::CaseInsensitive) == 0
            && actor->gracefulStopMode() == QStringLiteral("boundary")) {
            ++marked;
            continue;
        }
        actor->requestGracefulStop(QStringLiteral("full"));
        ++marked;
    }
    return marked;
}

void EngineSession::broadcastGracefulStopAll() {
    QMutexLocker locker(&gracefulCascadeMutex);
    for (EngineSession* session : gracefulCascadeSessions) {
        QMetaObject::invokeMethod(session, [session]() {
            const int marked = session->requestGracefulStopAll();
            emit session->scriptOutput(QStringLiteral(
                "[Engine] graceful stop (cascade): %1 script(s) winding down")
                .arg(marked));
        });
    }
}

void EngineSession::broadcastStartScriptAll(const QString& name,
                                            const QStringList& arguments) {
    QMutexLocker locker(&gracefulCascadeMutex);
    for (EngineSession* session : gracefulCascadeSessions) {
        QMetaObject::invokeMethod(session, [session, name, arguments]() {
            for (const ScriptRecord& record : session->runningScripts()) {
                if (QFileInfo(record.name).completeBaseName().compare(
                        name, Qt::CaseInsensitive) == 0) {
                    emit session->scriptOutput(QStringLiteral(
                        "[Engine] %1 (cascade): already running").arg(name));
                    return;
                }
            }
            QString error;
            const bool started = session->runScriptByName(name, arguments, &error);
            emit session->scriptOutput(started
                ? QStringLiteral("[Engine] %1 (cascade): started").arg(name)
                : QStringLiteral("[Engine] %1 (cascade): could not start: %2")
                      .arg(name, error));
        });
    }
}

QString EngineSession::startScriptOn(const QString& character,
                                     const QString& name,
                                     const QStringList& arguments,
                                     const QString& unlessRunning,
                                     QString* error) {
    EngineSession* target = nullptr;
    {
        QMutexLocker locker(&gracefulCascadeMutex);
        for (EngineSession* session : gracefulCascadeSessions) {
            if (session->characterName_.compare(character, Qt::CaseInsensitive) == 0) {
                target = session;
                break;
            }
        }
    }
    if (target == nullptr) {
        if (error) *error = QStringLiteral("no session for %1 in this GrayDR")
            .arg(character);
        return QString();
    }
    // The verdict is decided on the target's own thread (its script
    // supervisor is not thread-safe) and waited for here: the caller is
    // another session's engine thread, which the target never waits on.
    QString status;
    QString failure;
    // Same thread (focused tests host every session on one thread): a
    // blocking queued call would deadlock, so call directly.
    const Qt::ConnectionType connection =
        target->thread() == QThread::currentThread()
            ? Qt::DirectConnection : Qt::BlockingQueuedConnection;
    QMetaObject::invokeMethod(target, [target, name, arguments, unlessRunning,
                                       &status, &failure]() {
        for (const ScriptRecord& record : target->runningScripts()) {
            const QString running = QFileInfo(record.name).completeBaseName();
            if (running.compare(name, Qt::CaseInsensitive) == 0) {
                status = QStringLiteral("already_running");
                return;
            }
            if (unlessRunning.isEmpty()
                    || running.compare(unlessRunning, Qt::CaseInsensitive) == 0) {
                status = QStringLiteral("busy:%1").arg(running);
                return;
            }
        }
        QString startError;
        if (target->runScriptByName(name, arguments, &startError)) {
            emit target->scriptOutput(QStringLiteral(
                "[Engine] %1: started by another character's script").arg(name));
            status = QStringLiteral("started");
        } else {
            failure = startError;
        }
    }, connection);
    if (status.isEmpty() && error) {
        *error = failure.isEmpty()
            ? QStringLiteral("%1 could not be started on %2").arg(name, character)
            : failure;
    }
    return status;
}

void EngineSession::broadcastQuitAll(bool closeWindow) {
    QMutexLocker locker(&gracefulCascadeMutex);
    for (EngineSession* session : gracefulCascadeSessions) {
        QMetaObject::invokeMethod(session, [session, closeWindow]() {
            emit session->scriptOutput(closeWindow
                ? QStringLiteral("[Engine] quit (cascade): logging out and "
                                 "closing this window")
                : QStringLiteral("[Engine] quit (cascade): logging out"));
            emit session->quitRequested(closeWindow);
        });
    }
}

int EngineSession::stopScriptsByName(QString name) {
    const QString wanted = QFileInfo(name).completeBaseName();
    QList<qint64> matches;
    for (const ScriptRecord& record : scriptSupervisor_->records()) {
        if (record.state == ScriptLifecycleState::Running
            && QFileInfo(record.name).completeBaseName().compare(
                   wanted, Qt::CaseInsensitive) == 0) {
            matches.append(record.id);
        }
    }
    int stopped = 0;
    for (qint64 id : matches) stopped += stopScript(id) ? 1 : 0;
    return stopped;
}

namespace {

QString elapsedClock(qint64 nowMs, qint64 sinceMs) {
    const qint64 seconds = qMax<qint64>(0, (nowMs - sinceMs) / 1000);
    return QStringLiteral("%1:%2:%3")
        .arg(seconds / 3600, 2, 10, QLatin1Char('0'))
        .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

// Depth-first module rows under one script (Active Scripts tree). The
// registry's registration order is parent-before-child for well-formed
// publishers; an orphaned parent id renders the row at depth one rather
// than dropping it.
void appendModuleRows(const QList<ModuleStatusRecord>& modules,
                      const QString& parentId, int depth, qint64 nowMs,
                      QStringList* lines) {
    for (const ModuleStatusRecord& module : modules) {
        if (module.parentModuleId != parentId) continue;
        QString state = module.state;
        if (module.state == QStringLiteral("cooldown")
                && module.deadlineMs > nowMs) {
            const qint64 left = (module.deadlineMs - nowMs) / 1000;
            state += QStringLiteral(" %1:%2")
                         .arg(left / 60, 2, 10, QLatin1Char('0'))
                         .arg(left % 60, 2, 10, QLatin1Char('0'));
        }
        QString row = QStringLiteral("  %1└─ %2  %3  %4")
                          .arg(QString((depth + 1) * 2, QLatin1Char(' ')),
                               module.label, state,
                               elapsedClock(nowMs, module.activatedAtMs));
        if (!module.detail.isEmpty())
            row += QStringLiteral("  (%1)").arg(module.detail);
        lines->append(row);
        appendModuleRows(modules, module.moduleId, depth + 1, nowMs, lines);
    }
}

} // namespace

void EngineSession::listRunningScripts(bool includeHidden) {
    QStringList lines;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (const ScriptRecord& script : runningScripts()) {
        LuaEngine* actor = actorForScript(script.id);
        const bool hidden = actor != nullptr && actor->hiddenFromList();
        if (hidden && !includeHidden) continue;

        QStringList marks;
        if (script.id == activeScriptId_) marks.append(QStringLiteral("active"));
        if (actor != nullptr && actor->protectedFromKillAll())
            marks.append(QStringLiteral("no-kill-all"));
        if (hidden) marks.append(QStringLiteral("hidden"));

        marks.append(elapsedClock(nowMs, script.startedAtMs));
        lines.append(QStringLiteral("  %1 (%2)")
                         .arg(QFileInfo(script.name).completeBaseName(),
                              marks.join(QStringLiteral(", "))));
        // Nested module rows published by this actor (Active Scripts).
        const QList<ModuleStatusRecord> modules =
            moduleStatus_.recordsForScript(script.id);
        appendModuleRows(modules, QString(), 0, nowMs, &lines);
        // Orphans whose declared parent module does not exist still show,
        // at depth one, so a publisher bug cannot hide live work.
        for (const ModuleStatusRecord& module : modules) {
            if (module.parentModuleId.isEmpty()) continue;
            bool parentExists = false;
            for (const ModuleStatusRecord& candidate : modules) {
                if (candidate.moduleId == module.parentModuleId) {
                    parentExists = true;
                    break;
                }
            }
            if (!parentExists) {
                QStringList orphan;
                appendModuleRows({ module }, module.parentModuleId, 0, nowMs,
                                 &orphan);
                lines.append(orphan);
            }
        }
    }
    if (lines.isEmpty()) {
        emit scriptOutput(QStringLiteral("[Engine] no scripts running"));
        return;
    }
    emit scriptOutput(QStringLiteral("[Engine] Running scripts:"));
    for (const QString& line : lines) emit scriptOutput(line);
}

int EngineSession::stopAllScripts(bool force) {
    QList<qint64> selected;
    for (const ScriptRecord &script : runningScripts()) {
        LuaEngine *actor = actorForScript(script.id);
        if (actor != nullptr
                && (force || !actor->protectedFromKillAll())) {
            selected.append(script.id);
        }
    }
    int stopped = 0;
    for (qint64 id : selected) stopped += stopScript(id) ? 1 : 0;
    dispatcher_->dispatchReady();
    return stopped;
}

bool EngineSession::stopTravel() {
    if (travelSession_ == nullptr || !travelSession_->active()) return false;
    travelSession_->cancel();
    return true;
}

bool EngineSession::scriptRunning() const {
    return !scriptActors_.isEmpty() || lua_->isRunning();
}

QList<ScriptRecord> EngineSession::runningScripts() const {
    QList<ScriptRecord> result;
    for (const ScriptRecord& record : scriptSupervisor_->records()) {
        if (record.state == ScriptLifecycleState::Running)
            result.append(record);
    }
    return result;
}

void EngineSession::setWorkflowClient(WorkflowClient* client) {
    defaultWorkflowClient_ = client;
    workflowClientFactory_ = {};
    lua_->setWorkflowClient(client);
    for (LuaEngine* actor : scriptActors_)
        if (actor != lua_) actor->setWorkflowClient(client);
}

void EngineSession::setWorkflowClientFactory(
        std::function<WorkflowClient*(qint64, const QString&, QObject*)>
            factory) {
    defaultWorkflowClient_ = nullptr;
    workflowClientFactory_ = std::move(factory);
    for (LuaEngine* actor : luaActors()) actor->setWorkflowClient(nullptr);
}

void EngineSession::setAutomaticSkillBootstrap(bool enabled) {
    automaticSkillBootstrapEnabled_ = enabled;
    if (enabled && router_->isConnected()
            && !automaticSkillBootstrapAttempted_) {
        queueAutomaticSkillBootstrap();
    }
}

CommandRouter* EngineSession::commandRouter() {
    return router_;
}

LuaEngine* EngineSession::luaEngine() {
    return lua_;
}

CommandDispatcher* EngineSession::commandDispatcher() {
    return dispatcher_;
}

void EngineSession::notifyConnected() {
    const bool wasConnected = router_->isConnected();
    router_->markConnected();
    if (automaticSkillBootstrapEnabled_
            && !automaticSkillBootstrapAttempted_) {
        queueAutomaticSkillBootstrap();
    }
    startAutomaticScriptsOnce();
    dispatcher_->dispatchReady();
    if (!wasConnected) emit connectionStateChanged(true);
}

void EngineSession::notifyDisconnected() {
    const bool wasConnected = router_->isConnected();
    router_->markDisconnected();
    automaticSkillBootstrapAttempted_ = false;
    automaticStartupScriptsAttempted_ = false;
    pendingSkillCatalog_.clear();
    pendingSkillModifiers_.clear();
    pendingKnownAbilities_.clear();
    pendingKnownFeats_.clear();
    abilityParseMode_ = AbilityParseMode::None;
    columnSpellbook_ = false;
    state_.clearKnownAbilities();
    skillCatalogRefreshActive_ = false;
    skillCatalogRefreshInvalid_ = false;
    skillModifierRefreshActive_ = false;
    worldTimeRefreshActive_ = false;
    const qint64 sequence = responseJournal_.appendDisconnected(
        QDateTime::currentMSecsSinceEpoch());
    // Ranks and learning states belong to the disconnected character
    // session. Reconnect starts unobserved and receives a fresh snapshot;
    // scripts can never consume stale values from the prior connection.
    state_.beginSkillRefresh(sequence, QStringLiteral("disconnected"));
    evaluateResponseTransactions();
    for (LuaEngine* actor : luaActors()) actor->notifyDisconnected();
    // A dropped connection ends every script, as Lich's scripts die with
    // the link. Live 2026-09-14 (Tirax): the reconnect restarted
    // master-train while the old one still ran; two copies fought over
    // the hands and threw an irreplaceable weapon into a wyvern. Waiting
    // commands are answered "disconnected" first (above) so a script sees
    // the truth before it is stopped. The GUI records whether master-train
    // was running BEFORE this runs (its handler is connected earlier on the
    // same signal).
    const int stopped = stopAllScripts(true);
    if (stopped > 0) {
        emit scriptOutput(QStringLiteral(
            "[Engine] connection lost: stopped %1 script(s)").arg(stopped));
    }
    if (wasConnected) emit connectionStateChanged(false);
}

void EngineSession::submitFrontendInput(QString text, bool scripted) {
    if (!scripted) {
        QString replacement;
        if (routeManualInput(text, &replacement)) return;
        text = replacement;
    }
    CommandIntent intent;
    intent.text = std::move(text);
    intent.source = scripted ? CommandSource::Script : CommandSource::Manual;
    intent.owner = scripted ? QStringLiteral("legacy-graydr-script")
                            : QStringLiteral("graydr-command-line");
    intent.roundtimePolicy = scripted ? CommandRoundtimePolicy::Respect
                                      : CommandRoundtimePolicy::Ignore;
    intent.connectionPolicy = scripted ? CommandConnectionPolicy::Queue
                                       : CommandConnectionPolicy::Reject;
    intent.allowEmpty = !scripted;
    const QString typed = intent.text;
    if (!submitCommandIntent(std::move(intent)) && !scripted
            && !router_->isConnected() && !typed.trimmed().isEmpty()) {
        // A disconnected window still accepts typing, but nothing goes
        // to the game; say so instead of dropping the line silently.
        emit scriptOutput(QStringLiteral(
            "[Engine] not connected: \"%1\" was not sent").arg(typed));
    }
}

void EngineSession::publishActiveScriptsStatus() {
    QList<ActiveScriptStatusRow> rows;
    for (const ScriptRecord& script : runningScripts()) {
        ActiveScriptStatusRow row;
        row.depth = 0;
        row.isScript = true;
        row.label = script.name;
        row.state = QStringLiteral("running");
        row.activatedAtMs = script.startedAtMs;
        rows.append(row);
        const QList<ModuleStatusRecord> modules =
            moduleStatus_.recordsForScript(script.id);
        // Registration order is parent-before-child for well-formed
        // publishers; depth = ancestry length via parent lookups.
        for (const ModuleStatusRecord& module : modules) {
            ActiveScriptStatusRow moduleRow;
            int depth = 1;
            QString parent = module.parentModuleId;
            while (!parent.isEmpty()) {
                bool found = false;
                for (const ModuleStatusRecord& candidate : modules) {
                    if (candidate.moduleId == parent) {
                        depth += 1;
                        parent = candidate.parentModuleId;
                        found = true;
                        break;
                    }
                }
                if (!found) break;
            }
            moduleRow.depth = depth;
            moduleRow.label = module.label;
            moduleRow.state = module.state;
            moduleRow.detail = module.detail;
            moduleRow.activatedAtMs = module.activatedAtMs;
            moduleRow.deadlineMs = module.deadlineMs;
            rows.append(moduleRow);
        }
    }
    emit activeScriptsStatus(rows);
}

void EngineSession::startAutomaticScriptsOnce() {
    if (automaticStartupScriptsAttempted_) return;
    automaticStartupScriptsAttempted_ = true;

    for (const QString& name : automaticStartupScripts_) {
        bool alreadyRunning = false;
        for (const ScriptRecord& record : runningScripts()) {
            if (QFileInfo(record.name).completeBaseName().compare(
                    name, Qt::CaseInsensitive) == 0) {
                alreadyRunning = true;
                break;
            }
        }
        if (alreadyRunning) continue;

        QString error;
        if (!runScriptByName(name, {}, &error)) {
            emit scriptOutput(QStringLiteral(
                "[Engine] could not start %1 automatically: %2")
                .arg(name, error));
        }
    }
}

void EngineSession::queueAutomaticSkillBootstrap() {
    // Character-info snapshot first, mirroring Lich's drinfomon startup
    // order (info -> exp all 0 -> ability). Responses are parsed passively in
    // notifyText, so no completion tracking is needed here.
    CommandIntent infoIntent;
    infoIntent.text = QStringLiteral("info");
    infoIntent.source = CommandSource::Control;
    infoIntent.owner = QStringLiteral("engine:char-info-bootstrap");
    infoIntent.connectionPolicy = CommandConnectionPolicy::Reject;
    infoIntent.commandClass = CommandClass::General;
    infoIntent.priority = CommandPriority::Urgent;
    infoIntent.completionPolicy = CommandCompletionPolicy::Prompt;
    router_->submit(std::move(infoIntent));

    CommandIntent intent;
    intent.text = QStringLiteral("exp all 0");
    intent.source = CommandSource::Control;
    intent.owner = QStringLiteral("engine:skill-bootstrap");
    intent.connectionPolicy = CommandConnectionPolicy::Reject;
    intent.commandClass = CommandClass::General;
    intent.priority = CommandPriority::Urgent;
    intent.completionPolicy = CommandCompletionPolicy::Prompt;
    automaticSkillBootstrapAttempted_ = router_->submit(std::move(intent)) != 0;

    CommandIntent abilityIntent;
    abilityIntent.text = QStringLiteral("ability");
    abilityIntent.source = CommandSource::Control;
    abilityIntent.owner = QStringLiteral("engine:ability-bootstrap");
    abilityIntent.connectionPolicy = CommandConnectionPolicy::Reject;
    abilityIntent.commandClass = CommandClass::General;
    abilityIntent.priority = CommandPriority::Urgent;
    abilityIntent.completionPolicy = CommandCompletionPolicy::Prompt;
    router_->submit(std::move(abilityIntent));
}

void EngineSession::parseKnownAbilities(const QString& rendered) {
    QString plain = rendered;
    plain.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
    const QStringList lines = plain.split(QRegularExpression(
        QStringLiteral("[\\r\\n]+")), QString::SkipEmptyParts);
    const auto appendCsv = [](QString text, QStringList* target,
                              bool removeKhriTypes = false) {
        text.remove(QRegularExpression(QStringLiteral("\\.\\s*$")));
        text.replace(QRegularExpression(QStringLiteral(",?\\s+and\\s+")),
                     QStringLiteral(","));
        if (removeKhriTypes)
            text.remove(QRegularExpression(QStringLiteral("\\s*\\([^)]*\\)")));
        for (QString value : text.split(QLatin1Char(','),
                                        QString::SkipEmptyParts)) {
            value = value.trimmed();
            const int abbreviation = value.indexOf(QLatin1Char('['));
            if (abbreviation >= 0) value = value.left(abbreviation).trimmed();
            if (!value.isEmpty() && !target->contains(value)) target->append(value);
        }
    };
    const auto finish = [this]() {
        state_.replaceKnownAbilities(pendingKnownAbilities_, pendingKnownFeats_);
        pendingKnownAbilities_.clear();
        pendingKnownFeats_.clear();
        abilityParseMode_ = AbilityParseMode::None;
        columnSpellbook_ = false;
    };

    for (QString line : lines) {
        line = line.trimmed();
        if (line.startsWith(QStringLiteral(
                "You recall the spells you have learned"))) {
            pendingKnownAbilities_.clear();
            pendingKnownFeats_.clear();
            abilityParseMode_ = AbilityParseMode::Spells;
            columnSpellbook_ = false;
            continue;
        }
        if (line.startsWith(QStringLiteral("You know the Berserks:"))) {
            pendingKnownAbilities_.clear();
            pendingKnownFeats_.clear();
            abilityParseMode_ = AbilityParseMode::Barbarian;
        } else if (line.startsWith(QStringLiteral(
                       "From the Subtlety tree, you know the following khri:"))) {
            pendingKnownAbilities_.clear();
            pendingKnownFeats_.clear();
            abilityParseMode_ = AbilityParseMode::Thief;
        }

        if (abilityParseMode_ == AbilityParseMode::Spells) {
            if (line == QStringLiteral("Analogous Patterns:")
                    || line.endsWith(QLatin1Char(':'))) {
                // Chapter headings in column mode contain no spell data.
                continue;
            }
            if (line.contains(QStringLiteral("Slot(s):"))) {
                columnSpellbook_ = true;
                const QRegularExpressionMatch match = QRegularExpression(
                    QStringLiteral("^\\s*\\S+\\s{2,}(.+?)\\s{2,}Slot\\(s\\):"))
                    .match(line);
                if (match.hasMatch())
                    pendingKnownAbilities_.append(match.captured(1).trimmed());
                continue;
            }
            QRegularExpressionMatch match;
            const QRegularExpression prose(QStringLiteral(
                "^(?:In the chapter entitled \\\"[^\\\"]+\\\", you have notes on the |"
                "You have temporarily memorized the |"
                "From your apprenticeship you remember practicing with the )(.*?)(?: spells?\\.)$"));
            if ((match = prose.match(line)).hasMatch()) {
                appendCsv(match.captured(1), &pendingKnownAbilities_);
                continue;
            }
            const QRegularExpression feats(QStringLiteral(
                "^You recall proficiency with the magic feats of (.*)$"));
            if ((match = feats.match(line)).hasMatch()) {
                appendCsv(match.captured(1), &pendingKnownFeats_);
                continue;
            }
            if (line.startsWith(QStringLiteral("You can use SPELL STANCE"))
                    || line.contains(QStringLiteral("Use SPELL"))
                    || line.contains(QStringLiteral("Use PREPARE"))
                    || line.startsWith(QStringLiteral("You have no training in the magical arts"))
                    || line.startsWith(QStringLiteral("You have yet to receive any training in the magical arts"))
                    || line.startsWith(QStringLiteral("You have no desire to soil yourself with magical trickery"))) {
                finish();
            }
            continue;
        }

        if (abilityParseMode_ == AbilityParseMode::Barbarian) {
            QRegularExpressionMatch match;
            const QRegularExpression abilities(QStringLiteral(
                "^You know the (?:Berserks|Forms|Roars|Meditations):\\s*(.*)$"));
            const QRegularExpression masteries(QStringLiteral(
                "^You know the Masteries:\\s*(.*)$"));
            if ((match = abilities.match(line)).hasMatch())
                appendCsv(match.captured(1), &pendingKnownAbilities_);
            else if ((match = masteries.match(line)).hasMatch())
                appendCsv(match.captured(1), &pendingKnownFeats_);
            else if (QRegularExpression(QStringLiteral(
                     "^You recall that you have \\d+ training sessions? remaining with the Guild"))
                     .match(line).hasMatch())
                finish();
            continue;
        }

        if (abilityParseMode_ == AbilityParseMode::Thief) {
            const QRegularExpressionMatch match = QRegularExpression(QStringLiteral(
                "^From the (?:Subtlety|Finesse|Potence) tree, you know the following khri:\\s*(.*)$"))
                .match(line);
            if (match.hasMatch())
                appendCsv(match.captured(1), &pendingKnownAbilities_, true);
            else if (QRegularExpression(QStringLiteral(
                     "^You have \\d+ available slots?"))
                     .match(line).hasMatch())
                finish();
        }
    }
}

void EngineSession::notifyPrompt() {
    notifyPromptWithProvenance(0);
}

void EngineSession::notifyPromptWithProvenance(qint64 ingressSequence) {
    const qint64 sequence = responseJournal_.appendPrompt(
        QDateTime::currentMSecsSinceEpoch(), ingressSequence);
    if (!pendingExperienceGains_.isEmpty()) {
        QStringList parts;
        for (auto gain = pendingExperienceGains_.constBegin();
             gain != pendingExperienceGains_.constEnd(); ++gain) {
            parts.append(QStringLiteral("%1 +%2").arg(gain.key())
                             .arg(gain.value()));
        }
        pendingExperienceGains_.clear();
        if (experienceGainPrintReader_ && experienceGainPrintReader_())
            emit experienceGainOutput(QStringLiteral("[XP] %1")
                                          .arg(parts.join(QStringLiteral(", "))));
    }
    if (skillCatalogRefreshActive_
            && pendingSkillCatalog_.isEmpty() && !skillCatalogRefreshInvalid_) {
        // The login/idle stream delivers prompts BETWEEN the exp-all
        // dispatch and the first table line. Finalizing on such a prompt
        // recorded an EMPTY catalog as a failed refresh and discarded the
        // real table seconds later (live: Alaint 2026-08-18, Tirax
        // 2026-08-19 — every first script then stalled ~10s and typed a
        // visible `exp all 0`). A capture with no lines yet stays open.
    } else if (skillCatalogRefreshActive_) {
        const QList<SkillRecord> records = pendingSkillCatalog_.values();
        const bool success = !skillCatalogRefreshInvalid_
            && state_.replaceSkills(records, sequence,
                                    QStringLiteral("exp-all-command"));
        const int count = success ? records.size() : 0;
        pendingSkillCatalog_.clear();
        skillCatalogRefreshActive_ = false;
        skillCatalogRefreshInvalid_ = false;
        emit skillCatalogRefreshFinished(success, count);
        if (success && automaticSkillBootstrapEnabled_) {
            CommandIntent modifierIntent;
            modifierIntent.text = QStringLiteral("exp mods");
            modifierIntent.source = CommandSource::Control;
            modifierIntent.owner = QStringLiteral("engine:skill-modifiers");
            modifierIntent.connectionPolicy = CommandConnectionPolicy::Reject;
            modifierIntent.priority = CommandPriority::Urgent;
            modifierIntent.completionPolicy = CommandCompletionPolicy::Prompt;
            router_->submit(std::move(modifierIntent));
        }
    }
    if (skillModifierRefreshActive_) {
        state_.clearSkillModifiers(sequence,
                                   QStringLiteral("exp-mods-command"));
        for (auto iterator = pendingSkillModifiers_.begin();
             iterator != pendingSkillModifiers_.end(); ++iterator) {
            state_.setSkillModifier(iterator.key(), iterator.value(), sequence,
                                    QStringLiteral("exp-mods-command"));
        }
        pendingSkillModifiers_.clear();
        skillModifierRefreshActive_ = false;
    }
    worldTimeRefreshActive_ = false;
    evaluateResponseTransactions();
    router_->notifyPrompt();
    for (LuaEngine* actor : luaActors()) actor->notifyPrompt();
    dispatcher_->dispatchReady();
}

void EngineSession::notifyText(QByteArray text, bool prompt) {
    notifyTextWithProvenance(std::move(text), prompt, 0);
}

void EngineSession::notifyTextWithProvenance(QByteArray text, bool prompt,
                                             qint64 ingressSequence) {
    if (!text.isEmpty()) {
        const QString rendered = QString::fromUtf8(text);
        const qint64 sequence = responseJournal_.appendRenderedText(
            rendered, true, QDateTime::currentMSecsSinceEpoch(),
            ingressSequence);
        // Session offered this exact line to the display immediately before
        // ParserSignalBridge delivered it here.  Publish its journal identity
        // before evaluation can close the response presentation group.
        emit responsePresentationTextJournaled(sequence);
        handleRoundtimeRebuff(rendered);
        handleBlockerReply(rendered);
        handleBlockerRecoveryLine(rendered);
        parseKnownAbilities(rendered);
        if (skillCatalogRefreshActive_ && !skillCatalogRefreshInvalid_) {
            const QList<SkillRecord> records = SkillCatalogParser::parseLine(rendered);
            for (const SkillRecord& record : records) {
                const QString key = record.name.toCaseFolded();
                if (!pendingSkillCatalog_.contains(key)
                    && pendingSkillCatalog_.size() >= MaximumSkillRecords) {
                    skillCatalogRefreshInvalid_ = true;
                    break;
                }
                pendingSkillCatalog_.insert(key, record);
            }
        }
        if (skillModifierRefreshActive_) {
            QString plain = rendered;
            plain.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
            const QRegularExpressionMatch match = QRegularExpression(
                QStringLiteral("^\\s*(\\+|--)(\\d+)\\s+(.+?)\\s*$"))
                    .match(plain);
            if (match.hasMatch()) {
                const int magnitude = match.captured(2).toInt();
                pendingSkillModifiers_.insert(
                    match.captured(3).trimmed(),
                    match.captured(1) == QStringLiteral("--")
                        ? -magnitude : magnitude);
            }
        }
        // Character-info lines (the INFO command), parsed on EVERY line
        // with no parse mode — exactly Lich's drparser (its INFO patterns
        // sit unconditionally in the per-line chain, drparser.rb:475-491),
        // so a manual INFO refreshes the fields the login bootstrap fills.
        // Pattern order mirrors the Ruby elsif chain. The ':' pre-filter
        // just skips the regexes for ordinary game lines.
        if (rendered.contains(QLatin1Char(':'))) {
            QString plain = rendered;
            plain.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
            // drparser.rb:12-17, verbatim structure (named groups ->
            // positional).
            static const QRegularExpression genderAgeCircle(QStringLiteral(
                "^Gender:\\s+\\b(.+)\\b\\s+Age:\\s+\\b(.+)\\b\\s+Circle:\\s+\\b(.+)"));
            // Ruby's pattern ends `\b\s+` — satisfied in Lich by the raw
            // line's trailing space, which the normalized journal strips
            // (live-caught 2026-08-19: guild/race stayed empty). Same
            // captures, tail tolerant of end-of-line.
            static const QRegularExpression nameRaceGuild(QStringLiteral(
                "^Name:\\s+\\b(.+)\\b\\s+Race:\\s+\\b(.+)\\b\\s+Guild:\\s+\\b(.+?)\\s*$"));
            static const QRegularExpression luckValue(QStringLiteral(
                "^\\s*Luck\\s+:\\s+.*\\(([-\\d]+)/3\\)"));
            static const QRegularExpression statValue(QStringLiteral(
                "(Strength|Agility|Discipline|Intelligence|Reflex|Charisma"
                "|Wisdom|Stamina|Favors|TDPs)\\s+:\\s+(\\d+)"));
            static const QRegularExpression tdpProse(QStringLiteral(
                "You have (\\d+) TDPs\\."));
            QRegularExpressionMatch match;
            if ((match = genderAgeCircle.match(plain)).hasMatch()) {
                state_.setCharacterDemographics(match.captured(1).trimmed(),
                                                match.captured(2).toInt(),
                                                match.captured(3).toInt());
            } else if ((match = nameRaceGuild.match(plain)).hasMatch()) {
                state_.setCharacterIdentity(match.captured(2).trimmed(),
                                            match.captured(3).trimmed());
                emit characterIdentityObserved(match.captured(2).trimmed(),
                                               match.captured(3).trimmed());
            } else if ((match = luckValue.match(plain)).hasMatch()) {
                state_.setCharacterLuck(match.captured(1).toInt());
            } else if (statValue.match(plain).hasMatch()) {
                QRegularExpressionMatchIterator stats =
                    statValue.globalMatch(plain);
                while (stats.hasNext()) {
                    const QRegularExpressionMatch stat = stats.next();
                    state_.setCharacterStat(stat.captured(1).toLower(),
                                            stat.captured(2).toInt());
                }
            } else if ((match = tdpProse.match(plain)).hasMatch()) {
                state_.setCharacterStat(QStringLiteral("tdps"),
                                        match.captured(1).toInt());
            }
        }
        if (worldTimeRefreshActive_) {
            QString plain = rendered;
            plain.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
            const QString folded = plain.toCaseFolded();
            const QStringList phases = {
                QStringLiteral("approaching sunrise"),
                QStringLiteral("almost dawn"),
                QStringLiteral("it is dawn"),
                QStringLiteral("midday"), QStringLiteral("morning"),
                QStringLiteral("noon"), QStringLiteral("afternoon"),
                QStringLiteral("dusk"), QStringLiteral("sunset"),
                QStringLiteral("evening"), QStringLiteral("midnight"),
                QStringLiteral("night")
            };
            for (const QString& phase : phases) {
                if (!folded.contains(phase)) continue;
                const bool daylight = phase == QStringLiteral("it is dawn")
                    || phase == QStringLiteral("morning")
                    || phase == QStringLiteral("midday")
                    || phase == QStringLiteral("noon")
                    || phase == QStringLiteral("afternoon")
                    || phase == QStringLiteral("dusk");
                state_.setWorldTimePeriod(phase, daylight);
                break;
            }
        }
        evaluateResponseTransactions();
    }
    for (LuaEngine* actor : luaActors()) actor->notifyText(text, prompt);
}

void EngineSession::notifyHand(QString side, QString text, QString noun,
                               QString existId) {
    state_.setHand(std::move(side), std::move(text), std::move(noun),
                   std::move(existId));
}

void EngineSession::notifyCreatures(QStringList entries) {
    QList<SessionState::CreatureRecord> creatures;
    for (const QString& entry : entries) {
        QStringList parts = entry.split(QLatin1Char(' '),
                                        QString::SkipEmptyParts);
        if (parts.isEmpty()) continue;
        SessionState::CreatureRecord record;
        record.existId = parts.takeFirst();
        record.flags = parts;
        creatures.append(record);
    }
    state_.replaceCreatures(std::move(creatures));
}

void EngineSession::notifyActiveSpells(QStringList lines) {
    state_.setActiveSpells(std::move(lines));
}

void EngineSession::notifyPreparedSpell(QString name) {
    state_.setPreparedSpell(std::move(name));
}

void EngineSession::notifyCastRoundtime(int milliseconds) {
    // Spell prep pacing only: unlike roundtime it never gates the
    // command dispatcher — ordinary commands are legal while preparing.
    for (LuaEngine* actor : luaActors()) actor->notifyCastRoundtime(milliseconds);
}

void EngineSession::notifyRoom() {
    notifyRoomWithProvenance(0);
    notifyRoomPushCompletedWithProvenance(state_.roomNumber(), 0);
}

void EngineSession::notifyRoomWithProvenance(qint64 ingressSequence) {
    Q_UNUSED(ingressSequence);
    state_.markRoomObserved(eventSequence_.next(), QStringLiteral("parser"),
                            true);
    // SessionState clears creature identity only when the confirmed room id
    // changes. A room is assembled from several component updates; clearing
    // on each one shears an otherwise valid status/name join.
    // Travel must observe the authoritative room before notifyRoom resumes a
    // waiting Lua actor. Otherwise that actor can start a new trip reentrantly
    // while the conductor still holds the room it just left.
    if (travelSession_ != nullptr)
        travelSession_->onRoomNumber(state_.roomNumber());
    if (roomMarkWatcher_ != nullptr) {
        bool numeric = false;
        const qint64 roomId = state_.roomNumber().trimmed().toLongLong(&numeric);
        if (numeric) roomMarkWatcher_->onRoomObserved(roomId);
    }
    for (LuaEngine* actor : luaActors()) actor->notifyRoom();
}

void EngineSession::notifyRoomPushCompletedWithProvenance(
        QString roomId, qint64 ingressSequence) {
    Q_UNUSED(roomId);
    responseJournal_.appendRoom(QDateTime::currentMSecsSinceEpoch(),
                                ingressSequence);
    evaluateResponseTransactions();
}

void EngineSession::notifyInventory() {
    const qint64 sequence = responseJournal_.appendInventory(
        QDateTime::currentMSecsSinceEpoch());
    state_.markInventoryObserved(sequence, QStringLiteral("parser"), true);
    evaluateResponseTransactions();
    for (LuaEngine* actor : luaActors()) actor->notifyInventory();
}

void EngineSession::notifyContainer() {
    const qint64 sequence = responseJournal_.appendContainer(
        QDateTime::currentMSecsSinceEpoch());
    state_.markContainerObserved(sequence, QStringLiteral("parser"), true);
    evaluateResponseTransactions();
    for (LuaEngine* actor : luaActors()) actor->notifyContainer();
}

void EngineSession::notifyCombat(QString text) {
    for (LuaEngine* actor : luaActors()) actor->notifyCombat(text);
}

void EngineSession::notifyVital(QString id, QString value) {
    state_.setVital(id, value);
    const qint64 sequence = responseJournal_.appendVital(
        id, value, QDateTime::currentMSecsSinceEpoch());
    state_.markVitalObserved(id, sequence, QStringLiteral("parser"));
    evaluateResponseTransactions();
    for (LuaEngine* actor : luaActors()) actor->notifyVital(id, value);
}

void EngineSession::notifyStatus(QString id, QString value) {
    state_.setStatus(id, value);
    const qint64 sequence = responseJournal_.appendStatus(
        id, value, QDateTime::currentMSecsSinceEpoch());
    state_.markStatusObserved(id, sequence, QStringLiteral("parser"));
    tickBlockerRecovery();
    evaluateResponseTransactions();
}

void EngineSession::onCommandDispatched(qint64 commandId, QString text, int source,
                                        QString owner) {
    const qint64 ingressFence = ingressSequenceProvider_
        ? qMax<qint64>(0, ingressSequenceProvider_()) : 0;
    const qint64 sequence = responseJournal_.appendCommandDispatched(
        commandId, text, source, QDateTime::currentMSecsSinceEpoch(), owner,
        ingressFence);
    for (LuaEngine* actor : luaActors()) actor->notifyCommandDispatched(owner);
    // Rebuff-resend bookkeeping: a fresh command line resets the resend
    // budget; a RESEND keeps drawing the old budget down so a repeatedly
    // rejected command cannot loop forever. A fresh line with the same
    // text as the last one is still a fresh line (Tirax 2026-09-25: ten
    // "infuse om 50" in a row; after two rebuffs the rest were never
    // resent and each waited out a 15 s timeout).
    const bool rebuffResend = dispatchingRebuffResend_
        || rebuffResendCommandIds_.remove(commandId);
    if (!rebuffResend) rebuffResendsRemaining_ = 2;
    lastDispatchedText_ = text;
    lastDispatchedSource_ = source;
    lastDispatchedOwner_ = owner;
    lastDispatchedAtMs_ = QDateTime::currentMSecsSinceEpoch();
    // Dispatch can run synchronously inside the router submit, BEFORE the
    // command's response transaction exists — so whether the caller owns
    // this command's rebuff retry cannot be decided here. It is decided at
    // rebuff time from the open transaction, or captured in
    // cancelResponseTransaction when travel cancels the transaction first.
    lastDispatchedCommandId_ = commandId;
    lastDispatchedCallerOwnsRebuff_ = false;
    if (blockerRecovery_.active) {
        using Submitting = BlockerRecovery::Submitting;
        const bool resend = commandId == blockerRecovery_.resendCommandId
            || (blockerRecovery_.submitting == Submitting::Resend
                && text == blockerRecovery_.commandText);
        const bool stand = commandId == blockerRecovery_.standCommandId
            || (blockerRecovery_.submitting == Submitting::Stand
                && text == QStringLiteral("stand"));
        if (resend) {
            // The refused command is on its way again: recovery over. Its
            // held wait re-fences on this dispatch and waits for the answer.
            clearBlockerRecovery();
        } else if (stand) {
            blockerRecovery_.standDispatched = true;
            blockerRecovery_.standDispatchedMs = QDateTime::currentMSecsSinceEpoch();
        }
    }
    evaluateResponseTransactions();
    if (SkillCatalogParser::isCatalogCommand(text)) {
        pendingSkillCatalog_.clear();
        skillCatalogRefreshActive_ = true;
        skillCatalogRefreshInvalid_ = false;
    }
    if (text.trimmed().compare(QStringLiteral("exp mods"),
                               Qt::CaseInsensitive) == 0) {
        pendingSkillModifiers_.clear();
        skillModifierRefreshActive_ = true;
    }
    if (text.trimmed().compare(QStringLiteral("time"),
                               Qt::CaseInsensitive) == 0) {
        worldTimeRefreshActive_ = true;
    }
    const QueuedCommand active = router_->activeCommand();
    if (active.id == commandId
            && active.completionPolicy == CommandCompletionPolicy::Response
            && !active.allowPipelinedDispatch) {
        emit responsePresentationStarted(commandId);
    }
    emit commandDispatched(commandId, sequence, text, source, std::move(owner));
    emit commandReady(std::move(text), source);
}

void EngineSession::handleRoundtimeRebuff(const QString& line) {
    // "...wait N seconds." (roundtime) and "Sorry, you may only type
    // ahead ..." (typeahead throttle) both DISCARD the command
    // server-side. The send layer is the ONE actor that reacts (user law
    // 2026-09-15, after two layers each re-sent a Segoltha stroke and
    // beached Alaint under Tiger Clan): re-queue the discarded command
    // ahead of everything else and hold the sender's wait open until the
    // re-send answers, exactly like Lich's fput/bput. Script/Control
    // only — a manually typed command's rebuff is the player's, as in
    // Lich. Travel marks its own moves (callerOwnsRebuff): its step,
    // burst and recovery bookkeeping re-send those, never this.
    static const QRegularExpression rebuffPattern(
        QStringLiteral("^\\s*\\.\\.\\.\\s?wait\\s+(\\d+)\\s+seconds?"));
    // The game can also append the rebuff to a line it is still printing
    // (Ratti 2026-10-29: "...with a simple steel parry stick.  ...wait 1
    // seconds."). It must END the line, so a quoted "...wait" in speech
    // (closing quote mark) never counts.
    static const QRegularExpression trailingRebuffPattern(
        QStringLiteral("\\s\\.\\.\\.\\s?wait\\s+(\\d+)\\s+seconds?\\.\\s*$"),
        QRegularExpression::MultilineOption);
    static const QLatin1String typeaheadPrefix("Sorry, you may only type ahead");
    int seconds = 0;
    bool typeahead = false;
    if (line.contains(QLatin1String("wait"))) {
        QRegularExpressionMatch match = rebuffPattern.match(line);
        if (!match.hasMatch()) match = trailingRebuffPattern.match(line);
        if (!match.hasMatch()) return;
        seconds = match.captured(1).toInt();
    } else if (line.startsWith(typeaheadPrefix)) {
        typeahead = true;
    } else {
        return;
    }

    if (seconds > 0 && seconds * 1000 > state_.roundtime())
        state_.setRoundtime(seconds * 1000);

    if (lastDispatchedText_.isEmpty()) return;
    if (static_cast<CommandSource>(lastDispatchedSource_)
            == CommandSource::Manual) return;
    if (lastDispatchedCallerOwnsRebuff_) return;
    // An open transaction for this text is held through the resend so
    // the script stays blocked until the resend answers — a prompt wait
    // (fput) and a pattern wait (bput) alike. Live 2026-09-14: a prompt
    // wait closed on an unrelated prompt, the resend fired after the
    // script moved on, and it collided with the script's next command.
    CommandResponseTransaction* held = nullptr;
    for (const auto& transaction : responseTransactions_) {
        if (transaction.second->result().complete()) continue;
        if (transaction.second->commandText() != lastDispatchedText_) continue;
        if (transaction.second->callerOwnsRebuff()) return;
        held = transaction.second.get();
        break;
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - lastDispatchedAtMs_ > 15000) return;
    if (rebuffResendsRemaining_ <= 0) return;
    --rebuffResendsRemaining_;
    if (held != nullptr && !held->holdForResend()) return;

    CommandIntent intent;
    intent.bypassActiveLane = held != nullptr;
    intent.text = lastDispatchedText_;
    intent.source = static_cast<CommandSource>(lastDispatchedSource_);
    intent.owner = lastDispatchedOwner_;
    // Ahead of queued follow-ups: the discarded command logically
    // precedes whatever the script queued after it. Immediate
    // completion — the original response transaction (if any) still
    // owns response matching for this text.
    intent.priority = CommandPriority::Foreground;
    intent.completionPolicy = CommandCompletionPolicy::Immediate;
    intent.roundtimePolicy = CommandRoundtimePolicy::Respect;
    if (!typeahead) {
        dispatchingRebuffResend_ = true;
        const qint64 resendId = router_->submit(std::move(intent));
        dispatchingRebuffResend_ = false;
        if (resendId > 0) rebuffResendCommandIds_.insert(resendId);
        dispatcher_->dispatchReady();
        return;
    }
    // The typeahead throttle carries no roundtime: give the server's
    // queue a beat (Lich's bput sleeps one second) before re-sending.
    QTimer::singleShot(1000, this, [this, intent]() mutable {
        dispatchingRebuffResend_ = true;
        const qint64 resendId = router_->submit(std::move(intent));
        dispatchingRebuffResend_ = false;
        if (resendId > 0) rebuffResendCommandIds_.insert(resendId);
        dispatcher_->dispatchReady();
    });
}

// ---------------------------------------------------------------------------
// Blocker recovery — see the declaration in enginesession.h.

namespace {
struct BlockerRule {
    const char* prefix;
    EngineSession::BlockerRecovery::Kind kind;
};
} // namespace

void EngineSession::handleBlockerReply(const QString& line) {
    using Kind = BlockerRecovery::Kind;
    static const BlockerRule rules[] = {
        {"You are still stunned", Kind::Stunned},
        {"You can't do that while entangled in a web", Kind::Webbed},
        {"You are a bit too busy performing to do that", Kind::Performing},
        {"You should stop playing before you do that", Kind::Performing},
        {"You must be standing", Kind::Posture},
        {"You should stand up first", Kind::Posture},
        {"You'll need to stand up first", Kind::Posture},
        {"You can't do that while sitting", Kind::Posture},
        {"You can't do that while kneeling", Kind::Posture},
        {"You can't do that while lying", Kind::Posture},
        {"You should be sitting up", Kind::Posture},
        {"You really should be standing to play", Kind::Posture},
    };
    const QString trimmed = line.trimmed();
    if (!trimmed.startsWith(QLatin1String("You"))) return;
    Kind kind = Kind::None;
    for (const BlockerRule& rule : rules) {
        if (trimmed.startsWith(QLatin1String(rule.prefix))) { kind = rule.kind; break; }
    }
    if (kind == Kind::None) return;

    if (lastDispatchedText_.isEmpty()) return;
    if (static_cast<CommandSource>(lastDispatchedSource_)
            == CommandSource::Manual) return;
    // Travel owns its own step recovery (it already waits at the stun
    // wall before submitting a move).
    if (lastDispatchedCallerOwnsRebuff_) return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - lastDispatchedAtMs_ > 15000) return;

    if (blockerRecovery_.active) {
        // The engine's own `stand` was refused because a stun or web landed
        // after it dispatched: send it again once the indicator clears (the
        // dispatch gate holds it).
        if (blockerRecovery_.kind == Kind::Posture
                && lastDispatchedCommandId_ == blockerRecovery_.standCommandId
                && (kind == Kind::Stunned || kind == Kind::Webbed)) {
            blockerRecovery_.standDispatched = false;
            submitBlockerRecoveryCommand(QStringLiteral("stand"), false,
                                         BlockerRecovery::Submitting::Stand);
        }
        // A second refusal of the same command (two copies were in flight)
        // or an unrelated one mid-recovery: the recovery underway covers it.
        return;
    }

    CommandResponseTransaction* held = nullptr;
    qint64 heldTransactionId = 0;
    for (const auto& transaction : responseTransactions_) {
        if (transaction.second->result().complete()) continue;
        if (transaction.second->commandText() != lastDispatchedText_) continue;
        if (transaction.second->callerOwnsRebuff()) return;
        held = transaction.second.get();
        heldTransactionId = transaction.first;
        break;
    }
    if (held != nullptr && !held->holdForResend()) return;

    blockerRecovery_ = BlockerRecovery();
    blockerRecovery_.active = true;
    blockerRecovery_.kind = kind;
    blockerRecovery_.blockerLine = trimmed;
    blockerRecovery_.commandText = lastDispatchedText_;
    blockerRecovery_.commandSource = lastDispatchedSource_;
    blockerRecovery_.commandOwner = lastDispatchedOwner_;
    blockerRecovery_.heldTransactionId = heldTransactionId;
    blockerRecovery_.startedMs = nowMs;

    QString plan;
    switch (kind) {
    case Kind::Stunned:
        plan = QStringLiteral("holding it until the stun clears");
        break;
    case Kind::Webbed:
        plan = QStringLiteral("holding it until the web clears");
        break;
    case Kind::Performing:
        plan = QStringLiteral("stopping the song, then sending it again");
        break;
    case Kind::Posture:
        plan = QStringLiteral("standing up, then sending it again");
        break;
    case Kind::None:
        break;
    }
    emit scriptOutput(QStringLiteral("[Engine] '%1' refused: %2 -- %3.")
        .arg(blockerRecovery_.commandText, trimmed, plan));
    blockerRecoveryTimer_->start();
    // Submissions last: a recovery command may dispatch synchronously.
    const QString commandText = blockerRecovery_.commandText;
    switch (kind) {
    case Kind::Stunned:
    case Kind::Webbed:
        submitBlockerRecoveryCommand(commandText, false,
                                     BlockerRecovery::Submitting::Resend);
        break;
    case Kind::Performing:
        submitBlockerRecoveryCommand(QStringLiteral("stop play"), false,
                                     BlockerRecovery::Submitting::Other);
        submitBlockerRecoveryCommand(commandText, false,
                                     BlockerRecovery::Submitting::Resend);
        break;
    case Kind::Posture:
        blockerRecovery_.standAttempts = 1;
        submitBlockerRecoveryCommand(QStringLiteral("stand"), false,
                                     BlockerRecovery::Submitting::Stand);
        break;
    case Kind::None:
        break;
    }
    dispatcher_->dispatchReady();
}

qint64 EngineSession::submitBlockerRecoveryCommand(const QString& text,
                                                   bool holdUntilStanding,
                                                   BlockerRecovery::Submitting role) {
    CommandIntent intent;
    intent.text = text;
    intent.source = static_cast<CommandSource>(blockerRecovery_.commandSource);
    intent.owner = blockerRecovery_.commandOwner;
    // Ahead of whatever the script queued after the refused command, and
    // past the lane the held wait still occupies (like the rebuff resend).
    intent.priority = CommandPriority::Foreground;
    intent.completionPolicy = CommandCompletionPolicy::Immediate;
    intent.roundtimePolicy = CommandRoundtimePolicy::Respect;
    intent.bypassActiveLane = true;
    intent.holdUntilStanding = holdUntilStanding;
    blockerRecovery_.submitting = role;
    const qint64 commandId = router_->submit(std::move(intent));
    // A synchronous dispatch of the resend has already cleared the recovery.
    if (blockerRecovery_.active) {
        blockerRecovery_.submitting = BlockerRecovery::Submitting::None;
        if (role == BlockerRecovery::Submitting::Stand)
            blockerRecovery_.standCommandId = commandId;
        else if (role == BlockerRecovery::Submitting::Resend)
            blockerRecovery_.resendCommandId = commandId;
    }
    return commandId;
}

// Lines that decide the engine's own `stand` (Lich's fix_standing
// give-up list, minus the overburdened wording: that case is judged by
// state — a roundtime with the character still down — not by text).
void EngineSession::handleBlockerRecoveryLine(const QString& line) {
    if (!blockerRecovery_.active
            || blockerRecovery_.kind != BlockerRecovery::Kind::Posture
            || !blockerRecovery_.standDispatched) return;
    static const char* const refusals[] = {
        "You're unconscious",
        "prevents you from standing",
        "plummeting to your death",
        "no room to do much of anything",
        "You don't seem to be able to move to do that",
    };
    for (const char* refusal : refusals) {
        if (line.contains(QLatin1String(refusal))) {
            failBlockerRecovery(line.trimmed(),
                QStringLiteral("the game refused 'stand'"));
            return;
        }
    }
}

void EngineSession::tickBlockerRecovery() {
    if (!blockerRecovery_.active) return;
    using Kind = BlockerRecovery::Kind;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - blockerRecovery_.startedMs > blockerRecoveryWallMs_) {
        failBlockerRecovery(blockerRecovery_.blockerLine,
            QStringLiteral("not recovered within %1 s")
                .arg(blockerRecoveryWallMs_ / 1000));
        return;
    }
    if (blockerRecovery_.kind == Kind::Posture
            && blockerRecovery_.resendCommandId == 0) {
        static const QString yes = QStringLiteral("y");
        if (state_.status(QStringLiteral("IconSTANDING")) == yes) {
            // Standing (the game's `stand`, or the character was already
            // up): an undispatched `stand` of ours would only say "You are
            // already standing".
            if (!blockerRecovery_.standDispatched)
                router_->cancel(blockerRecovery_.standCommandId);
            finishBlockerRecovery();
            return;
        }
        if (blockerRecovery_.standDispatched) {
            const int remaining = state_.roundtimeWithSafety();
            if (remaining > 0 && !blockerRecovery_.waitingRoundtime) {
                // `stand` cost a roundtime and left the character down:
                // overburdened (user: the only thing that gives a roundtime
                // on stand). Kneel first, then one more stand.
                blockerRecovery_.waitingRoundtime = true;
            } else if (remaining <= 0 && blockerRecovery_.waitingRoundtime) {
                blockerRecovery_.waitingRoundtime = false;
                if (blockerRecovery_.standAttempts >= 2) {
                    failBlockerRecovery(blockerRecovery_.blockerLine,
                        QStringLiteral("'stand' after kneeling still left the"
                                       " character down (overburdened)"));
                    return;
                }
                emit scriptOutput(QStringLiteral(
                    "[Engine] 'stand' cost a roundtime and left you down"
                    " (overburdened) -- kneeling, then standing once more."));
                blockerRecovery_.standAttempts = 2;
                blockerRecovery_.standDispatched = false;
                submitBlockerRecoveryCommand(QStringLiteral("kneel"), false,
                                             BlockerRecovery::Submitting::Other);
                submitBlockerRecoveryCommand(QStringLiteral("stand"), false,
                                             BlockerRecovery::Submitting::Stand);
            } else if (!blockerRecovery_.waitingRoundtime
                       && nowMs - blockerRecovery_.standDispatchedMs > 15000) {
                failBlockerRecovery(blockerRecovery_.blockerLine,
                    QStringLiteral("no answer to 'stand' within 15 s"));
                return;
            }
        }
    }
    dispatcher_->dispatchReady();
}

void EngineSession::finishBlockerRecovery() {
    // Posture: standing now — the refused command goes out behind a gate
    // that re-checks the indicator at dispatch.
    const QString commandText = blockerRecovery_.commandText;
    submitBlockerRecoveryCommand(commandText, true,
                                 BlockerRecovery::Submitting::Resend);
    dispatcher_->dispatchReady();
}

void EngineSession::failBlockerRecovery(QString decisiveLine, QString explanation) {
    if (!blockerRecovery_.active) return;
    const BlockerRecovery recovery = blockerRecovery_;
    clearBlockerRecovery();
    if (recovery.resendCommandId > 0) router_->cancel(recovery.resendCommandId);
    if (recovery.standCommandId > 0 && !recovery.standDispatched)
        router_->cancel(recovery.standCommandId);
    emit scriptOutput(QStringLiteral(
        "[Engine] BLOCKED '%1': %2 -- %3. The command was not sent again.")
        .arg(recovery.commandText, decisiveLine, explanation));
    const auto held = responseTransactions_.find(recovery.heldTransactionId);
    if (held != responseTransactions_.end()) {
        held->second->fail(ResponseReason::Blocked, decisiveLine,
            QStringLiteral("blocked: %1 (%2)").arg(decisiveLine, explanation),
            responseJournal_.sequence());
        evaluateResponseTransactions();
    } else {
        dispatcher_->dispatchReady();
    }
}

void EngineSession::clearBlockerRecovery() {
    blockerRecovery_ = BlockerRecovery();
    blockerRecoveryTimer_->stop();
}

void EngineSession::evaluateResponseTransactions() {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QList<QPair<qint64, ResponseTransactionResult>> completed;
    for (auto iterator = responseTransactions_.begin();
         iterator != responseTransactions_.end();) {
        const ResponseTransactionResult result = iterator->second->evaluate(responseJournal_, nowMs);
        if (!result.complete()) {
            ++iterator;
            continue;
        }
        const qint64 transactionId = iterator->first;
        releaseCommandLane(result);
        completed.append(qMakePair(transactionId, result));
        iterator = responseTransactions_.erase(iterator);
    }
    if (responseTransactions_.empty()) responseTransactionTimer_->stop();
    for (const auto& item : completed) {
        CompletedResponseTransaction retained;
        retained.result = item.second;
        retained.completedAtMs = nowMs;
        completedResponseTransactions_.insert(item.first, retained);
        emit responsePresentationFinished(
            item.second.commandId, item.second.endSequence,
            item.second.reason == ResponseReason::Match);
        // The result is retained (takeResponseTransactionResult) either
        // way; only the script hand-back waits for the batch to drain.
        if (ingressBatchDepth_ > 0)
            deferredFinishedTransactions_.append(item.first);
        else
            emit responseTransactionFinished(item.first);
        emitCommandTransactionRecord(item.second, nowMs);
        pruneCompletedResponseTransactions(nowMs);
    }
    dispatcher_->dispatchReady();
}

void EngineSession::emitCommandTransactionRecord(
        const ResponseTransactionResult& result, qint64 completedAtMs) {
    auto stamp = [](qint64 ms) {
        if (ms <= 0) return QStringLiteral("-");
        return QDateTime::fromMSecsSinceEpoch(ms)
            .toString(QStringLiteral("HH:mm:ss.zzz"));
    };
    QString reason;
    switch (result.reason) {
    case ResponseReason::Set: reason = QStringLiteral("set"); break;
    case ResponseReason::Match: reason = QStringLiteral("match"); break;
    case ResponseReason::Prompt: reason = QStringLiteral("prompt"); break;
    case ResponseReason::Room: reason = QStringLiteral("room"); break;
    case ResponseReason::Disconnected:
        reason = QStringLiteral("disconnected"); break;
    case ResponseReason::DataLoss: reason = QStringLiteral("data_loss"); break;
    case ResponseReason::Blocked: reason = QStringLiteral("blocked"); break;
    case ResponseReason::Timeout: reason = QStringLiteral("timeout"); break;
    case ResponseReason::RegexError:
        reason = QStringLiteral("regex_error"); break;
    case ResponseReason::InvalidPattern:
        reason = QStringLiteral("invalid_pattern"); break;
    case ResponseReason::Pending: reason = QStringLiteral("pending"); break;
    }
    const QString metadata = QStringLiteral(
        "command=%1; owner=%2; reason=%3; pattern=%4; submitted=%5; "
        "dispatched=%6; completed=%7; ingress-fence=%8; dispatch-lag=%9ms; "
        "response-lag=%10ms")
        .arg(result.commandId)
        .arg(result.commandOwner, reason)
        .arg(result.patternIndex)
        .arg(stamp(result.submissionTimestampMs),
             stamp(result.dispatchTimestampMs),
             stamp(completedAtMs))
        .arg(result.ingressFenceSequence)
        .arg(result.dispatchTimestampMs > 0 && result.submissionTimestampMs > 0
             ? result.dispatchTimestampMs - result.submissionTimestampMs : -1)
        .arg(result.dispatchTimestampMs > 0
             ? completedAtMs - result.dispatchTimestampMs : -1);
    const QString payload = QStringLiteral("cmd: %1\nmatched: %2\ninput: %3")
        .arg(result.commandText, result.matchedText, result.input);
    emit commandTransactionCompleted(metadata, payload);
}

void EngineSession::pruneCompletedResponseTransactions(qint64 nowMs) {
    for (auto iterator = completedResponseTransactions_.begin();
         iterator != completedResponseTransactions_.end();) {
        if (nowMs - iterator.value().completedAtMs >= completedResponseTransactionTtlMs_) {
            iterator = completedResponseTransactions_.erase(iterator);
        } else {
            ++iterator;
        }
    }
    while (completedResponseTransactions_.size() > maximumCompletedResponseTransactions_) {
        completedResponseTransactions_.erase(completedResponseTransactions_.begin());
    }
}

void EngineSession::releaseCommandLane(const ResponseTransactionResult& result) {
    if (result.dispatchSequence == 0)
        router_->cancel(result.commandId);
    else
        router_->complete(result.commandId);
}

bool EngineSession::beginScript(QString name, QString* error,
                                LuaEngine** actor, qint64* scriptId) {
    if (scriptActors_.size() >= 64) {
        if (error) *error = QStringLiteral("at most 64 scripts may run per character");
        return false;
    }
    const ScriptRecord script = scriptSupervisor_->start(
        std::move(name), CommandPriority::Normal, QDateTime::currentMSecsSinceEpoch());
    if (script.id == 0) {
        if (error) *error = QStringLiteral("script identity could not be created");
        return false;
    }
    LuaEngine* runtime = nullptr;
    if (!actorScriptIds_.contains(lua_) && !lua_->isRunning()) {
        runtime = lua_;
    } else {
        runtime = new LuaEngine(router_, &state_, &responseJournal_, this);
        runtime->copyRuntimeBindingsFrom(*lua_);
        connectScriptActor(runtime);
    }
    scriptActors_.insert(script.id, runtime);
    actorScriptIds_.insert(runtime, script.id);
    // The base actor is reused across runs; a graceful request aimed at
    // the previous script must never leak into this one.
    runtime->clearGracefulStop();
    activeScriptId_ = script.id;
    if (QFileInfo(script.name).completeBaseName().compare(
                QStringLiteral("master-train"), Qt::CaseInsensitive) == 0) {
        runtime->beginMasterTrainRuntime();
    }
    runtime->setCommandContext(script.owner, script.cancellationContext, script.priority);
    runtime->setModuleStatus(&moduleStatus_, script.id);
    if (workflowClientFactory_) {
        WorkflowClient* workflow = workflowClientFactory_(
            script.id, script.name, runtime);
        runtime->setWorkflowClient(workflow);
        if (workflow != nullptr) actorWorkflowClients_.insert(runtime, workflow);
    } else {
        runtime->setWorkflowClient(defaultWorkflowClient_);
    }
    if (actor) *actor = runtime;
    if (scriptId) *scriptId = script.id;
    return true;
}

void EngineSession::finishScriptActor(LuaEngine* actor, bool success,
                                      QString error, bool explicitlyStopped) {
    const qint64 scriptId = actorScriptIds_.value(actor);
    if (scriptId == 0) return;
    const ScriptRecord script = scriptSupervisor_->record(scriptId);
    const bool wasMasterTrain = QFileInfo(script.name).completeBaseName().compare(
                QStringLiteral("master-train"), Qt::CaseInsensitive) == 0;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    cooperativeTasks_.cancelOwner(script.owner, nowMs);
    router_->cancelContext(script.cancellationContext
                           + QStringLiteral(":cleanup"));
    if (explicitlyStopped)
        scriptSupervisor_->stop(scriptId, nowMs);
    else
        scriptSupervisor_->finish(scriptId, success, error, nowMs);
    scriptActors_.remove(scriptId);
    actorScriptIds_.remove(actor);
    // Module rows have no life of their own: they leave with their actor,
    // whether this is completion, a kill, or an error unwind.
    moduleStatus_.clearScript(scriptId);
    WorkflowClient* workflow = actorWorkflowClients_.take(actor);
    actor->setWorkflowClient(nullptr);
    if (workflow != nullptr) workflow->deleteLater();
    activeScriptId_ = scriptActors_.isEmpty() ? 0 : scriptActors_.lastKey();
    if (wasMasterTrain)
        actor->finishMasterTrainRuntime(success && !explicitlyStopped, error);
    actor->setCommandContext(QString(), QString());
    emit scriptLifecycleEnded(scriptId);
    if (actor != lua_) actor->deleteLater();
    dispatcher_->dispatchReady();
}

void EngineSession::connectScriptActor(LuaEngine* actor) {
    connect(actor, &LuaEngine::scriptOutput,
            this, &EngineSession::scriptOutput);
    connect(actor, &LuaEngine::scriptFinished, this,
            [this, actor](bool success, QString error) {
        // Name it before the actor's record is gone: "Engine Lua finished."
        // without a name made a helper's end look like master-train's
        // (Account Board false red, 2026-09-15).
        const qint64 scriptId = actorScriptIds_.value(actor);
        const QString name = scriptId == 0
            ? QString() : scriptSupervisor_->record(scriptId).name;
        finishScriptActor(actor, success, error, false);
        emit scriptFinished(success, std::move(error), name);
    });
    connect(actor, &LuaEngine::scriptStopped, this, [this, actor]() {
        const qint64 scriptId = actorScriptIds_.value(actor);
        const QString name = scriptId == 0
            ? QString() : scriptSupervisor_->record(scriptId).name;
        finishScriptActor(actor, false, QString(), true);
        emit scriptStopped(name);
    });
    connect(this, &EngineSession::responseTransactionFinished,
            actor, &LuaEngine::notifyCommandResponseFinished);
}

QList<LuaEngine*> EngineSession::luaActors() const {
    if (scriptActors_.isEmpty()) return {lua_};
    return scriptActors_.values();
}

LuaEngine* EngineSession::actorForScript(qint64 scriptId) const {
    return scriptActors_.value(scriptId, nullptr);
}

} // namespace GrayEngine
