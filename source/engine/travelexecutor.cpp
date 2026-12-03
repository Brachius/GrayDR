#include "travelexecutor.h"

#include "traveldebug.h"

namespace GrayEngine {

namespace {

// Must match kSyntheticKeyFlag in travelpack/travelpackbuilder.cpp:
// bit 52 keeps synthetic keys double-safe (< 2^53) and disjoint from
// real uids (< 2^31).
const qint64 kSyntheticKeyFlag = qint64(1) << 52;

QString directionCommand(TravelDirection direction)
{
    switch (direction) {
    case TravelDirection::North: return QStringLiteral("north");
    case TravelDirection::South: return QStringLiteral("south");
    case TravelDirection::East: return QStringLiteral("east");
    case TravelDirection::West: return QStringLiteral("west");
    case TravelDirection::Northeast: return QStringLiteral("northeast");
    case TravelDirection::Northwest: return QStringLiteral("northwest");
    case TravelDirection::Southeast: return QStringLiteral("southeast");
    case TravelDirection::Southwest: return QStringLiteral("southwest");
    case TravelDirection::Up: return QStringLiteral("up");
    case TravelDirection::Down: return QStringLiteral("down");
    case TravelDirection::Out: return QStringLiteral("out");
    case TravelDirection::Aft: return QStringLiteral("aft");
    case TravelDirection::Forward: return QStringLiteral("forward");
    case TravelDirection::Port: return QStringLiteral("port");
    case TravelDirection::Starboard: return QStringLiteral("starboard");
    }
    return QString();
}

} // namespace

QString travelCommandText(const TravelAction& action)
{
    switch (action.kind) {
    case TravelActionKind::Direction:
        return directionCommand(action.direction);
    case TravelActionKind::Go:
        return QStringLiteral("go ") + action.text;
    case TravelActionKind::Climb:
        return action.text == QStringLiteral("climb")
                ? action.text
                : QStringLiteral("climb ") + action.text;
    case TravelActionKind::Say:
        return QStringLiteral("say ") + action.text;
    case TravelActionKind::Interact:
        return action.text;
    case TravelActionKind::Wait:
    case TravelActionKind::Compound:
    case TravelActionKind::Procedure:
    case TravelActionKind::Unspecified:
    case TravelActionKind::Unsupported:
        break;
    }
    return QString();
}

bool TravelExecutor::flattenStepCommands(const TravelAction& action,
                                         QList<PlannedCommand>* commands) const
{
    switch (action.kind) {
    case TravelActionKind::Unspecified:
    case TravelActionKind::Unsupported:
        return false;
    case TravelActionKind::Procedure:
        // Performed by the crossing-procedure runner, not by flat
        // commands; begin() validates the name against the catalog.
        return true;
    case TravelActionKind::Wait: {
        PlannedCommand command;
        command.isWait = true;
        command.waitMs = action.waitMs;
        commands->append(command);
        return true;
    }
    case TravelActionKind::Compound: {
        for (const TravelAction& step : action.steps) {
            if (!flattenStepCommands(step, commands))
                return false;
        }
        return !commands->isEmpty();
    }
    case TravelActionKind::Direction:
    case TravelActionKind::Go:
    case TravelActionKind::Climb:
    case TravelActionKind::Say:
    case TravelActionKind::Interact: {
        PlannedCommand command;
        command.text = travelCommandText(action);
        if (command.text.isEmpty() ||
                command.text.toUtf8().size() > maximumCommandUtf8Bytes())
            return false;
        commands->append(command);
        return true;
    }
    }
    return false;
}

void TravelExecutor::setCrossingCatalog(
    const CrossingProcedureCatalog* catalog)
{
    crossings_ = catalog;
}

bool TravelExecutor::begin(qint64 currentRoomId,
                           const QList<TravelRouteStep>& steps,
                           const TravelExecutionOptions& options)
{
    steps_ = steps;
    options_ = options;
    result_ = TravelExecutionResult();
    result_.totalSteps = steps.size();
    stepCommands_.clear();
    commandIndex_ = 0;
    dispatchedAll_ = false;
    stepElapsedMs_ = 0;
    stepBudgetMs_ = 0;
    wallHeldMs_ = 0;

    if (steps.isEmpty()) {
        finish(TravelExecutionReason::InvalidRoute,
               QStringLiteral("route has no steps"));
        return false;
    }
    for (int index = 0; index < steps.size(); ++index) {
        if (index > 0 &&
                steps.at(index).fromRoomId != steps.at(index - 1).toRoomId) {
            result_.currentStepIndex = index;
            finish(TravelExecutionReason::InvalidRoute,
                   QStringLiteral("route steps do not chain"));
            return false;
        }
        QList<PlannedCommand> commands;
        if (!flattenStepCommands(steps.at(index).action, &commands)) {
            result_.currentStepIndex = index;
            finish(TravelExecutionReason::UnsupportedEdge,
                   QStringLiteral("step %1 carries a quarantined or invalid action")
                       .arg(index));
            return false;
        }
        if (steps.at(index).action.kind == TravelActionKind::Procedure &&
            (crossings_ == nullptr ||
             !crossings_->contains(steps.at(index).action.text))) {
            result_.currentStepIndex = index;
            finish(TravelExecutionReason::UnsupportedEdge,
                   QStringLiteral("step %1 names an unknown crossing "
                                  "procedure: %2")
                       .arg(index)
                       .arg(steps.at(index).action.text));
            return false;
        }
    }
    if (steps.first().fromRoomId != currentRoomId) {
        result_.currentStepIndex = 0;
        result_.observedRoomId = currentRoomId;
        finish(TravelExecutionReason::StartMismatch,
               QStringLiteral("current room does not match the route start"));
        return false;
    }

    result_.reason = TravelExecutionReason::InProgress;
    // The verified start room seeds the observed identity so the first
    // step (a crossing included) can recognize a genuine room change.
    result_.observedRoomId = currentRoomId;
    enterStep(0);
    return true;
}

void TravelExecutor::enterStep(int stepIndex)
{
    TravelDebug::log("executor",
        QStringLiteral("enter step %1 (kind=%2 from=%3 to=%4)")
            .arg(stepIndex)
            .arg(static_cast<int>(steps_.at(stepIndex).action.kind))
            .arg(steps_.at(stepIndex).fromRoomId)
            .arg(steps_.at(stepIndex).toRoomId));
    result_.currentStepIndex = stepIndex;
    burstSentIndex_ = stepIndex;
    noteBurstProgress();
    recentRoomKeys_.append(steps_.at(stepIndex).fromRoomId);
    while (recentRoomKeys_.size() > 16)
        recentRoomKeys_.removeFirst();
    stepCommands_.clear();
    flattenStepCommands(steps_.at(stepIndex).action, &stepCommands_);
    commandIndex_ = 0;
    dispatchedAll_ = false;
    stepElapsedMs_ = 0;
    waitStartedElapsedMs_ = 0;
    wallHeldMs_ = 0;
    stepBudgetMs_ = options_.stepTimeoutMs;
    for (const PlannedCommand& command : stepCommands_) {
        if (command.isWait)
            stepBudgetMs_ += command.waitMs;
    }
    syntheticDestination_ =
        (steps_.at(stepIndex).toRoomId & kSyntheticKeyFlag) != 0;
    stepEntryObservedRoomId_ = result_.observedRoomId;
    inProcedure_ =
        steps_.at(stepIndex).action.kind == TravelActionKind::Procedure;
    disembarkGraceActive_ = false;
    disembarkGraceUsed_ = false;
    disembarkGraceRemainingMs_ = 0;
    disembarkGraceObservedAtEntry_ = -1;
    if (inProcedure_) {
        // Crossing procedures pace themselves from their own data
        // bounds; the flat step budget does not apply.
        dispatchedAll_ = true;
        journalConsumed_ = 0;
        procedureRunner_.begin(
            crossings_->procedure(steps_.at(stepIndex).action.text),
            options_.travelerFacts);
        return;
    }
    advanceCommandCursor();
}

bool TravelExecutor::active() const
{
    return result_.reason == TravelExecutionReason::InProgress;
}

const TravelExecutor::PlannedCommand* TravelExecutor::currentCommand() const
{
    if (!active() || dispatchedAll_ || commandIndex_ >= stepCommands_.size())
        return nullptr;
    return &stepCommands_.at(commandIndex_);
}

// Burstable = provably roundtime-free from the map data: plain walking
// actions at walking cost, no conditions, and a real (verifiable)
// destination. Everything else drains the window and runs alone.
bool TravelExecutor::stepIsBurstable(int stepIndex) const
{
    if (options_.typeaheadWindow <= 1)
        return false;
    if (stepIndex < 0 || stepIndex >= steps_.size())
        return false;
    // The first move of every walk (and every re-plan) runs solo, like
    // go2's first_move rule: dirty starts â€” typed while sitting,
    // engaged, or standing on gear â€” draw their complaint on move one,
    // recover, and only then does the window open (user, 2026-08-14).
    if (stepIndex == 0)
        return false;
    const TravelRouteStep& step = steps_.at(stepIndex);
    if (step.action.kind != TravelActionKind::Direction &&
        step.action.kind != TravelActionKind::Go)
        return false;
    if (step.cost.ms > options_.burstableCostCeilingMs)
        return false;
    if ((step.toRoomId & kSyntheticKeyFlag) != 0)
        return false;
    // A synthetic SOURCE breaks confirmation too: the live room answers
    // with a real uid the pack never recorded, so no push can match the
    // window's expectations (Riverhaven's River Road, live 2026-08-15).
    if ((step.fromRoomId & kSyntheticKeyFlag) != 0)
        return false;
    return true;
}

bool TravelExecutor::pendingCommandIsFinalInStep() const
{
    if (inProcedure_ || !active())
        return true;
    for (int index = commandIndex_ + 1; index < stepCommands_.size(); ++index) {
        if (!stepCommands_.at(index).isWait)
            return false;
    }
    return true;
}

QString TravelExecutor::pendingCommand() const
{
    if (inProcedure_)
        return active() ? procedureRunner_.pendingCommand() : QString();
    if (!active())
        return QString();
    // Burst window: offer the next roundtime-free step's command while
    // fewer than the allowance are unconfirmed. The window never spans
    // a step that can generate roundtime.
    if (stepIsBurstable(result_.currentStepIndex)) {
        const int inFlight = burstSentIndex_ - result_.currentStepIndex;
        if (inFlight < options_.typeaheadWindow &&
            stepIsBurstable(burstSentIndex_))
            return travelCommandText(steps_.at(burstSentIndex_).action);
        return QString();
    }
    if (inBurst())
        return QString();
    const PlannedCommand* command = currentCommand();
    if (command == nullptr || command->isWait)
        return QString();
    return command->text;
}

void TravelExecutor::advanceCommandCursor()
{
    // Zero-length waits complete instantly; a positive wait anchors its own
    // start time so consecutive waits elapse cumulatively, not in parallel.
    while (commandIndex_ < stepCommands_.size()) {
        const PlannedCommand& command = stepCommands_.at(commandIndex_);
        if (!command.isWait)
            return;
        if (command.waitMs <= 0) {
            ++commandIndex_;
            continue;
        }
        if (stepElapsedMs_ - waitStartedElapsedMs_ >= command.waitMs) {
            waitStartedElapsedMs_ += command.waitMs;
            ++commandIndex_;
            continue;
        }
        return;
    }
    dispatchedAll_ = true;
}

void TravelExecutor::commandDispatched()
{
    if (inProcedure_) {
        if (active()) {
            procedureRunner_.commandDispatched();
            settleProcedure();
        }
        return;
    }
    if (!active())
        return;
    // Burst send acknowledged: one more move in flight.
    if (stepIsBurstable(result_.currentStepIndex)) {
        const int inFlight = burstSentIndex_ - result_.currentStepIndex;
        if (inFlight < options_.typeaheadWindow &&
            stepIsBurstable(burstSentIndex_)) {
            ++burstSentIndex_;
            noteBurstProgress();
            TravelDebug::log("executor",
                QStringLiteral("burst ack: step %1 sent (cur=%2, %3 in "
                               "flight, window=%4)")
                    .arg(burstSentIndex_ - 1).arg(result_.currentStepIndex)
                    .arg(burstSentIndex_ - result_.currentStepIndex)
                    .arg(options_.typeaheadWindow));
            return;
        }
    }
    // The move is out: the wall wait is over and the reply budget starts
    // here (Lich sets giveup_time at exactly this point).
    wallHeldMs_ = 0;
    const PlannedCommand* command = currentCommand();
    if (command == nullptr || command->isWait)
        return;
    ++commandIndex_;
    waitStartedElapsedMs_ = stepElapsedMs_;
    advanceCommandCursor();
    // A move into a synthetic room is settled by its own room push, so
    // the push reaches roomObserved BEFORE this acknowledgement and was
    // set aside as mid-step. Judge it now; otherwise the step waits for
    // the game to re-send the room (Tirax, Zaulfung Dense Swamp 1265067,
    // 2026-10-02: 13 s going in, a 15 s step timeout coming back).
    if (dispatchedAll_ && syntheticDestination_ &&
        result_.observedRoomId >= 0 &&
        result_.observedRoomId != stepEntryObservedRoomId_) {
        TravelDebug::log("executor",
            QStringLiteral("synthetic arrival: room %1 seen before the "
                           "move settled (entered from %2)")
                .arg(result_.observedRoomId).arg(stepEntryObservedRoomId_));
        advanceAfterArrival(false);
    }
}

// A recovery handled a recognised refusal and is re-sending the move.
// Lich restarts its give-up clock on every such retry (each recovery
// branch calls put_dir again, which re-arms giveup_time); without this
// the budget keeps draining across retries that are making progress.
void TravelExecutor::stepRetried()
{
    if (!active() || inProcedure_)
        return;
    stepElapsedMs_ = 0;
    waitStartedElapsedMs_ = 0;
    wallHeldMs_ = 0;
}

void TravelExecutor::lineReceived(const QString& line)
{
    if (!active() || !inProcedure_)
        return;
    procedureRunner_.lineReceived(line);
    settleProcedure();
}

void TravelExecutor::burstRebuffed()
{
    if (!active() || inProcedure_ || !inBurst())
        return;
    TravelDebug::log("executor",
        QStringLiteral("burst rebuffed: rewinding sent %1 -> %2")
            .arg(burstSentIndex_).arg(result_.currentStepIndex));
    burstSentIndex_ = result_.currentStepIndex;
    noteBurstProgress();
}

bool TravelExecutor::failedEdge(qint64* fromRoomId, qint64* toRoomId) const
{
    if (active() || result_.ok || result_.currentStepIndex < 0 ||
        result_.currentStepIndex >= steps_.size())
        return false;
    *fromRoomId = steps_.at(result_.currentStepIndex).fromRoomId;
    *toRoomId = steps_.at(result_.currentStepIndex).toRoomId;
    return true;
}

QStringList TravelExecutor::takeProcedureJournal()
{
    const QStringList all = procedureRunner_.journal();
    if (journalConsumed_ >= all.size())
        return QStringList();
    const QStringList fresh = all.mid(journalConsumed_);
    journalConsumed_ = all.size();
    return fresh;
}

// Maps a terminal crossing outcome onto the executor's typed results;
// success is settled by roomObserved so arrivals stay identity-verified.
void TravelExecutor::settleProcedure()
{
    if (!active() || !inProcedure_)
        return;
    switch (procedureRunner_.status()) {
    case CrossingRunStatus::Idle:
    case CrossingRunStatus::InProgress:
        return;
    case CrossingRunStatus::Succeeded: {
        const qint64 expected = steps_.at(result_.currentStepIndex).toRoomId;
        const bool verified = result_.observedRoomId == expected;
        const bool offRoute = !verified && result_.observedRoomId >= 0 &&
            result_.observedRoomId !=
                steps_.at(result_.currentStepIndex).fromRoomId &&
            !syntheticDestination_;
        if (disembarkGraceActive_) {
            if (verified) {
                TravelDebug::log("executor",
                    QStringLiteral("disembark grace: dock push %1 arrived, "
                                   "arrival verified")
                        .arg(result_.observedRoomId));
                disembarkGraceActive_ = false;
                inProcedure_ = false;
                advanceAfterArrival(true);
                return;
            }
            if (result_.observedRoomId != disembarkGraceObservedAtEntry_ &&
                offRoute) {
                // A NEW room landed during the grace and it is still not
                // the destination â€” that is a genuine off-route ending.
                finish(TravelExecutionReason::WrongRoom,
                       QStringLiteral(
                           "the crossing ended in an off-route room"));
                return;
            }
            // Nothing new yet (or a source-room re-push): keep holding
            // until the observation or the grace timeout in tick().
            disembarkGraceObservedAtEntry_ = result_.observedRoomId;
            return;
        }
        if (offRoute) {
            if (procedureRunner_.succeededWithAutoDisembark() &&
                !disembarkGraceUsed_) {
                disembarkGraceActive_ = true;
                disembarkGraceUsed_ = true;
                disembarkGraceRemainingMs_ =
                    procedureRunner_.succeededArriveTimeoutMs();
                disembarkGraceObservedAtEntry_ = result_.observedRoomId;
                TravelDebug::log("executor",
                    QStringLiteral("disembark grace: success judged in %1 "
                                   "(want %2); holding %3 ms for the "
                                   "auto-disembark push")
                        .arg(result_.observedRoomId).arg(expected)
                        .arg(disembarkGraceRemainingMs_));
                return;
            }
            finish(TravelExecutionReason::WrongRoom,
                   QStringLiteral(
                       "the crossing ended in an off-route room"));
            return;
        }
        inProcedure_ = false;
        advanceAfterArrival(verified);
        return;
    }
    case CrossingRunStatus::Unavailable:
        finish(TravelExecutionReason::CrossingUnavailable,
               procedureRunner_.reason());
        return;
    case CrossingRunStatus::TimedOut:
        finish(TravelExecutionReason::Timeout, procedureRunner_.reason());
        return;
    case CrossingRunStatus::Failed:
        finish(TravelExecutionReason::CommandFailure,
               procedureRunner_.reason());
        return;
    }
}

void TravelExecutor::roomObserved(qint64 packRoomKey, bool identityKnown)
{
    if (!active())
        return;
    if (inProcedure_) {
        // The game re-reports the CURRENT room whenever anything in it
        // changes (a passerby arriving re-pushed the room and faked a
        // successful gate crossing, live-proven 2026-08-14). Only a
        // genuine identity TRANSITION counts as the room changing, and
        // an unknown identity never erases the last known one.
        const qint64 previousObserved = result_.observedRoomId;
        if (identityKnown)
            result_.observedRoomId = packRoomKey;
        // Seeing the step's DESTINATION identity ends any traverse in
        // progress â€” the swim is over when you're on the far bank,
        // not when every stroke has been refused (live 2026-08-14).
        if (identityKnown &&
            packRoomKey == steps_.at(result_.currentStepIndex).toRoomId)
            procedureRunner_.destinationReached();
        if (identityKnown && previousObserved >= 0 &&
            packRoomKey != previousObserved) {
            TravelDebug::log("executor",
                QStringLiteral("procedure room change %1 -> %2")
                    .arg(previousObserved).arg(packRoomKey));
            procedureRunner_.roomChanged();
            settleProcedure();
        }
        return;
    }
    result_.observedRoomId = identityKnown ? packRoomKey : -1;
    // Every observed identity joins the recent-rooms list: compound
    // steps pass through rooms that never get a step entry, and their
    // late push completions must still read as stale echoes, not
    // desyncs (rose thicket northbound, live 2026-08-15).
    if (identityKnown && !recentRoomKeys_.contains(packRoomKey)) {
        recentRoomKeys_.append(packRoomKey);
        while (recentRoomKeys_.size() > 16)
            recentRoomKeys_.removeFirst();
    }
    // Mid-burst identity observations only update the evidence; burst
    // moves are confirmed exclusively by COMPLETED room pushes
    // (roomPushConfirmed), replicating Lich's $room_count rule.
    TravelDebug::log("executor",
        QStringLiteral("room observed %1 known=%2 (cur=%3 sent=%4 "
                       "inBurst=%5 dispatchedAll=%6)")
            .arg(packRoomKey).arg(identityKnown)
            .arg(result_.currentStepIndex).arg(burstSentIndex_)
            .arg(inBurst()).arg(dispatchedAll_));
    if (inBurst())
        return;
    const qint64 expected = steps_.at(result_.currentStepIndex).toRoomId;
    if (identityKnown && packRoomKey == expected) {
        advanceAfterArrival(true);
        return;
    }
    // Mid-step observations are ambiguous evidence: legacy compound edges
    // legitimately pass through intermediate rooms the graph never modeled,
    // so off-route and synthetic-arrival judgments wait until every command
    // of the step has been dispatched.
    if (!dispatchedAll_)
        return;
    if (syntheticDestination_) {
        // A synthetic-key destination has no observable game identity; a
        // room change after the step fully dispatched is the best available
        // arrival evidence and is recorded as unverified, never as verified.
        advanceAfterArrival(false);
        return;
    }
    if (identityKnown &&
            packRoomKey != steps_.at(result_.currentStepIndex).fromRoomId) {
        // A synthetic-source step cannot judge identity at all: the live
        // rooms in such regions answer with real uids the pack never
        // recorded (Riverhaven River Road, 2026-08-15). A room change
        // after dispatch is the best available arrival evidence.
        if ((steps_.at(result_.currentStepIndex).fromRoomId &
                kSyntheticKeyFlag) != 0) {
            advanceAfterArrival(false);
            return;
        }
        // Compound steps pass through rooms the graph never modeled, and
        // their pushes lag dispatch â€” an "off-route" observation right
        // after the last command was DISPATCHED is usually just an
        // intermediate room whose successors are still in flight (the
        // rose-thicket maze, live-hit 2026-08-15). Only a single-command
        // step can be judged on one observation; compounds wait for the
        // destination or the step budget.
        if (stepCommands_.size() > 1)
            return;
        finish(TravelExecutionReason::WrongRoom,
               QStringLiteral("observed an off-route room during step %1")
                   .arg(result_.currentStepIndex));
    }
    // An unknown identity, or re-observing the step's source room, is not
    // arrival evidence; keep waiting until the step budget expires.
}

void TravelExecutor::advanceAfterArrival(bool verified)
{
    if (verified)
        ++result_.verifiedArrivals;
    else
        ++result_.unverifiedArrivals;
    ++result_.completedSteps;
    const int next = result_.currentStepIndex + 1;
    if (next >= steps_.size()) {
        result_.ok = true;
        result_.reason = TravelExecutionReason::Arrived;
        result_.currentStepIndex = -1;
        return;
    }
    enterStep(next);
}

void TravelExecutor::roomPushConfirmed(qint64 packRoomKey, bool identityKnown)
{
    if (!active() || !inBurst()) {
        TravelDebug::log("executor",
            QStringLiteral("push room=%1 known=%2 -> dropped (active=%3 "
                           "inBurst=%4 cur=%5 sent=%6)")
                .arg(packRoomKey).arg(identityKnown).arg(active())
                .arg(inBurst()).arg(result_.currentStepIndex)
                .arg(burstSentIndex_));
        return;
    }
    if (identityKnown)
        result_.observedRoomId = packRoomKey;
    const TravelRouteStep& current = steps_.at(result_.currentStepIndex);
    TravelDebug::log("executor",
        QStringLiteral("push room=%1 known=%2 cur=%3 sent=%4 expects "
                       "from=%5 to=%6")
            .arg(packRoomKey).arg(identityKnown)
            .arg(result_.currentStepIndex).arg(burstSentIndex_)
            .arg(current.fromRoomId).arg(current.toRoomId));
    // Rooms must arrive in route order; each completed push frees one
    // window slot. A known off-sequence room is a desync â€” stop so the
    // traveler re-plans from where it truly stands.
    if (identityKnown && packRoomKey != current.toRoomId &&
        packRoomKey != current.fromRoomId) {
        // Push completions can drain LATE in busy regions (the rose
        // thicket's wander text delays them, live 2026-08-15): a push
        // for a room a few steps behind is a stale echo of confirmed
        // progress, not a desync.
        if (recentRoomKeys_.contains(packRoomKey)) {
            TravelDebug::log("executor",
                QStringLiteral("-> ignored: stale push echo of a recent "
                               "room"));
            return;
        }
        // A push matching any room on the ROUTE just behind us is an
        // echo by definition — the rose-thicket wander re-pushes route
        // rooms from several steps back, beating both the ring and the
        // two-push rule (live 01:29:06).
        const int firstRecent =
            result_.currentStepIndex > 15 ? result_.currentStepIndex - 15
                                          : 0;
        for (int index = firstRecent;
             index <= result_.currentStepIndex; ++index) {
            if (steps_.at(index).fromRoomId == packRoomKey ||
                steps_.at(index).toRoomId == packRoomKey) {
                TravelDebug::log("executor",
                    QStringLiteral("-> ignored: push echoes route room "
                                   "%1 steps back")
                        .arg(result_.currentStepIndex - index));
                return;
            }
        }
        // Maze wander text pushes rooms the character never ENTERS
        // (rose thicket, instrumented 2026-08-15), so a single foreign
        // push proves nothing. A genuine desync keeps producing foreign
        // pushes; demand two in a row before stopping.
        if (!foreignPushPending_) {
            foreignPushPending_ = true;
            TravelDebug::log("executor",
                QStringLiteral("-> suspicious: foreign push %1; waiting "
                               "for a second before judging")
                    .arg(packRoomKey));
            return;
        }
        TravelDebug::log("executor",
            QStringLiteral("-> DESYNC: second foreign push, stopping"));
        finish(TravelExecutionReason::WrongRoom,
               QStringLiteral("burst desynced: observed an off-route room "
                              "during step %1")
                   .arg(result_.currentStepIndex));
        return;
    }
    if (identityKnown && packRoomKey == current.fromRoomId) {
        foreignPushPending_ = false;
        TravelDebug::log("executor",
            QStringLiteral("-> ignored: source-room re-push, no slot "
                           "freed"));
        return; // re-push of the source room is not progress
    }
    foreignPushPending_ = false;
    TravelDebug::log("executor",
        QStringLiteral("-> confirmed step %1")
            .arg(result_.currentStepIndex));
    ++result_.completedSteps;
    if (identityKnown)
        ++result_.verifiedArrivals;
    else
        ++result_.unverifiedArrivals;
    noteBurstProgress();
    const int next = result_.currentStepIndex + 1;
    if (next >= steps_.size()) {
        result_.ok = true;
        result_.reason = TravelExecutionReason::Arrived;
        result_.currentStepIndex = -1;
        return;
    }
    result_.currentStepIndex = next;
    if (!inBurst() && !stepIsBurstable(next))
        enterStep(next);
}

void TravelExecutor::reduceTypeaheadWindow()
{
    if (options_.typeaheadWindow > 1)
        --options_.typeaheadWindow;
    TravelDebug::log("executor",
        QStringLiteral("typeahead window lowered to %1")
            .arg(options_.typeaheadWindow));
}

void TravelExecutor::typeaheadRejected()
{
    if (!active() || inProcedure_ || !inBurst())
        return;
    // Only the newest send is un-acknowledged: older in-flight moves
    // made it into the queue and will still confirm by room order.
    --burstSentIndex_;
    noteBurstProgress();
    TravelDebug::log("executor",
        QStringLiteral("typeahead rejection: step %1 dropped at the "
                       "gate; re-offering (cur=%2 sent=%3)")
            .arg(burstSentIndex_).arg(result_.currentStepIndex)
            .arg(burstSentIndex_));
}

void TravelExecutor::tick(qint64 elapsedMs)
{
    if (!active() || elapsedMs <= 0)
        return;
    if (inProcedure_) {
        if (disembarkGraceActive_) {
            disembarkGraceRemainingMs_ -= elapsedMs;
            if (disembarkGraceRemainingMs_ <= 0) {
                finish(TravelExecutionReason::WrongRoom,
                       QStringLiteral("the crossing ended in an off-route "
                                      "room (no disembark followed)"));
                return;
            }
        }
        procedureRunner_.advanceTime(elapsedMs);
        settleProcedure();
        return;
    }
    if (inBurst()) {
        // Time the game told us to wait out is not a stall.
        if (roundtimePending_)
            return;
        // A tick's elapsed time reaches back to the previous tick. When
        // progress landed in between, that span belongs to the moves
        // BEFORE the progress, not to the ones just sent. Croflux
        // 2026-09-22: the game froze for 4 s, five rooms arrived in one
        // packet, five new moves went out, and the next tick charged the
        // whole 4 s to them - "stalled" 3 ms after sending.
        if (burstProgressSinceTick_) {
            burstProgressSinceTick_ = false;
            burstSinceProgressMs_ = 0;
            return;
        }
        burstSinceProgressMs_ += elapsedMs;
        if (burstSinceProgressMs_ >= options_.burstStallTimeoutMs) {
            finish(TravelExecutionReason::Timeout,
                   QStringLiteral("burst confirmations stalled at step %1")
                       .arg(result_.currentStepIndex));
        }
        return;
    }
    if (stepIsBurstable(result_.currentStepIndex))
        return;
    // The careful path, Lich's move(): wait out roundtime and stun
    // BEFORE the clock starts, so the reply budget is only ever spent
    // waiting for the game to answer. Live 2026-09-15 (Matza, rock
    // trolls): a 30s roundtime ran the 15s step budget out before the
    // move could be sent at all, and the walk re-planned from there.
    // Only applies before anything is sent — once the move is out, the
    // budget runs exactly as before.
    if (!dispatchedAll_ && commandIndex_ == 0
            && (roundtimePending_ || stunPending_)) {
        wallHeldMs_ += elapsedMs;
        if (wallHeldMs_ > options_.wallWaitTimeoutMs) {
            finish(TravelExecutionReason::Timeout,
                   QStringLiteral("step %1 waited %2 ms for roundtime/stun "
                                  "to clear and it never did")
                       .arg(result_.currentStepIndex).arg(wallHeldMs_));
        }
        return;
    }
    stepElapsedMs_ += elapsedMs;
    if (!dispatchedAll_)
        advanceCommandCursor();

    if (stepElapsedMs_ > stepBudgetMs_) {
        finish(TravelExecutionReason::Timeout,
               QStringLiteral("step %1 exceeded its %2 ms budget")
                   .arg(result_.currentStepIndex)
                   .arg(stepBudgetMs_));
    }
}

void TravelExecutor::commandFailed(const QString& diagnostic)
{
    if (!active())
        return;
    finish(TravelExecutionReason::CommandFailure, diagnostic);
}

void TravelExecutor::interrupted(const QString& diagnostic)
{
    if (!active())
        return;
    finish(TravelExecutionReason::Interrupted,
           diagnostic.isEmpty()
               ? QStringLiteral("travel was interrupted externally")
               : diagnostic);
}

void TravelExecutor::reclassifyFailure(TravelExecutionReason reason,
                                       const QString& diagnostic)
{
    if (active() || result_.ok)
        return;
    TravelDebug::log("executor",
        QStringLiteral("RECLASSIFY reason=%1 -> %2 diagnostic='%3'")
            .arg(static_cast<int>(result_.reason))
            .arg(static_cast<int>(reason)).arg(diagnostic));
    result_.reason = reason;
    result_.diagnostic = diagnostic;
}

void TravelExecutor::requestProcedureResend()
{
    if (!active() || !inProcedure_)
        return;
    procedureRunner_.requestResend();
}

void TravelExecutor::disconnected()
{
    if (!active())
        return;
    finish(TravelExecutionReason::Disconnected,
           QStringLiteral("session disconnected during travel"));
}

void TravelExecutor::cancel()
{
    if (!active())
        return;
    finish(TravelExecutionReason::Cancelled,
           QStringLiteral("travel was cancelled"));
}

void TravelExecutor::finish(TravelExecutionReason reason,
                            const QString& diagnostic)
{
    TravelDebug::log("executor",
        QStringLiteral("FINISH reason=%1 diagnostic='%2' cur=%3 sent=%4")
            .arg(static_cast<int>(reason)).arg(diagnostic)
            .arg(result_.currentStepIndex).arg(burstSentIndex_));
    result_.ok = false;
    result_.reason = reason;
    result_.diagnostic = diagnostic;
    stepCommands_.clear();
    dispatchedAll_ = true;
    inProcedure_ = false;
}

TravelExecutionResult TravelExecutor::result() const
{
    return result_;
}

} // namespace GrayEngine
