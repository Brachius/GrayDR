#ifndef GRAYDR_ENGINE_ENGINESESSION_H
#define GRAYDR_ENGINE_ENGINESESSION_H

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <map>
#include <memory>

#include <functional>

#include "commandrouter.h"
#include "commandresponseowner.h"
#include "cooperativetasks.h"
#include "eventsequence.h"
#include "modulestatusregistry.h"
#include "responsejournal.h"
#include "scriptsupervisor.h"
#include "sessionstate.h"
#include "transportledger.h"
#include "typedinputrouter.h"

namespace GrayEngine {

class CommandDispatcher;
class CommandRouter;
class LuaEngine;
class RoomMarkWatcher;
class TravelSession;
class WorkflowClient;

// Frontend-neutral boundary for one character engine. Frontends feed parsed
// events through the slots below and consume commands/events through signals.
// No GUI, parser, socket, or Qt Network object is visible to this class.
class EngineSession : public QObject, public CommandResponseOwner {
    Q_OBJECT

public:
    explicit EngineSession(QObject* parent = nullptr);
    ~EngineSession() override;

    SessionState* state();
    const SessionState* state() const;
    ResponseJournal* responseJournal();
    const ResponseJournal* responseJournal() const;
    TransportLedger* transportLedger();
    const TransportLedger* transportLedger() const;
    ResourceLeaseManager* resourceLeases();
    const ResourceLeaseManager* resourceLeases() const;
    CooperativeTaskOrchestrator* cooperativeTasks();
    const CooperativeTaskOrchestrator* cooperativeTasks() const;
    ScriptSupervisor* scriptSupervisor();
    const ScriptSupervisor* scriptSupervisor() const;
    // Active Scripts module rows published by Lua actors (list_issues.md).
    ModuleStatusRegistry* moduleStatusRegistry();
    const ModuleStatusRegistry* moduleStatusRegistry() const;
    qint64 activeScriptId() const;
    QJsonObject supervisionState();

    qint64 notifyTransportConnected(qint64 timestampMs);
    qint64 notifyTransportDisconnected(qint64 timestampMs);
    qint64 recordInboundBytes(QByteArray payload, qint64 timestampMs);
    qint64 recordOutboundBytes(QByteArray payload, qint64 timestampMs,
                               qint64 commandId = 0, int commandSource = -1,
                               bool containsAuthenticationSecret = false,
                               QString purpose = QStringLiteral("socket-write"),
                               QString commandOwner = {});

    bool submitCommand(QString text, CommandSource source = CommandSource::Manual);
    bool submitCommandIntent(CommandIntent intent);
    qint64 submitCommandResponse(QString text, QList<ResponsePattern> patterns,
                                 ResponseTransactionOptions options,
                                 QString* error = nullptr,
                                 CommandSource source = CommandSource::Manual) override;
    qint64 submitCommandResponseIntent(CommandIntent intent,
                                       QList<ResponsePattern> patterns,
                                       ResponseTransactionOptions options,
                                       QString* error = nullptr) override;
    bool takeResponseTransactionResult(qint64 transactionId,
                                       ResponseTransactionResult* result) override;
    bool cancelResponseTransaction(qint64 transactionId) override;
    bool responseTransactionDispatched(qint64 transactionId) override;
    bool run(QString source, QString* error = nullptr);
    bool runScript(QString path, QString* error = nullptr,
                   QStringList arguments = QStringList(),
                   qint64* scriptId = nullptr);
    void stopScript();
    bool stopScript(qint64 scriptId);
    int stopScriptsByName(QString name);
    // Graceful stop (.gk/.gka, 2026-08-30): mark intent and let scripts
    // wind down at their own checkpoints (dr.graceful_requested()).
    // .gk master-train gets "boundary" (finish the current activity
    // fully, halt the plan); everything else gets "full" (activity
    // checkpoints fire; combat finishes its current kill first). A
    // stalled wind-down is never escalated here — .ka stays the hammer.
    int requestGracefulStop(const QString& name);
    int requestGracefulStopAll();
    // .gka cascade: queue a graceful stop onto every EngineSession in
    // this process, each on its own thread.
    static void broadcastGracefulStopAll();
    // .quit cascade [close]: ask every EngineSession in this process to
    // log its character out (and close its window when asked), each on
    // its own thread. Hosts act on quitRequested.
    static void broadcastQuitAll(bool closeWindow);
    // .master-train cascade (user 2026-09-14): start the named script on
    // every EngineSession in this process that is not already running it.
    static void broadcastStartScriptAll(const QString& name,
                                        const QStringList& arguments = {});
    // Targeted start (Brachius 2026-09-20, the handoff tester): start `name`
    // with `arguments` on the EngineSession whose character is
    // `character` (case-insensitive), on that session's own thread, and
    // wait for the verdict. Returns "started"; "already_running" when
    // that session already runs `name`; "busy:<script>" when it runs
    // `unlessRunning` (or, with an empty unlessRunning, any script) so the
    // caller can take the running script's own path instead; on failure
    // an empty string with *error set ("no session for X", or the start
    // error). Never targets the calling session.
    static QString startScriptOn(const QString& character, const QString& name,
                                 const QStringList& arguments,
                                 const QString& unlessRunning, QString* error);
    bool scriptRunning() const;
    QList<ScriptRecord> runningScripts() const;
    void setWorkflowClient(WorkflowClient* client);
    void setWorkflowClientFactory(
        std::function<WorkflowClient*(qint64 scriptId,
                                      const QString& scriptName,
                                      QObject* owner)> factory);
    // Production frontends enable one quiet EXP ALL 0 snapshot when a
    // character first becomes game-ready. It is opt-in so isolated engine
    // tests and embedders retain explicit command control.
    void setAutomaticSkillBootstrap(bool enabled);
    // Production frontends may name ordinary packaged scripts that should
    // start once when a character session first becomes game-ready. A manual
    // stop is sticky for that connection; reconnecting permits one fresh
    // start. The scripts retain their normal .k/.ka/.kd semantics.
    void setAutomaticStartupScripts(QStringList names);

    // "Print experience gains" (Character page). The reader answers at
    // print time, so a Studio change applies at once; without a reader
    // nothing is printed. Call before the session starts receiving text.
    void setExperienceGainPrintReader(std::function<bool()> reader);

    // The native travel conductor is engine-owned work even though go2.lua
    // supplies its user-facing policy. Registering it here lets the standard
    // lifecycle commands cancel movement as well as Lua actors.
    void setTravelSession(TravelSession* session);
    // Learns water/dark rooms from room arrivals (engine/roommarks.h).
    // Not owned; lives as long as the session's host does.
    void setRoomMarkWatcher(RoomMarkWatcher* watcher) { roomMarkWatcher_ = watcher; }

    // Returns the most recent transport receive sequence. Command dispatch
    // snapshots it so parser publications originating in older socket reads
    // cannot satisfy the new command's response transaction.
    void setIngressSequenceProvider(std::function<qint64()> provider);

    // Typed-input routing (accepted design 2026-08-13). Manual
    // submissions consult the Lua input claim, then alias/promotion/
    // prefix routing; script names resolve to <scriptsRoot>/<name>.lua.
    // The reader returns the effective text value of a configuration
    // field id (commands.script_prefix / commands.promoted /
    // commands.aliases); without a reader the built-in defaults apply.
    void setScriptsRoot(QString directory);
    void setInputRoutingConfigReader(
        std::function<QString(const QString& fieldId)> reader);
    bool runScriptByName(const QString& name, const QStringList& arguments,
                         QString* error, qint64* scriptId = nullptr);
    // Route one typed line without submitting it. Returns true when the
    // line was consumed (input claim, script start, or the
    // script-not-found reply); otherwise *replacement holds the text the
    // caller should submit to the game (alias-expanded when an alias
    // applied). Frontends with their own submission semantics (the
    // primary GrayDR command line's typed CommandIntent) call this
    // first, then submit the replacement their own way.
    bool routeManualInput(const QString& text, QString* replacement);

    // Internal diagnostics used by focused engine tests and compatibility
    // wrappers. Production frontends use only EngineSession's own contract.
    CommandRouter* commandRouter();
    LuaEngine* luaEngine();
    CommandDispatcher* commandDispatcher();

    // Memory diagnostics (2026-09-01): the same per-actor report the
    // .memory command prints, built on the engine thread and delivered
    // by signal so the GUI-side diagnostics timer never reads engine
    // state cross-thread. Invoke queued; consume memoryDiagnosticsReady.
    Q_INVOKABLE void publishMemoryDiagnostics();

signals:
    // A typed ".map" asked for the community map window. The engine owns
    // the command, the GUI owns the window; this signal is the boundary.
    void mapWindowRequested(QString argument);
    // A typed ".chat ..." for the LNet chat client the GUI owns.
    void chatCommandRequested(QString argument);
    void memoryDiagnosticsReady(QStringList lines);
    void commandReady(QString text, int source);
    void commandDispatched(qint64 commandId, qint64 sequence, QString text,
                           int source, QString owner);
    // Main-window story grouping for ordinary serial response commands.
    // These are presentation fences only: they never gate dispatch, parser
    // state, or Lua delivery.
    void responsePresentationStarted(qint64 commandId);
    void responsePresentationTextJournaled(qint64 sequence);
    void responsePresentationFinished(qint64 commandId, qint64 endSequence,
                                      bool matchedText);
    void responseTransactionFinished(qint64 transactionId);
    // Debug-log instrumentation (2026-08-19): one record per completed
    // command response transaction — submission/dispatch/completion
    // times and what satisfied it — so command-ordering races are read
    // from the wire log instead of theorized about.
    void commandTransactionCompleted(QString metadata, QString payload);
    void scriptOutput(QString text);
    // "[XP] First Aid +2, Small Edged +1": the mind state steps since the
    // last prompt, when "Print experience gains" is on.
    void experienceGainOutput(QString text);
    // name: the finished script's supervisor name ("master-train", a path),
    // empty when unknown. Last so slots taking (success, error) still bind.
    void scriptFinished(bool success, QString error, QString name);
    // A user-initiated stop (.stop/.k/.ka/.kd). Carries the script name so
    // frontends can announce it; a silent stop is indistinguishable from a
    // vanished script (live 2026-08-19).
    void scriptStopped(QString name);
    // .quit [cascade] [close] (user 2026-09-12): the host sends the game's
    // quit through its own disconnect path — which marks the coming
    // disconnect as the user's so nothing reconnects — and closes the
    // window only when closeWindow is set (a plain quit leaves the window
    // open showing "[disconnected]", like a typed quit).
    void quitRequested(bool closeWindow);
    // .testdc (Brachius 2026-09-20): the host closes the game socket WITHOUT
    // the user-quit mark, so the drop looks like a real link death and
    // the automatic reconnect runs (reconnect-recovery, master-train
    // restart). A test hook; nothing else emits it.
    void linkDropRequested();
    void scriptLifecycleEnded(qint64 scriptId);
    void skillCatalogRefreshFinished(bool success, int skillCount);
    // Game-ready transition (first prompt after connect, or disconnect).
    // Emitted only on change so cross-session consumers (workflow-hub
    // presence) can hold a published flag instead of calling back into
    // this session from another character's context.
    void connectionStateChanged(bool connected);
    // Reply to publishActiveScriptsStatus: a value copy of the current
    // script/module rows, safe to consume from any thread.
    void activeScriptsStatus(QList<GrayEngine::ActiveScriptStatusRow> rows);
    // INFO parse observed the character's race/guild. Frontends cache the
    // values instead of reading SessionState across the thread boundary.
    void characterIdentityObserved(QString race, QString guild);

public slots:
    // Parser socket-read boundary. Automated command dispatch is held until
    // every visible/state event from the batch has been published, preventing
    // a matched first line from overtaking later lines already received with it.
    // Script resumption is held the same way: a command whose answer line
    // matches mid-batch is not handed back to its script until the batch has
    // drained, so the roundTime/castTime tags and prompt that ride behind the
    // answer in the same packet are already in SessionState when the script
    // reads them (2026-09-12: a prepare matched, wait_prep saw no countdown,
    // the cast went out unprepared and backfired).
    void beginIngressBatch();
    void endIngressBatch();
    void notifyConnected();
    void notifyDisconnected();
    void notifyPrompt();
    void notifyPromptWithProvenance(qint64 ingressSequence);
    // One upward mind state step. Steps are added up per skill and printed
    // as one line, "First Aid(+2), Small Edged(+1)", at the next prompt.
    void notifySkillGained(QString name, int change, int from);
    void notifyText(QByteArray text, bool prompt);
    void notifyTextWithProvenance(QByteArray text, bool prompt,
                                  qint64 ingressSequence);
    void notifyCastRoundtime(int milliseconds);
    // Tests: shorten the blocker-recovery wall (default 120 s).
    void setBlockerRecoveryWallMs(int milliseconds) { blockerRecoveryWallMs_ = milliseconds; }
    void notifyRoom();
    void notifyRoomWithProvenance(qint64 ingressSequence);
    void notifyRoomPushCompletedWithProvenance(QString roomId,
                                               qint64 ingressSequence);
    void notifyInventory();
    void notifyContainer();
    void notifyCombat(QString text);
    void notifyVital(QString id, QString value);
    void notifyStatus(QString id, QString value);
    void notifyHand(QString side, QString text, QString noun,
                    QString existId);
    void notifyCreatures(QStringList entries);
    void notifyActiveSpells(QStringList lines);
    void notifyPreparedSpell(QString name);
    // Emits activeScriptsStatus with a value snapshot. Renderers invoke
    // this (queued once engines live on their own threads) instead of
    // walking runningScripts()/moduleStatusRegistry() directly.
    void publishActiveScriptsStatus();
    // Frontend command-line entry: manual input runs typed-input routing
    // (claims, aliases, script prefix) then submits with the command
    // line's intent; scripted legacy input submits directly. One-way so
    // the GUI can invoke it queued across the thread boundary; echo and
    // socket write still flow back through commandDispatched.
    void submitFrontendInput(QString text, bool scripted);

private:
    struct CompletedResponseTransaction {
        ResponseTransactionResult result;
        qint64 completedAtMs = 0;
    };

    void onCommandDispatched(qint64 commandId, QString text, int source, QString owner);
    void emitCommandTransactionRecord(const ResponseTransactionResult& result,
                                      qint64 completedAtMs);
    void refreshInputRouting();
    bool handleScriptLifecycleCommand(const QString &text);
    QStringList memoryReportLines();
    bool handleActiveMasterTrainCommand(const QString &text);
    bool handleMapCommand(const QString &text);
    bool handleChatCommand(const QString &text);
    bool activeScriptIsMasterTrain() const;
    int stopAllScripts(bool force);
    bool stopTravel();
    void listRunningScripts(bool includeHidden);
    void evaluateResponseTransactions();
    void pruneCompletedResponseTransactions(qint64 nowMs);
    void releaseCommandLane(const ResponseTransactionResult& result);
    bool beginScript(QString name, QString* error, LuaEngine** actor,
                     qint64* scriptId);
    void connectScriptActor(LuaEngine* actor);
    QList<LuaEngine*> luaActors() const;
    LuaEngine* actorForScript(qint64 scriptId) const;
    void finishScriptActor(LuaEngine* actor, bool success, QString error,
                           bool explicitlyStopped);
    void queueAutomaticSkillBootstrap();
    void parseKnownAbilities(const QString& rendered);
    void startAutomaticScriptsOnce();

    EventSequence eventSequence_;
    SessionState state_;
    ResponseJournal responseJournal_;
    TransportLedger transportLedger_;
    ResourceLeaseManager resourceLeases_;
    CooperativeTaskOrchestrator cooperativeTasks_;
    ModuleStatusRegistry moduleStatus_;
    std::unique_ptr<ScriptSupervisor> scriptSupervisor_;
    CommandRouter* router_ = nullptr;
    LuaEngine* lua_ = nullptr;
    // This session's character, for startScriptOn's lookup. Written and
    // read only under the cascade registry mutex (it is set from the GUI
    // thread at window setup and read from other sessions' threads).
    QString characterName_;
    CommandDispatcher* dispatcher_ = nullptr;
    int ingressBatchDepth_ = 0;
    QList<qint64> deferredFinishedTransactions_;
    QTimer* responseTransactionTimer_ = nullptr;
    qint64 nextResponseTransactionId_ = 0;
    std::map<qint64, std::unique_ptr<CommandResponseTransaction>> responseTransactions_;
    QMap<qint64, CompletedResponseTransaction> completedResponseTransactions_;
    const int maximumCompletedResponseTransactions_ = 256;
    const qint64 completedResponseTransactionTtlMs_ = 300000;
    qint64 activeScriptId_ = 0;
    QMap<qint64, LuaEngine*> scriptActors_;
    QHash<LuaEngine*, qint64> actorScriptIds_;
    QHash<LuaEngine*, WorkflowClient*> actorWorkflowClients_;
    WorkflowClient* defaultWorkflowClient_ = nullptr;
    std::function<WorkflowClient*(qint64, const QString&, QObject*)>
        workflowClientFactory_;
    TypedInputRouter inputRouter_;
    QString scriptsRoot_;
    std::function<QString(const QString&)> inputRoutingConfigReader_;
    std::function<bool()> experienceGainPrintReader_;
    QMap<QString, int> pendingExperienceGains_;
    QHash<QString, SkillRecord> pendingSkillCatalog_;
    QHash<QString, int> pendingSkillModifiers_;
    bool skillCatalogRefreshActive_ = false;
    bool skillCatalogRefreshInvalid_ = false;
    bool skillModifierRefreshActive_ = false;
    bool worldTimeRefreshActive_ = false;
    bool automaticSkillBootstrapEnabled_ = false;
    bool automaticSkillBootstrapAttempted_ = false;
    enum class AbilityParseMode { None, Spells, Barbarian, Thief };
    AbilityParseMode abilityParseMode_ = AbilityParseMode::None;
    bool columnSpellbook_ = false;
    QStringList pendingKnownAbilities_;
    QStringList pendingKnownFeats_;
    QStringList automaticStartupScripts_;
    bool automaticStartupScriptsAttempted_ = false;
    QPointer<TravelSession> travelSession_;
    RoomMarkWatcher* roomMarkWatcher_ = nullptr;
    std::function<qint64()> ingressSequenceProvider_;

    // Roundtime-rebuff resend (the KB roundtime contract's final
    // defense): the server DISCARDS a command rejected with
    // "...wait N seconds.", so the discarded script command is
    // re-queued after publishing the stated wait as roundtime.
    // Manual typing is never resent (the player saw the rebuff).
    void handleRoundtimeRebuff(const QString& line);
    QString lastDispatchedText_;
    int lastDispatchedSource_ = 0;
    QString lastDispatchedOwner_;
    qint64 lastDispatchedAtMs_ = 0;
    qint64 lastDispatchedCommandId_ = 0;
    bool lastDispatchedCallerOwnsRebuff_ = false;
    int rebuffResendsRemaining_ = 0;
    // A rebuff resend keeps drawing the original line's budget; a fresh
    // line, even the same text again, gets a new one (Tirax 2026-09-25:
    // ten "infuse om 50" in a row stopped being resent after two).
    bool dispatchingRebuffResend_ = false;
    QSet<qint64> rebuffResendCommandIds_;

    // Blocker recovery (user decision 2026-09-18): the send layer makes
    // every scripted command LAND through the game's own blockers, the
    // way it already does through roundtime and typeahead — one retry
    // owner, for casting (dr.command) and bput callers alike. The game
    // refuses the command with one of ten lines; the engine holds the
    // script's open wait, recovers (waits out the stun/web indicator,
    // sends `stop play`, or sends `stand`), then re-sends the command.
    // Recovery that cannot complete ends the wait as Blocked with the
    // decisive game line (a hard stop for the script — user law: loud
    // failures). Not handled anywhere, by decision: asleep, "world
    // frozen", "would give away your hiding place", "failing to draw a
    // breath" (PvP) — they fall through to the caller's own wait.
public:
    struct BlockerRecovery {
        enum class Kind { None, Stunned, Webbed, Posture, Performing };
        bool active = false;
        Kind kind = Kind::None;
        QString blockerLine;
        QString commandText;
        int commandSource = 0;
        QString commandOwner;
        qint64 heldTransactionId = 0;
        qint64 resendCommandId = 0;
        qint64 startedMs = 0;
        // Posture: the engine's own `stand`, and the one kneel-then-stand
        // retry when the stand cost a roundtime and left the character
        // down (overburdened; user: "it doesn't always fail again, it's
        // rng ... if it can't stand when kneeling that should just stop").
        qint64 standCommandId = 0;
        bool standDispatched = false;
        qint64 standDispatchedMs = 0;
        int standAttempts = 0;
        bool waitingRoundtime = false;
        // A recovery command can dispatch synchronously inside the router
        // submit, before its id is known: the dispatch hook matches the
        // role being submitted by text instead.
        enum class Submitting { None, Stand, Resend, Other };
        Submitting submitting = Submitting::None;
    };
private:
    void handleBlockerReply(const QString& line);
    void handleBlockerRecoveryLine(const QString& line);
    void tickBlockerRecovery();
    void finishBlockerRecovery();
    // By value: callers pass members of blockerRecovery_, which this clears.
    void failBlockerRecovery(QString decisiveLine, QString explanation);
    void clearBlockerRecovery();
    qint64 submitBlockerRecoveryCommand(const QString& text, bool holdUntilStanding,
                                        BlockerRecovery::Submitting role);
    BlockerRecovery blockerRecovery_;
    QTimer* blockerRecoveryTimer_ = nullptr;
    // Ceiling on one hold at the wall (a stun or web that never clears,
    // a stand that never answers): travel's wallWaitTimeoutMs, 2 minutes.
    int blockerRecoveryWallMs_ = 120000;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_ENGINESESSION_H
