#ifndef GRAYDR_ENGINE_TRAVELEXECUTOR_H
#define GRAYDR_ENGINE_TRAVELEXECUTOR_H

#include <QHash>
#include <QList>
#include <QString>

#include "crossingprocedures.h"
#include "travelgraph.h"

namespace GrayEngine {

// Fixture-driven movement executor (ENGINE_TRAVEL.md slice 4). Qt Core
// only. This is a deterministic pull-based state machine: the caller owns
// dispatch, room-state observation, and time, and feeds them in as typed
// events; the executor never touches a socket, parser, GUI object, or
// timer. One travel attempt is the whole contract — there is no retry,
// stand/retreat recovery, or gameplay policy here. Unsupported quarantined
// actions are refused before anything is sent, never interpreted.
//
// The caller loop is:
//   begin(currentRoomId, route)          -> accepted or typed refusal
//   while active():
//     pendingCommand()                   -> command text to send, if any
//     commandDispatched()                -> after actually sending it
//     roomObserved(key, identityKnown)   -> parser room identity, as pack key
//     tick(elapsedMs) / commandFailed()/ interrupted()/ disconnected()/
//     cancel()                           -> as they happen
//   result()                             -> one typed outcome + evidence

enum class TravelExecutionReason {
    NotStarted,
    InProgress,
    Arrived,
    InvalidRoute,     // empty route or broken from->to chaining
    StartMismatch,    // caller's current room is not the route's start
    UnsupportedEdge,  // a step carries a quarantined/unspecified action
    CommandFailure,
    Timeout,
    WrongRoom,        // an observed identity is off-route
    CrossingUnavailable, // a crossing procedure reported the character
                         // cannot use it now (fare, citizenship, ...)
    Interrupted,
    Disconnected,
    Cancelled
};

struct TravelExecutionOptions {
    // Per-step ceiling covering every command of that step (compound
    // included) and the arrival wait. Wait actions extend the ceiling by
    // their own duration so a deliberate long ferry wait cannot instantly
    // time out. Procedure steps pace themselves from their own data
    // bounds instead.
    qint64 stepTimeoutMs = 15000;
    // Facts consulted by crossing-procedure branch requirements.
    QHash<QString, QString> travelerFacts;
    // Burst walking (agreed design 2026-08-14): up to this many
    // unconfirmed moves in flight across ROUNDTIME-FREE steps only; the
    // window always drains to zero before a step that can generate
    // roundtime. 1 = today's careful one-at-a-time walking.
    int typeaheadWindow = 1;
    // A step is roundtime-free (burstable) only when its recorded cost
    // is at or under this ceiling — plain walking pace.
    qint64 burstableCostCeilingMs = 400;
    // Confirmations stalling this long mid-burst means desync: stop
    // with a typed timeout so the traveler re-plans from where it is.
    qint64 burstStallTimeoutMs = 3000;
    // Ceiling on ONE step's wait at the wall (roundtime or stun). Lich
    // waits those out unbounded before its clock starts (global_defs
    // move: waitrt?; wait_while { stunned? }; then giveup_time), with
    // walk_to's 90s no-progress watchdog as the only backstop. This is
    // that backstop: generous enough for any real roundtime or stun,
    // short enough that a stuck indicator fails loudly instead of
    // hanging the walk forever.
    qint64 wallWaitTimeoutMs = 120000;
};

struct TravelExecutionResult {
    bool ok = false;
    TravelExecutionReason reason = TravelExecutionReason::NotStarted;
    int totalSteps = 0;
    int completedSteps = 0;
    int currentStepIndex = -1;   // step in progress or the step that failed
    int verifiedArrivals = 0;    // destination identity matched exactly
    int unverifiedArrivals = 0;  // synthetic-key destination; advance on any
                                 // room change, recorded as unverified
    qint64 observedRoomId = -1;  // last observed identity, off-route or not
    QString diagnostic;
};

class TravelExecutor {
public:
    static int maximumCommandUtf8Bytes() { return 1024 + 16; }

    // Crossing procedures (data/travel-crossings.yaml) execute Procedure
    // steps; without a catalog such steps are refused at begin().
    void setCrossingCatalog(const CrossingProcedureCatalog* catalog);
    const CrossingProcedureCatalog* crossingCatalog() const { return crossings_; }

    bool begin(qint64 currentRoomId, const QList<TravelRouteStep>& steps,
               const TravelExecutionOptions& options = TravelExecutionOptions());

    bool active() const;
    // The next command the caller should dispatch, empty while none is due
    // (waiting on a Wait action or on arrival confirmation).
    QString pendingCommand() const;
    // False while later non-wait commands of the same step remain: such a
    // prelude command ("stow left" before "climb creeper") settles at the
    // next prompt, never by a room change it cannot produce.
    bool pendingCommandIsFinalInStep() const;
    void commandDispatched();

    void roomObserved(qint64 packRoomKey, bool identityKnown = true);
    // A COMPLETED room push (Lich's nav-then-compass rule) — the only
    // event that confirms a burst move and frees a window slot.
    void roomPushConfirmed(qint64 packRoomKey, bool identityKnown);
    // The game said "you may only type ahead N": lower the window and
    // keep walking (Lich's self-calibration).
    void reduceTypeaheadWindow();
    // The same line also means the NEWEST send was dropped at the gate
    // — it never entered the game's queue and will never confirm.
    // Rewind the send cursor one step so that move is re-offered under
    // the lowered window (Lich's move() re-sends the refused command;
    // without this the walker believes the character is one room ahead
    // of reality and the next direction fails — live-hit 2026-08-16 on
    // Braxa, whose account allows only 1 typed-ahead command).
    void typeaheadRejected();
    // The game said "...wait N seconds" to a burst move: the oldest
    // unconfirmed command was rejected and will never confirm. Rewind the
    // send cursor to the confirmed position; the roundtime gate re-offers
    // the move once the roundtime clears (terrain roundtimes — mud, lava
    // — live-hit 2026-08-14; the stall watchdog used to end the walk).
    void burstRebuffed();
    // Roundtime is running: the burst stall watchdog must not count time
    // the game itself asked us to wait out.
    void setRoundtimePending(bool pending) { roundtimePending_ = pending; }
    // Stun is an on/off indicator with no duration, exactly as in Lich.
    // Like roundtime it is the game's own wall: a step waits at it
    // without spending its reply budget.
    void setStunPending(bool pending) { stunPending_ = pending; }
    // Re-arms this step's reply budget after a recognised refusal.
    void stepRetried();
    int burstInFlight() const {
        return inBurst() ? burstSentIndex_ - result_.currentStepIndex : 0;
    }
    // Game text, consumed only by an active crossing procedure.
    void lineReceived(const QString& line);
    bool inProcedureStep() const { return inProcedure_; }
    // True while the burst window governs sending: commands are
    // acknowledged at submission and confirmed by room order.
    bool inBurstWindow() const {
        return active() && !inProcedure_ &&
               (inBurst() || stepIsBurstable(result_.currentStepIndex));
    }
    // Drains the crossing play-by-play accumulated since the last call.
    QStringList takeProcedureJournal();
    // After a failed run: the edge of the step that failed, for
    // session-local route-around bookkeeping. False while running or
    // after success.
    bool failedEdge(qint64* fromRoomId, qint64* toRoomId) const;
    void tick(qint64 elapsedMs);
    void commandFailed(const QString& diagnostic);
    void interrupted(const QString& diagnostic = QString());
    // Rewrites an already-finished failure (the session learned the
    // character's position is unknown, so a re-plan would start from a
    // stale room). No effect while active or after an arrival.
    void reclassifyFailure(TravelExecutionReason reason,
                           const QString& diagnostic);
    // A recovery just cleared a condition (retreat, stand, stow): ask the
    // active crossing runner to send its last command again.
    void requestProcedureResend();
    // The active crossing runner's most recent command (empty outside a
    // procedure step) — for attributing observed room transitions.
    QString lastProcedureCommand() const {
        return inProcedure_ ? procedureRunner_.lastSentCommand()
                            : QString();
    }
    void disconnected();
    void cancel();

    TravelExecutionResult result() const;

private:
    struct PlannedCommand {
        bool isWait = false;
        qint64 waitMs = 0;
        QString text;
    };

    void finish(TravelExecutionReason reason, const QString& diagnostic);
    void enterStep(int stepIndex);
    void advanceAfterArrival(bool verified);
    void advanceCommandCursor();
    void settleProcedure();
    bool stepIsBurstable(int stepIndex) const;
    bool inBurst() const { return burstSentIndex_ > result_.currentStepIndex; }
    bool flattenStepCommands(const TravelAction& action,
                             QList<PlannedCommand>* commands) const;
    const PlannedCommand* currentCommand() const;

    QList<TravelRouteStep> steps_;
    TravelExecutionOptions options_;
    TravelExecutionResult result_;
    QList<PlannedCommand> stepCommands_;
    int commandIndex_ = 0;
    bool dispatchedAll_ = false;
    qint64 stepElapsedMs_ = 0;
    qint64 waitStartedElapsedMs_ = 0;
    qint64 stepBudgetMs_ = 0;
    // Time this step has spent held at the wall with nothing sent. Not
    // charged against stepBudgetMs_; bounded by wallWaitTimeoutMs.
    qint64 wallHeldMs_ = 0;
    bool stunPending_ = false;
    bool syntheticDestination_ = false;
    // The room identity observed when the current step was entered: a
    // synthetic-destination step counts a later, different identity as
    // its arrival once the move is fully dispatched.
    qint64 stepEntryObservedRoomId_ = -1;
    const CrossingProcedureCatalog* crossings_ = nullptr;
    CrossingProcedureRunner procedureRunner_;
    bool inProcedure_ = false;
    // Auto-disembark grace: a ferry-style crossing succeeds on its
    // docking room change, but the game moves the character to the dock
    // a beat LATER (live 2026-08-14). When such a success looks
    // off-route, the judgment is held until the next room observation or
    // one arrive-timeout, instead of failing WrongRoom immediately.
    bool disembarkGraceActive_ = false;
    bool disembarkGraceUsed_ = false;
    qint64 disembarkGraceRemainingMs_ = 0;
    qint64 disembarkGraceObservedAtEntry_ = -1;
    int journalConsumed_ = 0;
    // Burst window: steps [currentStepIndex, burstSentIndex_) are sent
    // but unconfirmed; confirmations advance currentStepIndex in order.
    int burstSentIndex_ = 0;
    qint64 burstSinceProgressMs_ = 0;
    // Set by every burst progress; the next tick's elapsed time spans
    // that progress and is not charged against the moves sent after it.
    bool burstProgressSinceTick_ = false;
    void noteBurstProgress() {
        burstSinceProgressMs_ = 0;
        burstProgressSinceTick_ = true;
    }
    bool roundtimePending_ = false;
    // Rooms recently entered/left on this route: late push completions
    // for them are stale echoes, not desyncs (rose thicket, 2026-08-15).
    QList<qint64> recentRoomKeys_;
    // One foreign push is a maze-wander echo until a second confirms it.
    bool foreignPushPending_ = false;
};

// The single place a typed action becomes game-command text. Direction
// words are the canonical long forms the game accepts; Say wraps its
// message; Interact sends its recorded verb text as-is (it was classified
// from a closed legacy vocabulary, not free text).
QString travelCommandText(const TravelAction& action);

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRAVELEXECUTOR_H
