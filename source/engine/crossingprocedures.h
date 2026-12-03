#ifndef GRAYDR_ENGINE_CROSSINGPROCEDURES_H
#define GRAYDR_ENGINE_CROSSINGPROCEDURES_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include "travelgraph.h"           // TravelCondition + conditionsSatisfied
#include "travelresponsecatalog.h" // TravelMatcherKind

namespace GrayEngine {

// Multi-step game passages as editable data (data/travel-crossings.yaml):
// gates, ferries, escorts — send a command, recognize which known reply
// came back, take the right continuation, wait (bounded) for
// announcements, confirm arrival. The engine owns only the small closed
// vocabulary and the matching mechanics; every command and game string
// lives in the data file (scripting-primitives-synthesis.md: reflexes in
// the engine, content in data). Loading is fail-closed, mirroring
// TravelResponseCatalog. The runner is a pure state machine like
// TravelExecutor: no timers, no sockets — the session feeds it dispatch
// confirmations, game lines, room changes, and elapsed time, and reads
// back the pending command and a human-readable journal (the user's
// play-by-play debug log, designed in from the start).

struct CrossingMatcher {
    TravelMatcherKind kind = TravelMatcherKind::Fragment;
    QString text;
};

enum class CrossingOutcomeKind {
    Proceed,      // continue with the next step
    Branch,       // continue in a named branch (may require traveler facts)
    Unavailable,  // crossing cannot serve this character now (typed reason)
    Restart       // run the whole procedure again (bounded)
};

enum class CrossingStepKind { Send, Expect, WaitFor, Arrive, Restart,
                              Traverse, Wander, Jump };

struct CrossingExpectEntry {
    CrossingMatcher matcher;
    CrossingOutcomeKind outcome = CrossingOutcomeKind::Proceed;
    QString branchName;  // outcome == Branch
    QString reason;      // outcome == Unavailable
};

struct CrossingStep {
    CrossingStepKind kind = CrossingStepKind::Send;
    QString command;                    // Send; may hold ${fact} tokens —
                                        // substituted from traveler facts
                                        // at entry, step skipped when a
                                        // fact is absent (a character
                                        // with no footwear configured
                                        // simply skips "remove
                                        // ${footwear}")
    QList<CrossingExpectEntry> expect;  // Expect
    // Jump ("goto: <branch>", 2026-10-06, the mausoleum coffin): continue
    // in that branch. With an expect that branches back, a branch becomes
    // a loop ("look at the wheel; the wanted picture, or pull the rope and
    // look again"). The procedure's maximum_jumps bounds every loop.
    QString jumpBranch;
    // Expect only: a room change counts as success and proceeds (live
    // 2026-08-13: a night-gate knock succeeds silently by admission —
    // the refusal is a message but the success is a room change).
    bool expectRoomChangeProceeds = false;
    // Expect only: outcome applied when the reply window expires with
    // no recognized line, instead of a TimedOut failure (the ice-road
    // skates wear: an unrecognized reply means cross carefully, not
    // give up).
    bool hasTimeoutOutcome = false;
    CrossingExpectEntry timeoutOutcome;  // matcher unused
    QList<CrossingMatcher> waitFor;     // WaitFor: any matcher completes it
    qint64 waitTimeoutMs = 0;           // WaitFor (required, bounded)
    qint64 arriveTimeoutMs = 0;         // Arrive (0 = default)
    bool arriveAutoDisembark = false;   // Arrive
    QString arriveManualExit;           // Arrive fallback command
    // Arrive: ignore any PENDING room change (e.g. the boarding move)
    // and wait for the NEXT one — for rides that end with the game
    // moving the character itself (airship deck).
    bool arriveFresh = false;
    // Traverse: a fixed multi-move passage (the ice road) walked ONE
    // move at a time, each confirmed by a room change — never bursts.
    // Careful mode inserts the ritual commands between moves and uses
    // the careful delay; any careful trigger line degrades the rest of
    // the passage permanently (bescort's ice-road contract, copied
    // deliberately: nobody knows how the game measures speed).
    QStringList traverseMoves;
    qint64 traverseMoveTimeoutMs = 0;      // per move (0 = default)
    qint64 traverseMoveDelayMs = 0;        // pause before each fast move
    qint64 traverseCarefulDelayMs = 0;     // pause before each careful move
    QStringList traverseCarefulCommands;   // ritual between careful moves
    QList<CrossingMatcher> traverseCarefulTriggers;
    bool traverseStartCareful = false;
    // Repeat mode (river swims, 2026-08-14): each listed move REPEATS
    // until the game refuses it (a repeat_end line), then the next
    // move takes over; the list running out ends the passage. Mirrors
    // bescort's swim-until-stuck staging. Total sends are capped.
    bool traverseRepeat = false;
    QList<CrossingMatcher> traverseRepeatEnd;
    // Wander (Zaulfung swamp maze, 2026-10-02): bescort's maze walker.
    // Reads each room's "Obvious paths/exits" line and "You also see"
    // objects, remembers rooms by compass position, prefers an exit not
    // tried yet (else the nearest room that still has one), and ends when
    // an objects line matches `until`. A `reset` line (the swamp gas
    // shifting the maze, "You can't go there.") forgets the map and looks
    // again. Starts on the room display the previous command produces,
    // or sends LOOK first when look_first is set.
    QList<CrossingMatcher> wanderUntil;
    QList<CrossingMatcher> wanderReset;
    qint64 wanderMoveTimeoutMs = 0;        // per move (0 = default)
    int wanderMaximumMoves = 0;            // 0 = default
    bool wanderLookFirst = false;
};

struct CrossingBranch {
    QList<TravelCondition> requires;  // evaluated against traveler facts
    QString unavailableReason;        // reported when requires fail
    QList<CrossingStep> steps;
};

// A toll the crossing charges on boarding (2026-09-16, the Segoltha
// ferry: 35 copper Kronars each way). Travel reports it on the planned
// route; the money step in the walk scripts settles it before departure.
// The exchange block is the band-aid rule for characters whose only bank
// account is elsewhere: spend that much of their own currency at a
// money-changer, withdrawing it first when on-hand coin is below the
// minimum. Every value is data, never code.
struct CrossingFare {
    QString currency;            // e.g. "kronars"
    int copper = 0;              // per boarding
    bool roundTrip = true;       // settle both directions before leaving
    QString exchangeSpend;       // e.g. "1 silver dok"
    int exchangeMinimumCopper = 0;  // withdraw exchangeWithdraw when on-hand < this
    QString exchangeWithdraw;    // e.g. "1 silver dok"
    bool present() const { return copper > 0 && !currency.isEmpty(); }
};

struct CrossingProcedure {
    QString name;
    int maximumRestarts = 3;
    int maximumJumps = 60;          // goto steps taken in one run
    CrossingFare fare;
    QList<CrossingStep> steps;
    QMap<QString, CrossingBranch> branches;
    // Catalog-wide rebuffs (typeahead throttle, "...wait N seconds"):
    // when one arrives while a reply is expected, the last command is
    // sent again instead of counting toward the reply timeout.
};

struct CrossingCatalogLoadResult {
    bool ok = false;
    QString diagnostic;
    int procedureCount = 0;
};

class CrossingProcedureCatalog {
public:
    static int maximumProcedures() { return 128; }
    static int maximumStepsPerList() { return 32; }
    static int maximumTraverseMoves() { return 64; }
    static int maximumTextUtf8Bytes() { return 512; }
    static qint64 maximumWaitTimeoutMs() { return 30 * 60 * 1000; }

    CrossingCatalogLoadResult loadFile(const QString& path);
    CrossingCatalogLoadResult loadBytes(const QByteArray& bytes,
                                        const QString& sourceName);

    bool isLoaded() const { return loaded_; }
    int procedureCount() const { return procedures_.size(); }
    bool contains(const QString& name) const;
    CrossingProcedure procedure(const QString& name) const;

private:
    bool loaded_ = false;
    QMap<QString, CrossingProcedure> procedures_;
};

enum class CrossingRunStatus {
    Idle,
    InProgress,
    Succeeded,
    Unavailable,  // typed reason: character cannot use this crossing now
    TimedOut,     // bounded wait expired with no recognized development
    Failed        // structural (unknown branch, restart cap)
};

class CrossingProcedureRunner {
public:
    static qint64 defaultExpectAllowanceMs() { return 15000; }
    static qint64 defaultArriveTimeoutMs() { return 10000; }
    static qint64 defaultTraverseMoveTimeoutMs() { return 60000; }
    static qint64 defaultWanderMoveTimeoutMs() { return 30000; }
    static int defaultWanderMaximumMoves() { return 200; }
    static int maximumJournalLines() { return 400; }

    void begin(const CrossingProcedure& procedure,
               const QHash<QString, QString>& travelerFacts);

    bool active() const { return status_ == CrossingRunStatus::InProgress; }
    CrossingRunStatus status() const { return status_; }
    QString reason() const { return reason_; }

    // A success that came from an Arrive step whose data says the game
    // moves the character itself (auto_disembark) — the real room push
    // lands a beat AFTER the success, so the arrival judgment may need
    // to wait (segoltha ferry, live 2026-08-14).
    bool succeededWithAutoDisembark() const { return succeededAutoDisembark_; }
    // The succeeding Arrive step's own timeout bound (default applied).
    qint64 succeededArriveTimeoutMs() const {
        return succeededArriveTimeoutMs_ > 0 ? succeededArriveTimeoutMs_
                                             : defaultArriveTimeoutMs();
    }

    // The command waiting to be sent to the game, if any; the session
    // dispatches it and confirms with commandDispatched().
    QString pendingCommand() const;
    void commandDispatched();

    void lineReceived(const QString& line);
    void roomChanged();
    void advanceTime(qint64 elapsedMs);
    // The session's condition recovery (retreat, stand, stow) cleared
    // the obstacle that ate the last command: send it again.
    void requestResend();
    // The executor observed the step's DESTINATION room identity: any
    // traverse in progress is complete regardless of remaining moves
    // (live 2026-08-14: the swim reached the north bank and kept
    // probing strokes instead of noticing it had arrived).
    void destinationReached();

    // Human-readable play-by-play of every decision this run made.
    QStringList journal() const { return journal_; }
    // The command most recently sent to the game by this run — the one
    // a room transition observed right now is attributable to (map
    // learning, 2026-08-14).
    QString lastSentCommand() const { return lastSentCommand_; }

private:
    void enterStep(int index);
    void enterTraverseMoveWait();
    void wanderLine(const CrossingStep& step, const QString& line);
    void wanderRoomRead(const CrossingStep& step, const QStringList& exits);
    QString wanderChooseExit() const;
    void applyOutcome(const CrossingExpectEntry& entry);
    void enterBranch(const QString& name);
    void restartProcedure();
    void finish(CrossingRunStatus status, const QString& reason);
    void note(const QString& line);
    const CrossingStep* currentStep() const;

    CrossingProcedure procedure_;
    QHash<QString, QString> facts_;
    QList<CrossingStep> activeSteps_;
    int stepIndex_ = -1;
    bool awaitingDispatch_ = false;
    bool manualExitSent_ = false;
    bool resendPending_ = false;
    // Roundtime-aware resend (user 2026-08-14: swims must not hammer
    // commands through roundtime): "...wait N seconds." delays the
    // resend by N seconds; other rebuffs wait one.
    qint64 resendDelayRemainingMs_ = 0;
    QString lastSentCommand_;
    qint64 stepElapsedMs_ = 0;
    int restarts_ = 0;
    int jumps_ = 0;
    bool roomChangePending_ = false;
    // Traverse state: index of the move being executed, whether its
    // room change is still owed, which ritual command is being sent
    // (-1 = none), the pre-move delay left, and the sticky careful flag.
    int traverseIndex_ = -1;
    bool traverseAwaitingRoom_ = false;
    int traverseRitualIndex_ = -1;
    qint64 traverseDelayRemainingMs_ = 0;
    bool traverseCareful_ = false;
    int traverseSends_ = 0;
    // Wander state: the remembered rooms (compass position + exits, an
    // exit's value is the room it leads to or -1 when not tried), the
    // room the character stands in (-1 = not read yet), the move whose
    // room display is owed, and the current display's objects line.
    struct WanderRoom {
        int x = 0;
        int y = 0;
        QMap<QString, int> exits;
    };
    QList<WanderRoom> wanderRooms_;
    int wanderCurrent_ = -1;
    QString wanderPendingMove_;   // short direction sent, display owed
    QString wanderNextMove_;      // short direction to send next
    bool wanderAwaitingDisplay_ = false;
    bool wanderNeedLook_ = false;
    QString wanderObjects_;
    int wanderMoves_ = 0;
    bool succeededAutoDisembark_ = false;
    qint64 succeededArriveTimeoutMs_ = 0;
    CrossingRunStatus status_ = CrossingRunStatus::Idle;
    QString reason_;
    QStringList journal_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_CROSSINGPROCEDURES_H
