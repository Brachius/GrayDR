#ifndef GRAYDR_ENGINE_TRAVELSESSION_H
#define GRAYDR_ENGINE_TRAVELSESSION_H

#include <QObject>
#include <QString>

#include <functional>

#include "commandresponseowner.h"
#include "travelexecutor.h"
#include "travelgraph.h"
#include "travelresponsecatalog.h"

namespace GrayEngine {
class SessionState;
}

namespace GrayEngine {

// Session-side travel orchestration (ENGINE_TRAVEL.md slice 5, second
// half). Composes the shared immutable TravelGraph, the deterministic
// TravelExecutor, and the existing dispatch-bound response transactions
// into one attempt-scoped conductor. Qt Core only; no socket, parser,
// timer, or GUI object. The runtime owner feeds room identity
// (onRoomNumber, from SessionState::roomNumber updates), transaction
// completion (onTransactionFinished), elapsed time (tick), and
// disconnects; commands go out through the injected CommandResponseOwner
// with completeOnRoom transactions so pacing and roundtime stay with the
// established dispatcher. One attempt per start(); route-level retry
// remains script policy, but WITHIN a step the session now executes the
// recovery its response catalog names (stand, retreat-retreat, unhide,
// open-once, stow feet, timed waits, verb corrections â€” the full Lich
// move() repertoire, decided with the user 2026-08-14). Every trigger
// text lives in data/travel-responses.yaml; this code only knows the
// closed recovery vocabulary, so game-content churn stays a data edit.

enum class TravelStartReason {
    Started,
    Unavailable,        // no graph or no command owner
    Busy,               // an attempt is already active
    UnknownLocation,    // no observed room identity to start from
    Unresolved,         // destination did not resolve (unknown room/tag)
    AmbiguousDestination,
    AlreadyThere,
    NoRoute,            // unreachable/too long/invalid per route reason
    RouteNotExecutable, // executor refused (quarantined action, bad chain)
    Dead,               // pre-flight: the character is dead; never
                        // command a ghost (Croflux lesson, 2026-08-14)
    InvalidRequest
};

struct TravelStartResult {
    bool started = false;
    TravelStartReason reason = TravelStartReason::InvalidRequest;
    QString diagnostic;
    TravelDestinationResult resolution;
    TravelRouteResult route;
};

struct TravelSessionStatus {
    bool active = false;
    TravelExecutionResult execution;
    qint64 pendingTransactionId = 0;
    qint64 destinationRoomId = -1;
    // Latest catalog-classified game response observed during this attempt,
    // whether it ended the attempt or merely explained slowness.
    TravelResponseMatch lastResponse;
};

class TravelSession : public QObject {
    Q_OBJECT

public:
    explicit TravelSession(QObject* parent = nullptr);

    void setGraph(const TravelGraph* graph);
    void setCommandOwner(CommandResponseOwner* owner);
    void setExecutionOptions(const TravelExecutionOptions& options);
    // Injected classifier over the editable response catalog. A function,
    // not the catalog itself, so only the process composition layer links
    // the catalog; fixtures inject lambdas.
    void setResponseClassifier(
        std::function<TravelResponseMatch(const QString&)> classifier);
    // Crossing procedures (data/travel-crossings.yaml) for Procedure
    // route steps; forwarded to the executor.
    void setCrossingCatalog(const CrossingProcedureCatalog* catalog);
    const CrossingProcedureCatalog* crossingCatalog() const { return executor_.crossingCatalog(); }
    // Traveler facts consulted by route planning so conditioned edges
    // only serve qualified characters. A provider, not a snapshot:
    // facts change between trips.
    void setTravelerFactsProvider(
        std::function<QHash<QString, QString>()> provider);
    // Structured character state for pre-flight checks: dead refuses the
    // start, sitting/prone sends stand before the first move. Optional â€”
    // without it every condition is still handled reactively by text.
    void setSessionState(const SessionState* state);
    // Map-issue capture (user request 2026-08-14): every terminal travel
    // failure appends one JSON line here â€” room, edge, command, reason,
    // diagnostic â€” ready-made override material. Empty disables.
    void setMapIssuesPath(const QString& path);
    // Map learning (user design 2026-08-14): every observed room
    // transition during non-burst travel appends one JSON line here â€”
    // from, to, command, title â€” so crossings' interiors and the
    // community map's blind spots become real map data. Empty disables.
    void setMapLearnedPath(const QString& path);
    // Hand mapping (Brachius 2026-10-10, ".automap"): while recording, every
    // room change the character makes, typed or scripted, appends one
    // JSON line here: from, to, the commands sent between the two rooms,
    // the new room's name and exits, how many darkness answers came on
    // the way, and who walked. The Data Editor's Map tab turns the lines
    // into links, rooms and dark marks. Empty disables.
    void setMapAutomapPath(const QString& path);
    void setCharacterName(const QString& name);
    // "start" | "stop" | "status": returns one line for the player.
    QString automap(const QString& word);
    bool recording() const { return recording_; }
    // Every command that left for the game (typed or scripted), for the
    // recorder; source is the CommandSource value.
    void onCommandDispatched(const QString& text, int source);

    // Session-local crossings to route around (shared with the Lua
    // search so a refused gate stops looking like the nearest way in).
    const QSet<QPair<qint64, qint64>>& refusedCrossings() const {
        return refusedCrossings_;
    }

    // The standing sourcing rule (user directive 2026-08-13): facts the
    // GAME exposes are discovered, never typed. Every parsed skill rank
    // becomes a fact (name lowercased, spaces to underscores, value =
    // rank) OVERRIDING any configured value; configured facts remain
    // only for what the game has not been probed for yet (citizenship,
    // account).
    static QHash<QString, QString> travelerFactsFromState(
        const SessionState& state,
        QHash<QString, QString> configuredFacts);

    // A completed room push from the parser (nav-then-compass): the
    // only event that confirms burst moves. roomId is the push's own
    // <nav rm=...> id, stamped by the parser at emission â€” pairing the
    // push with separately-delivered room state desyncs when two rooms
    // arrive in one network chunk (live-proven 2026-08-14). Empty =
    // the game withheld the id (bare <nav/>): the push still frees a
    // slot, recorded as unverified.
    void onRoomPushCompleted(const QString& roomId);

    // Destination spec mirrors dr.travel.resolve: exactly one selector.
    TravelStartResult startToRoom(qint64 destinationRoomId);
    TravelStartResult startToTag(const QString& tag);

    bool active() const;
    TravelSessionStatus status() const;

    // Latest room identity observed by this session, for callers that
    // default a search to "from here". -1 until a room has been seen.
    qint64 observedRoomId() const;

    // Event feeds from the owning runtime.
    void onRoomNumber(const QString& roomNumber);
    // sequence is the parser bridge's emission number for this line; 0
    // (tests, callers without arrival stamping) bypasses the pre-start
    // line fence.
    void onGameLine(const QString& line, qint64 sequence = 0);

    // Returns the newest emission sequence at call time; captured when a
    // trip starts so pre-start text is never claimed by travel.
    void setArrivalSequenceProvider(std::function<qint64()> provider) {
        arrivalSequenceProvider_ = std::move(provider);
    }
    void onTransactionFinished(qint64 transactionId);
    void tick(qint64 elapsedMs);
    void onDisconnected();
    void cancel();

signals:
    void travelStarted();
    void travelFinished(bool ok);
    // One human-readable line per crossing-procedure decision (the
    // play-by-play debug journal), emitted as it happens.
    void crossingNote(QString note);

private:
    TravelStartResult beginResolved(const TravelDestinationResult& resolution);
    // Route planning starts from SessionState, the per-character authority.
    // onRoomNumber still drives an active attempt, but a missed/deferred feed
    // must never leave an idle conductor planning from stale private state.
    void synchronizeObservedRoomFromState();
    void pump();
    void drainCrossingJournal();
    void finishIfTerminal();
    // Recovery machinery: complaint -> queued recovery commands -> re-send
    // of the interrupted move (or the crossing runner's own resend when a
    // procedure step was interrupted). Sentinel entries with an empty
    // command mean "re-send the move".
    struct RecoveryAction {
        qint64 delayMs = 0;
        QString command;  // empty = re-send the interrupted move
    };
    void applyRecovery(const TravelResponseMatch& match,
                       const QString& line);
    void queueRecovery(const QStringList& commands, qint64 resendDelayMs,
                       bool bounded = true);
    void processRecoveryQueue(qint64 elapsedMs);
    qint64 submitReflex(const QString& command);
    void resetRecoveryCountersIfNewStep();

    const TravelGraph* graph_ = nullptr;
    CommandResponseOwner* owner_ = nullptr;
    std::function<TravelResponseMatch(const QString&)> classifier_;
    std::function<QHash<QString, QString>()> travelerFactsProvider_;
    std::function<qint64()> arrivalSequenceProvider_;
    qint64 lineFence_ = 0;
    // Crossings that refused this character (fare, citizenship, ...):
    // routed around for the rest of the session, cleared on disconnect.
    QSet<QPair<qint64, qint64>> refusedCrossings_;
    // The edge a guard just refused (guarded_entrance). Nothing about a
    // guard is remembered: only the reroute that starts next, from the
    // guard's own room, goes around it; any other start drops it, so every
    // later trip tries the guarded way again (Brachius 2026-09-26).
    bool guardDetourPending_ = false;
    QPair<qint64, qint64> guardDetourEdge_;
    // Wrong-room desyncs per edge: first offense replans, second benches.
    QHash<QPair<qint64, qint64>, int> wrongRoomOffenses_;
    // Burst-window commands in flight: acknowledged at submission,
    // confirmed by room order; their transactions settle asynchronously
    // and only hard failures matter.
    QSet<qint64> burstTransactionIds_;
    TravelResponseMatch lastResponse_;
    TravelExecutionOptions options_;
    TravelExecutor executor_;
    bool active_ = false;
    qint64 destinationRoomId_ = -1;
    qint64 pendingTransactionId_ = 0;
    int pendingTransactionStep_ = -1;
    qint64 lastObservedRoomId_ = -1;
    bool hasObservedRoom_ = false;
    // A walk saw a pitch-dark room and no lit room has identified itself
    // since: lastObservedRoomId_ is no longer where the character stands.
    bool inDarkSinceLastRoom_ = false;
    // The bridge's line number when each step's latest move was submitted,
    // and the number of the line being handled now: a line at or below a
    // move's number arrived before that move went out and cannot answer it.
    QHash<int, qint64> moveSubmitSequence_;
    qint64 lineSequence_ = 0;
    const SessionState* sessionState_ = nullptr;
    QString mapIssuesPath_;
    QString mapLearnedPath_;
    // ".automap" recorder state (see setMapAutomapPath).
    void recordRoom(qint64 roomId);
    void appendAutomapRecord(const QJsonObject& record);
    QString mapAutomapPath_;
    QString characterName_;
    bool recording_ = false;
    qint64 recordLastRoom_ = -1;
    QStringList recordCommands_;
    int recordDarkSteps_ = 0;
    int recordMoves_ = 0;
    int recordDarkRooms_ = 0;
    // After a mid-burst "...wait" rebuff, hold all burst re-sends until
    // every in-flight burst transaction settles: the rebuff dropped ONE
    // command; the rest are still queued server-side and re-sending
    // early duplicates moves (live 2026-08-15, Archer's Ford).
    bool burstDrainHold_ = false;
    // A hard rejection heard mid-burst, waiting for the drain so the
    // room pushes settle and the failure lands on the true step.
    QString pendingBurstFailure_;
    // Recovery state, reset per step: the command to re-send, queued
    // recovery actions, attempt caps (per the user's rules: door opened
    // once, stow-feet failure stops DEAD rather than abandoning the
    // item, five recoveries per step before giving the step up).
    QString lastStepCommand_;
    QList<RecoveryAction> recoveryQueue_;
    QSet<qint64> reflexTransactionIds_;
    // Every recovery command owns one response transaction; the interrupted
    // movement is withheld until recovery reaches its explicit completion
    // response. This prevents a failed move's late reply from building
    // overlapping retreat/move batches that survive into a re-plan (Alaint,
    // live 2026-08-24).
    QSet<qint64> recoveryTransactionIds_;
    QHash<qint64, QString> recoveryCommands_;
    bool recoveryCycleActive_ = false;
    bool engagementRecoveryActive_ = false;
    bool engagementEscaped_ = false;
    bool engagementStandRequired_ = false;
    // Retreats sent in the CURRENT engagement cycle. The response-driven
    // retreat loop is bounded (Alaint, live 2026-08-29: a classification
    // gap left the escape flag unreachable and retreat re-sent at prompt
    // speed, ~7/s for six hours). A fresh engagement starts a fresh count.
    int engagementRetreatAttempts_ = 0;
    int recoveryStep_ = -2;
    int recoveryAttemptsThisStep_ = 0;
    int stowFeetAttemptsThisStep_ = 0;
    bool triedOpenThisStep_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRAVELSESSION_H
