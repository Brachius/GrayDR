#ifndef GRAYDR_ENGINE_LUAENGINE_H
#define GRAYDR_ENGINE_LUAENGINE_H

#include <QObject>
#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QPointer>
#include <QString>

#include <cstddef>
#include <functional>
#include <memory>

#include "nativematcher.h"
#include "responsejournal.h"
#include "commandrouter.h"
#include "gearconfiguration.h"
#include "mastertrainconfiguration.h"
#include "luaexecutionguard.h"
#include "scriptvarsstore.h"

struct lua_State;
class QTimer;

namespace GrayEngine {

class CommandRouter;
class CommandResponseOwner;
class ConfigurationService;
class CooperativeTaskOrchestrator;
class GameDataService;
class LuaConfigurationModule;
class LuaGameDataModule;
class LuaProfitModule;
class LuaTravelModule;
class ModuleStatusRegistry;
class ResourceLeaseManager;
class SessionState;
class TravelGraph;
class TravelSession;
class WorkflowClient;

class LuaEngine : public QObject {
    Q_OBJECT

public:
    static constexpr quint64 MaximumLuaMemoryBytes = 32ULL * 1024ULL * 1024ULL;
    static constexpr int MaximumLogArguments = 64;
    static constexpr int MaximumLogUtf8Bytes = 64 * 1024;
    static constexpr int MaximumNativeStringInputBytes = 8 * 1024 * 1024;
    static constexpr int MaximumNativeStringPatternBytes = 256;
    static constexpr int MaximumNativeSortItems = 100000;
    static constexpr int MaximumWaitMilliseconds = 60 * 60 * 1000;
    static constexpr int MaximumResponseWatches = ResponseWatchRegistry::MaximumEntries;

    explicit LuaEngine(CommandRouter* router, SessionState* state, QObject* parent = nullptr);
    LuaEngine(CommandRouter* router, SessionState* state, ResponseJournal* responseJournal,
              QObject* parent = nullptr);
    ~LuaEngine() override;

    bool run(QString source, QString* error = nullptr,
             QStringList arguments = QStringList());
    bool runFile(QString path, QString* error = nullptr,
                 QStringList arguments = QStringList());
    bool isRunning() const;
    bool protectedFromKillAll() const { return protectedFromKillAll_; }
    bool hiddenFromList() const { return hiddenFromList_; }

    // Typed-input claim (accepted design 2026-08-13): while a script is
    // parked in dr.wait_input, a Manual line matching the claim pattern
    // resumes the script with the line and is consumed (returns true).
    // A non-matching line releases the claim (script resumes with nil,
    // "released") and returns false so the line continues to the game.
    bool offerTypedInput(const QString& line);
    int maximumExecutionSliceMs() const;
    quint64 luaMemoryBytes() const;
    quint64 peakLuaMemoryBytes() const;
    // Graceful-stop intent (.gk/.gka): "boundary" = halt only at plan
    // boundaries (the .gk master-train contract), "full" = activity
    // checkpoints react too. Scripts poll dr.graceful_requested(); the
    // engine never forces the exit — a stalled wind-down stays visible
    // and .ka remains the hard stop (user law: loud failures).
    // Diagnostic (.memory report): the Lua heap of this actor in KB
    // (lua_gc GCCOUNT), zero when no state exists. Same-thread only.
    int luaMemoryKb() const;
    GameDataService* gameDataService() const { return gameDataService_; }

    void requestGracefulStop(const QString& mode);
    // A graceful request targets the CURRENT run only. beginScript
    // clears it so a reused actor never hands a stale "stop please" to
    // the next script (live 2026-08-31: a fresh .master-train after a
    // completed .gka wound itself down immediately).
    void clearGracefulStop() { gracefulStopMode_.clear(); }
    QString gracefulStopMode() const { return gracefulStopMode_; }
    void setCommandResponseOwner(CommandResponseOwner* owner);
    void setCommandContext(QString owner, QString cancellationContext,
                           CommandPriority priority = CommandPriority::Normal);
    void setConfigurationService(ConfigurationService* service,
                                 QString scopeId);
    void setCooperativeTaskOrchestrator(CooperativeTaskOrchestrator* tasks);
    void setGameDataService(GameDataService* service);
    void setTravelGraph(const TravelGraph* graph);
    void setTravelSession(TravelSession* session);
    void setTravelerFactsProvider(
        std::function<QHash<QString, QString>()> provider);
    void setResourceLeaseManager(ResourceLeaseManager* leases);
    // Active Scripts module rows: this actor's dr.status_publish/clear
    // write into the session registry under its own script id.
    void setModuleStatus(ModuleStatusRegistry* registry, qint64 scriptId);
    void setWorkflowClient(WorkflowClient* client);
    void notifyCommandDispatched(const QString& owner);
    void notifyCommandResponseFinished(qint64 transactionId);
    // Persistent per-character script variables (script-vars.json in
    // the profile directory that holds engine.yaml).
    void setScriptVarsDirectory(QString directory, QString characterId);
    // Called with the character id every time setScriptVarsDirectory
    // sets it (the host session records it for cross-session lookups).
    void setCharacterNameObserver(std::function<void(QString)> observer);
    // dr.scripts.start_on(character, name, args, {unless_running=...}):
    // the host resolves the other session and starts the script there.
    // Returns the status word ("started" / "already_running" /
    // "busy:<script>") or an empty string with *error set.
    void setRemoteScriptStarter(
        std::function<QString(QString character, QString name,
                              QStringList arguments, QString unlessRunning,
                              QString* error)> starter);
    void setProfitLedgerDirectory(QString directory);
    // Saved gear configuration read for dr.gear.list().
    void setGearProvider(
        std::function<GearConfigurationParseResult()> provider);
    void setMasterTrainProvider(
        std::function<MasterTrainConfigurationParseResult()> provider);
    // Copies frontend/session service bindings into another isolated Lua
    // actor. Script execution state, waits, watches, hooks, and command
    // identity are deliberately not copied.
    void copyRuntimeBindingsFrom(const LuaEngine& source);
    void setScriptHostCallbacks(
        std::function<qint64(QString, QStringList, QString*)> starter,
        std::function<int(QString)> stopper,
        std::function<QJsonArray()> listProvider);
    void beginMasterTrainRuntime();
    void finishMasterTrainRuntime(bool success, const QString &error);
    void requestMasterTrainControl(const QString &action);
    QString masterTrainStatusText() const;
    // Shared Lua libraries: every *.lua in this directory is executed
    // into the global state (sorted by name) before each script run, so
    // library edits apply on the next run without a restart.
    void setLibraryDirectory(QString directory);

signals:
    void scriptOutput(QString text);
    void scriptFinished(bool success, QString error);
    // Explicit stop is a different lifecycle outcome from a script error.
    // Emitted after all cooperative on_stop hooks have completed.
    void scriptStopped();

public slots:
    void notifyPrompt();
    void notifyText(QByteArray text, bool prompt);
    void notifyCastRoundtime(int milliseconds);
    void notifyRoom();
    void notifyInventory();
    void notifyContainer();
    void notifyCombat(QString text);
    void notifyVital(QString id, QString value);
    void notifyDisconnected();
    void stop();

private:
    struct LuaMemoryBudget {
        size_t currentBytes = 0;
        size_t peakBytes = 0;
        size_t maximumBytes = 0;
    };

    static void* allocateLuaMemory(void* context, void* pointer,
                                   size_t oldSize, size_t newSize);
    static int send(lua_State* state);
    static int statusPublish(lua_State* state);
    static int statusClear(lua_State* state);
    static int acquireLease(lua_State* state);
    static int renewLease(lua_State* state);
    static int releaseLease(lua_State* state);
    static int command(lua_State* state);
    static int history(lua_State* state);
    static int watchAdd(lua_State* state);
    static int watchGet(lua_State* state);
    static int watchReset(lua_State* state);
    static int watchSet(lua_State* state);
    static int watchRemove(lua_State* state);
    static int log(lua_State* state);
    static int connected(lua_State* state);
    static int pending(lua_State* state);
    static int stateSnapshot(lua_State* state);
    static int fieldValue(lua_State* state);
    static int schemaSnapshot(lua_State* state);
    static int skillsGet(lua_State* state);
    static int skillsSnapshot(lua_State* state);
    static int skillsGains(lua_State* state);
    static int dataGet(lua_State* state);
    static int dataKeys(lua_State* state);
    static int dataIndex(lua_State* state);
    static int vital(lua_State* state);
    static int status(lua_State* state);
    static int hands(lua_State* state);
    static int varsGet(lua_State* state);
    static int varsSet(lua_State* state);
    static int gearList(lua_State* state);
    static int gearRules(lua_State* state);
    static int masterTrainConfiguration(lua_State* state);
    static int masterTrainTakeControl(lua_State* state);
    static int masterTrainReport(lua_State* state);
    static int onStop(lua_State* state);
    static int creatures(lua_State* state);
    static int activeSpells(lua_State* state);
    static int preparedSpell(lua_State* state);
    static int knownAbilities(lua_State* state);
    static int prepRemaining(lua_State* state);
    static int inventoryContains(lua_State* state);
    static int containerContains(lua_State* state);
    static int regexMatch(lua_State* state);
    static int regexCaptures(lua_State* state);
    static int gracefulRequested(lua_State* state);
    static int waitMilliseconds(lua_State* state);
    static int waitInput(lua_State* state);
    static int waitPrompt(lua_State* state);
    static int waitRoundtime(lua_State* state);
    static int roundtimeRemaining(lua_State* state);
    static int waitCastRoundtime(lua_State* state);
    static int character(lua_State* state);
    static int charInfo(lua_State* state);
    static int waitRoom(lua_State* state);
    static int waitInventory(lua_State* state);
    static int waitContainer(lua_State* state);
    static int waitCombat(lua_State* state);
    static int waitVital(lua_State* state);
    static int waitText(lua_State* state);
    static int waitRegex(lua_State* state);
    static int workflowAcquire(lua_State* state);
    static int workflowRenew(lua_State* state);
    static int workflowRelease(lua_State* state);
    static int workflowWait(lua_State* state);
    static int workflowHandoff(lua_State* state);
    static int workflowIncoming(lua_State* state);
    static int workflowNextHandoff(lua_State* state);
    static int workflowAcknowledge(lua_State* state);
    static int workflowCancel(lua_State* state);
    static int workflowResult(lua_State* state);
    static int workflowWaitResult(lua_State* state);
    static int workflowSend(lua_State* state);
    static int workflowReceive(lua_State* state);
    static int workflowDrain(lua_State* state);
    static int workflowOnline(lua_State* state);
    static int taskBegin(lua_State* state);
    static int taskRequestInterrupt(lua_State* state);
    static int taskCheckpoint(lua_State* state);
    static int taskResume(lua_State* state);
    static int taskFinish(lua_State* state);
    static int taskCurrent(lua_State* state);
    static int scriptsStart(lua_State* state);
    static int scriptsStartOn(lua_State* state);
    static int scriptsStop(lua_State* state);
    static int scriptsList(lua_State* state);
    static int scriptsNoKillAll(lua_State* state);
    static int scriptsHide(lua_State* state);

    void installCapabilityPolicy();
    void installApi();
    bool resume(QString* error, int argumentCount = 0);
    bool evaluateResponseTransaction(qint64 nowMs);
    void pushResponseResult(lua_State* state, const ResponseTransactionResult& result);
    void pushHistoryResult(lua_State* state, const ResponseHistoryResult& result);
    void clearResponseTransaction();
    void cancelCommandResponseTransaction();
    void notifyWorkflowWaitCompleted(qint64 waitId);
    void notifyWorkflowHandoffRequested(qint64 handoffId);
    void notifyWorkflowHandoffCompleted(qint64 handoffId);
    void notifyWorkflowMessageAvailable(qint64 messageId);
    void clearTimedWaitState();
    void setError(QString* error, const QString& value) const;
    bool loadLibraries(QString* error);
    void startStopHooks(bool explicitStop, bool success, QString error);
    void startNextStopHook();
    void finishLifecycle();
    void completeLifecycle();
    // True once a prompt has been journaled after this run's final
    // command went out (and nothing is still waiting to go out).
    bool finalCommandBoundarySeen() const;
    void noteCommandResponse(const ResponseTransactionResult& result);
    static constexpr int kLifecycleBoundaryCapMs = 3000;
    void destroyCoroutine();
    void clearStopHooks();

    LuaMemoryBudget luaMemoryBudget_;
    lua_State* lua_ = nullptr;
    lua_State* coroutine_ = nullptr;
    int coroutineReference_ = -2;
    bool waitingForPrompt_ = false;
    bool waitingForRoundtime_ = false;
    bool waitingForCastRoundtime_ = false;
    bool waitingForRoom_ = false;
    bool waitingForInventory_ = false;
    bool waitingForContainer_ = false;
    bool waitingForCombat_ = false;
    QString waitingForVital_;
    QString waitingForText_;
    QString waitingForRegex_;
    bool waitingForRegexCaseInsensitive_ = false;
    QString textWaitBuffer_;
    LuaExecutionGuard executionGuard_;
    NativeMatcher matcher_;
    ResponseJournal ownedResponseJournal_;
    ResponseJournal* responseJournal_ = nullptr;
    std::unique_ptr<ResponseTransaction> responseTransaction_;
    ResponseWatchRegistry responseWatches_;
    CommandResponseOwner* commandResponseOwner_ = nullptr;
    QString commandOwner_ = QStringLiteral("lua");
    QString commandCancellationContext_ = QStringLiteral("lua-script");
    CommandPriority commandPriority_ = CommandPriority::Normal;
    CooperativeTaskOrchestrator* cooperativeTasks_ = nullptr;
    std::unique_ptr<LuaConfigurationModule> configurationModule_;
    std::unique_ptr<LuaGameDataModule> gameDataModule_;
    std::unique_ptr<LuaProfitModule> profitModule_;
    std::unique_ptr<LuaTravelModule> travelModule_;
    std::unique_ptr<ScriptVarsStore> scriptVars_;
    QString gracefulStopMode_;
    QString scriptVarsCharacter_;
    std::function<GearConfigurationParseResult()> gearProvider_;
    std::function<MasterTrainConfigurationParseResult()>
        masterTrainProvider_;
    QString pendingMasterTrainControl_;
    QString masterTrainStatus_ = QStringLiteral("not running");
    QString libraryDirectory_;
    QList<int> stopHookReferences_;
    bool runningStopHooks_ = false;
    int currentStopHookReference_ = -2;
    bool lifecycleExplicitStop_ = false;
    bool lifecycleSuccess_ = false;
    QString lifecycleError_;
    bool commandIssuedThisRun_ = false;
    int pendingCommandDispatches_ = 0;
    bool finishingAfterCommand_ = false;
    // Journal position of this run's latest command (submit, then moved
    // to its dispatch): the "finished" announcement waits for the first
    // prompt journaled after it, so it paints after the final response.
    qint64 lastCommandJournalSequence_ = 0;
    // True when that command's response transaction closed on a prompt
    // (the boundary has been seen); a match-completed one still needs the
    // prompt after its matched line, a bare send the prompt after dispatch.
    bool lastCommandBoundaryClosed_ = false;
    // Cap on that wait (2026-09-13: an empty bank held a finished
    // sell-loot open for 9 s until someone walked in). Cosmetic ordering
    // must never keep a finished script "running".
    QTimer* lifecycleTimer_ = nullptr;
    ResourceLeaseManager* resourceLeases_ = nullptr;
    ModuleStatusRegistry* moduleStatus_ = nullptr;
    qint64 moduleStatusScriptId_ = 0;
    QPointer<WorkflowClient> workflowClient_;
    bool waitingForTimer_ = false;
    bool waitingForInput_ = false;
    QString inputClaimPattern_;
    qint64 workflowLeaseWaitId_ = 0;
    bool waitingForWorkflowHandoff_ = false;
    qint64 workflowHandoffResultId_ = 0;
    bool waitingForWorkflowMessage_ = false;
    QTimer* waitTimer_ = nullptr;
    qint64 commandResponseTransactionId_ = 0;
    QTimer* responseTimer_ = nullptr;
    CommandRouter* router_ = nullptr;
    SessionState* sessionState_ = nullptr;

    // Retained non-owning/copyable service bindings used when EngineSession
    // creates another isolated Lua actor for a concurrent script.
    ConfigurationService* configurationService_ = nullptr;
    QString configurationScopeId_;
    GameDataService* gameDataService_ = nullptr;
    const TravelGraph* travelGraph_ = nullptr;
    TravelSession* travelSession_ = nullptr;
    std::function<QHash<QString, QString>()> travelerFactsProvider_;
    QString scriptVarsDirectory_;
    QString profitLedgerDirectory_;
    std::function<qint64(QString, QStringList, QString*)> scriptStarter_;
    std::function<int(QString)> scriptStopper_;
    std::function<QJsonArray()> scriptListProvider_;
    std::function<void(QString)> characterNameObserver_;
    std::function<QString(QString, QString, QStringList, QString, QString*)>
        remoteScriptStarter_;
    bool protectedFromKillAll_ = false;
    bool hiddenFromList_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUAENGINE_H
