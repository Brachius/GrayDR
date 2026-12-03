#include "travelsession.h"

#include "sessionstate.h"
#include "traveldebug.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace GrayEngine {

TravelSession::TravelSession(QObject* parent) : QObject(parent) {}

void TravelSession::setGraph(const TravelGraph* graph)
{
    graph_ = graph;
}

void TravelSession::setCommandOwner(CommandResponseOwner* owner)
{
    owner_ = owner;
}

void TravelSession::setExecutionOptions(const TravelExecutionOptions& options)
{
    options_ = options;
}

void TravelSession::setResponseClassifier(
    std::function<TravelResponseMatch(const QString&)> classifier)
{
    classifier_ = std::move(classifier);
}

void TravelSession::setTravelerFactsProvider(
    std::function<QHash<QString, QString>()> provider)
{
    travelerFactsProvider_ = std::move(provider);
}

void TravelSession::setCrossingCatalog(const CrossingProcedureCatalog* catalog)
{
    executor_.setCrossingCatalog(catalog);
}

void TravelSession::drainCrossingJournal()
{
    const QStringList fresh = executor_.takeProcedureJournal();
    for (const QString& line : fresh)
        emit crossingNote(line);
}

QHash<QString, QString> TravelSession::travelerFactsFromState(
    const SessionState& state, QHash<QString, QString> configuredFacts)
{
    const SkillCollectionRecord skills = state.skillCollectionRecord();
    for (const SkillRecord& skill : skills.skills) {
        if (skill.name.isEmpty())
            continue;
        QString key = skill.name.toLower();
        key.replace(QLatin1Char(' '), QLatin1Char('_'));
        configuredFacts.insert(key, QString::number(skill.rank));
    }
    // The guild from the INFO bootstrap gates guild-only ways (the Shard
    // thief well on Sunstone Street, live 2026-09-13): a non-member
    // never plans through them, a member walks them like any street.
    const QString guild = state.characterInfo().guild.trimmed();
    if (!guild.isEmpty())
        configuredFacts.insert(QStringLiteral("guild"), guild);
    return configuredFacts;
}

// Classified game text is typed evidence, not policy. Categories that mean
// "this attempt cannot succeed as it stands" end the attempt with the
// category as the diagnostic; everything else (busy, posture, state,
// retry-flavored responses) is recorded so status() can explain slowness,
// while the step budget still decides. What to do about any of it stays
// with the script layer.
void TravelSession::onRoomPushCompleted(const QString& roomId)
{
    // The push carries its own room identity, stamped at the <nav>
    // that opened it. Room-number events queued separately can run
    // ahead of or behind the push when several rooms arrive in one
    // network chunk, so they are never used for pairing.
    bool parsed = false;
    const qint64 pushedRoomId = roomId.trimmed().toLongLong(&parsed);
    const bool identityKnown = parsed && pushedRoomId >= 0;
    if (identityKnown) {
        lastObservedRoomId_ = pushedRoomId;
        hasObservedRoom_ = true;
        inDarkSinceLastRoom_ = false;
        // A completed push is the moment the room's name and exits are in
        // (the room number alone comes earlier): the recorder reads them
        // here, travel active or not.
        if (recording_)
            recordRoom(pushedRoomId);
    }
    if (!active_) {
        TravelDebug::log("session",
            QStringLiteral("push completed (room=%1) but travel inactive")
                .arg(roomId));
        return;
    }
    TravelDebug::log("session",
        QStringLiteral("push completed room=%1 known=%2 inBurstWindow=%3")
            .arg(roomId).arg(identityKnown)
            .arg(executor_.inBurstWindow()));
    if (executor_.inBurstWindow()) {
        executor_.roomPushConfirmed(identityKnown ? pushedRoomId : -1,
                                    identityKnown);
        // Per-move narration removed (user directive 2026-08-19): go2
        // prints nothing per room — banner, ETA, and exit only. The
        // TravelDebug channel still records every confirmation.
    }
    pump();
    finishIfTerminal();
}

void TravelSession::onGameLine(const QString& rawLine, qint64 sequence)
{
    // The ".automap" recorder counts darkness answers between two rooms:
    // the room the next push reveals was reached through the dark.
    if (recording_ && classifier_) {
        const TravelResponseMatch match = classifier_(rawLine);
        if (match.matched && match.category == TravelResponseCategory::Darkness)
            ++recordDarkSteps_;
    }
    if (!active_)
        return;
    lineSequence_ = sequence;
    if (sequence > 0 && sequence <= lineFence_) {
        TravelDebug::log("session",
            QStringLiteral("pre-start line ignored (seq %1 <= fence %2): "
                           "'%3'").arg(sequence).arg(lineFence_)
                .arg(rawLine));
        return;
    }
    // The text feed arrives with display markup and HTML entities
    // (&quot;Sorry, you&apos;re not a citizen...&quot; — live-proven
    // 2026-08-14). Matchers are written against the plain text the
    // player reads, so normalize here, once, for every consumer.
    QString line = rawLine;
    static const QRegularExpression displayTags(
        QStringLiteral("<[^>]*>"));
    line.remove(displayTags);
    line.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    line.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    line.replace(QStringLiteral("&#39;"), QStringLiteral("'"));
    line.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    line.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    line.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    if (executor_.inProcedureStep())
        TravelDebug::log("session",
            QStringLiteral("line to crossing: '%1'").arg(line));
    // Lich's self-calibration: the game's own allowance is authority.
    // The refused command was dropped at the gate (never queued), so
    // rewind the send cursor: the window check paces the re-send —
    // pump() re-offers the move once confirmations free a slot under
    // the lowered allowance. Without the rewind the walker believed
    // the character was one room ahead of reality and the next
    // direction drew "You can't go there" (live 2026-08-16, Braxa).
    if (executor_.inBurstWindow() &&
        line.startsWith(QStringLiteral("Sorry, you may only type ahead"))) {
        TravelDebug::log("session",
            QStringLiteral("typeahead rebuff line: '%1'").arg(line));
        executor_.typeaheadRejected();
        executor_.reduceTypeaheadWindow();
        emit crossingNote(
            QStringLiteral("the game dropped that move; walking window "
                           "lowered, sending it again"));
        pump();
        return;
    }
    if (executor_.inProcedureStep()) {
        // Procedure steps read their own texts and OWN their outcomes —
        // a crossing may legitimately expect a line the global catalog
        // calls a failure (the cragstone wall waits for "I could not
        // find what you were referring to." as its cue to turn the
        // crank; live-hit 2026-08-14). Only the condition complaints
        // (engaged, sit, knockdown, item at feet...) recover here; the
        // runner re-sends its own last command afterwards.
        if (classifier_) {
            const TravelResponseMatch match = classifier_(line);
            if (match.matched) {
                switch (match.category) {
                case TravelResponseCategory::Engaged:
                case TravelResponseCategory::StandRequired:
                case TravelResponseCategory::Knockdown:
                case TravelResponseCategory::ItemAtFeet:
                case TravelResponseCategory::Visibility:
                case TravelResponseCategory::Asleep:
                case TravelResponseCategory::HandsFull:
                // The retreat outcomes MUST classify here too: Engaged
                // starts the retreat loop during a crossing, and only
                // RetreatComplete can end it. Dropping them made the
                // loop's exit unreachable — retreat re-sent at prompt
                // speed for six hours (Alaint, mistwood-lost-path,
                // live 2026-08-29).
                case TravelResponseCategory::RetreatProgress:
                case TravelResponseCategory::RetreatComplete:
                    lastResponse_ = match;
                    applyRecovery(match, line);
                    break;
                default:
                    break;
                }
            }
        }
        executor_.lineReceived(line);
        drainCrossingJournal();
        pump();
        finishIfTerminal();
        return;
    }
    if (!classifier_)
        return;
    const TravelResponseMatch match = classifier_(line);
    if (!match.matched)
        return;
    TravelDebug::log("session",
        QStringLiteral("classified line '%1' -> category %2")
            .arg(line).arg(static_cast<int>(match.category)));
    lastResponse_ = match;
    applyRecovery(match, line);
}

// The Lich move() repertoire, executed natively (decided with the user
// 2026-08-14): fix-and-retry conditions perform their remedy and re-send
// the move; timed conditions wait and re-send; permanent refusals fail
// the step so the edge gets benched and the next plan routes around;
// a stow-feet failure stops DEAD (never abandon the user's property).
// Darkness is deliberately NOT terminal: live evidence (2026-08-13)
// shows the game can perform a move while withholding the room display.
void TravelSession::applyRecovery(const TravelResponseMatch& match,
                                  const QString& line)
{
    if (!executor_.active())
        return;
    // A pitch-dark arrival answers the move as SUCCESS with the display
    // withheld: dark rooms send no <nav>, so no completed push can ever
    // confirm the move (Braxa, Wicked Burrow Mine 55010 "go passage",
    // live 2026-08-25 — every retry bounced her through the passage and
    // falsely benched the far side's edge). Lich's move() returns true
    // on this exact line (global_defs.rb, "You will need a light
    // source..."), so count the oldest unconfirmed move as
    // arrived-unverified and keep the pipeline flowing; the next lit
    // room's push and the step budget still judge the route.
    if (match.category == TravelResponseCategory::Darkness &&
        !executor_.inProcedureStep()) {
        // The line must have arrived AFTER the move it would confirm went
        // out. Braxa, Li Surmi Gelv (live 2026-10-03): "go hole" drew the
        // pitch-dark flash and the lit room 55111 in one packet; the room
        // was handled first, the final "northeast" went out, and the dark
        // line then confirmed it - arrival claimed at 55114 from 55111.
        const int target = executor_.result().currentStepIndex;
        if (lineSequence_ > 0 && moveSubmitSequence_.contains(target) &&
            lineSequence_ <= moveSubmitSequence_.value(target)) {
            TravelDebug::log("session",
                QStringLiteral("darkness line %1 arrived before step %2's "
                               "move went out (at %3); not its answer")
                    .arg(lineSequence_).arg(target)
                    .arg(moveSubmitSequence_.value(target)));
            return;
        }
        inDarkSinceLastRoom_ = true;
        if (executor_.inBurstWindow()) {
            executor_.roomPushConfirmed(-1, false);
        } else if (pendingTransactionId_ != 0 && owner_ != nullptr &&
                   !owner_->responseTransactionDispatched(
                       pendingTransactionId_)) {
            // A command still waiting to go out cannot have been answered:
            // this line belongs to an EARLIER move, and cancelling now would
            // delete the queued command unsent. Alaint, Arthelun lava tube
            // (live 2026-09-30): a spell-timer prompt settled "go tube"
            // early, both dark answers then landed in one packet, and the
            // second cancelled the still-queued "southwest" - the game got
            // "go tube; west; go tube" and the walk failed in the dark.
            TravelDebug::log("session",
                QStringLiteral("darkness line kept for an earlier move; "
                               "'%1' has not been sent yet")
                    .arg(lastStepCommand_));
            return;
        } else if (pendingTransactionId_ != 0 && owner_ != nullptr) {
            owner_->cancelResponseTransaction(pendingTransactionId_);
            pendingTransactionId_ = 0;
            if (executor_.result().currentStepIndex ==
                    pendingTransactionStep_)
                executor_.commandDispatched();
        }
        pump();
        finishIfTerminal();
        return;
    }
    // Mid-burst complaints are mostly not attributable to one specific
    // in-flight move; the burst stalls, times out, and the retry re-plans
    // (the retry's first move runs solo and recovers cleanly). The one
    // attributable case is "...wait N seconds": commands process in
    // order, so it rebuffed the OLDEST unconfirmed move. Rewind the
    // burst cursor; the roundtime gate re-sends the move when the
    // roundtime clears (terrain roundtime rooms — mud, lava fields —
    // live-hit 2026-08-14 on North Road; stalling out there burned a
    // full timeout + replan per room and ate the script's retry cap).
    // While the engaged recovery runs under the window (below), its own
    // replies - retreat progress/escape, a stand - belong to the solo
    // retreat loop; the window's stale-line guards stay for the rest.
    const bool retreatReplyDuringWindowRecovery =
        engagementRecoveryActive_ &&
        (match.category == TravelResponseCategory::RetreatProgress ||
         match.category == TravelResponseCategory::RetreatComplete ||
         match.category == TravelResponseCategory::StandRequired ||
         match.category == TravelResponseCategory::Knockdown);
    if (executor_.inBurstWindow() && !executor_.inProcedureStep() &&
        !retreatReplyDuringWindowRecovery) {
        // A hard rejection ("You can't go there.") belongs to the OLDEST
        // unconfirmed move — commands answer in order. Fail it now so
        // the edge benches and the replan starts immediately, instead of
        // paying the stall watchdog first (live 01:32, gorge road).
        // EXCEPT while draining after a rebuff: the rewind re-sends
        // steps whose original sends are still queued server-side, so
        // rejections during the drain answer STALE duplicates, not the
        // current step (live 03:0x, Archer's Ford — a duplicate
        // southeast drew "You can't go there" after the real move had
        // already succeeded, benching a good edge).
        if (match.category == TravelResponseCategory::HardFailure ||
            match.category == TravelResponseCategory::ConditionalBlock ||
            match.category == TravelResponseCategory::GuardedEntrance) {
            // A recovery cancelled the whole window (state wait, item at
            // feet): rejections still arriving answer those cancelled
            // sends, never the rewound step. Live 2026-09-09 (Alaint):
            // "north, north, up, up, up" drew two "still recovering" and
            // three "You can't go there"; the ups were refused only
            // because the norths never happened.
            if (recoveryCycleActive_) {
                TravelDebug::log("session",
                    QStringLiteral("stale burst rejection ignored during "
                                   "recovery: '%1'").arg(line));
                return;
            }
            if (burstDrainHold_) {
                TravelDebug::log("session",
                    QStringLiteral("stale burst rejection ignored during "
                                   "drain: '%1'").arg(line));
                return;
            }
            // The rejection is authoritative but its ATTRIBUTION is not:
            // room pushes for earlier in-flight moves may still be
            // queued behind this line, so failing now blames (and
            // benches) whatever step happens to be unconfirmed yet
            // (live 03:30, Mistwood — two confirms and the rejection
            // landed in one packet; a good edge got benched). Hold the
            // burst, let the in-flight transactions settle so the
            // pushes advance the cursor, then fail the true step.
            if (!burstTransactionIds_.isEmpty()) {
                burstDrainHold_ = true;
                pendingBurstFailure_ = QString::fromLatin1(
                    travelResponseCategoryName(match.category));
                TravelDebug::log("session",
                    QStringLiteral("burst rejection held for drain: '%1'")
                        .arg(line));
                return;
            }
            executor_.commandFailed(QString::fromLatin1(
                travelResponseCategoryName(match.category)));
            finishIfTerminal();
            return;
        }
        // "You notice X at your feet, and do not wish to leave it
        // behind": the game REFUSES the oldest unconfirmed move and every
        // later queued move alike (nothing walks until the item is
        // stowed), so the in-flight window is dead — cancel it instead
        // of draining it (drained refusals would only settle by timeout).
        // Rewind, stow, and let pump() re-offer the rewound step. Live
        // 2026-09-01 (Brachius, walk after a reconnect with a thrown club
        // at his feet): the refusal on move two sat unhandled for the
        // whole stall timeout, then a re-plan's solo first move handled
        // it — Lich's go2 handles it on the spot at any move.
        if (match.category == TravelResponseCategory::ItemAtFeet) {
            // The later queued moves draw the same refusal while the
            // stow is still in flight; those belong to this recovery.
            if (recoveryCycleActive_)
                return;
            if (++stowFeetAttemptsThisStep_ > 1) {
                executor_.interrupted(QStringLiteral(
                    "could not stow the item at your feet; refusing to "
                    "leave it behind"));
                finishIfTerminal();
                return;
            }
            executor_.burstRebuffed();
            const QSet<qint64> refused = burstTransactionIds_;
            burstTransactionIds_.clear();
            burstDrainHold_ = false;
            if (owner_ != nullptr) {
                for (qint64 burstId : refused)
                    owner_->cancelResponseTransaction(burstId);
            }
            TravelDebug::log("session",
                QStringLiteral("item at feet mid-burst: cancelled %1 "
                               "refused sends; stowing before re-send")
                    .arg(refused.size()));
            queueRecovery({QStringLiteral("stow feet")}, 1000);
            return;
        }
        // "You're still recovering from your recent cast" (and the other
        // state waits): the game refuses the oldest unconfirmed move AND
        // every later queued move, so the window is dead — cancel it,
        // rewind, wait, and let pump() re-offer the rewound step. Before
        // this the burst sat out the stall timeout and only a re-plan's
        // solo first move walked (live 2026-09-09, Alaint, every walk
        // home from Noladet Ala right after a hunt).
        if (match.category == TravelResponseCategory::StateWait) {
            if (recoveryCycleActive_)
                return;
            executor_.burstRebuffed();
            const QSet<qint64> refused = burstTransactionIds_;
            burstTransactionIds_.clear();
            burstDrainHold_ = false;
            if (owner_ != nullptr) {
                for (qint64 burstId : refused)
                    owner_->cancelResponseTransaction(burstId);
            }
            TravelDebug::log("session",
                QStringLiteral("state wait mid-burst: cancelled %1 refused "
                               "sends; waiting before re-send")
                    .arg(refused.size()));
            queueRecovery({}, 2000);
            return;
        }
        // "You are engaged to X at melee range!": the game refuses the
        // oldest unconfirmed move AND every later queued move (nothing
        // walks until the retreat), so the window is dead - cancel it,
        // rewind, and run the same retreat loop a solo move gets; the
        // resend sentinel re-offers the rewound step. Before this the
        // engaged line was left to the stall watchdog and a re-plan, so
        // every character paid a timeout at both ends of the 30 s
        // winding path (Draegoth, rock trolls; Ratti, Prairie jackals,
        // 2026-09-22), and the stalled burst BENCHED a good edge.
        if (match.category == TravelResponseCategory::Engaged) {
            if (recoveryCycleActive_)
                return;
            executor_.burstRebuffed();
            const QSet<qint64> refused = burstTransactionIds_;
            burstTransactionIds_.clear();
            burstDrainHold_ = false;
            if (owner_ != nullptr) {
                for (qint64 burstId : refused)
                    owner_->cancelResponseTransaction(burstId);
            }
            TravelDebug::log("session",
                QStringLiteral("engaged mid-burst: cancelled %1 refused "
                               "sends; retreating before re-send")
                    .arg(refused.size()));
            engagementRecoveryActive_ = true;
            engagementEscaped_ = false;
            engagementStandRequired_ = false;
            engagementRetreatAttempts_ = 1;  // the retreat queued below
            queueRecovery({QStringLiteral("retreat")}, 0, false);
            return;
        }
        if (match.category == TravelResponseCategory::BusyWait) {
            executor_.burstRebuffed();
            // The rewound steps' ORIGINAL sends may still be queued
            // server-side (the wait rebuffed exactly one command; later
            // ones answer on their own). Re-sending before those answers
            // land duplicates moves. Hold all burst sends until every
            // in-flight transaction settles.
            if (!burstTransactionIds_.isEmpty())
                burstDrainHold_ = true;
        }
        return;
    }
    resetRecoveryCountersIfNewStep();
    switch (match.category) {
    case TravelResponseCategory::HardFailure:
    case TravelResponseCategory::ConditionalBlock:
    case TravelResponseCategory::GuardedEntrance:
    case TravelResponseCategory::StandBlocked:
    case TravelResponseCategory::InjuredClimb:
        executor_.commandFailed(QString::fromLatin1(
            travelResponseCategoryName(match.category)));
        finishIfTerminal();
        return;
    case TravelResponseCategory::RetreatProgress:
        // The active retreat command made progress but did not leave combat.
        // Its transaction completion sends the next retreat.
        return;
    case TravelResponseCategory::RetreatComplete:
        if (engagementRecoveryActive_)
            engagementEscaped_ = true;
        return;
    case TravelResponseCategory::StandRequired:
        if (engagementRecoveryActive_) {
            engagementStandRequired_ = true;
            return;
        }
    case TravelResponseCategory::Knockdown:
        queueRecovery({QStringLiteral("stand")}, 500);
        return;
    case TravelResponseCategory::Engaged:
        if (recoveryCycleActive_)
            return;
        engagementRecoveryActive_ = true;
        engagementEscaped_ = false;
        engagementStandRequired_ = false;
        engagementRetreatAttempts_ = 1;  // the retreat queued below
        queueRecovery({QStringLiteral("retreat")}, 0, false);
        return;
    case TravelResponseCategory::Visibility:
        queueRecovery({QStringLiteral("unhide")}, 0);
        return;
    case TravelResponseCategory::Asleep:
        queueRecovery({QStringLiteral("wake")}, 0);
        return;
    case TravelResponseCategory::HandsFull:
        // v1: stow both hands; refilling them needs the future gear
        // system (Lich's fill_hands), noted in the review.
        queueRecovery({QStringLiteral("stow right"),
                       QStringLiteral("stow left")}, 500);
        return;
    case TravelResponseCategory::ItemAtFeet:
        // The user's hard rule: never leave the room with something at
        // your feet. One stow attempt; a second complaint means the stow
        // failed, so the walk stops dead rather than abandoning it.
        if (++stowFeetAttemptsThisStep_ > 1) {
            executor_.interrupted(QStringLiteral(
                "could not stow the item at your feet; refusing to "
                "leave it behind"));
            finishIfTerminal();
            return;
        }
        queueRecovery({QStringLiteral("stow feet")}, 1000);
        return;
    case TravelResponseCategory::ClosedEntrance: {
        // Lich's tried_open rule: open it once; a second closed
        // complaint fails the step so the planner routes around.
        if (triedOpenThisStep_ || lastStepCommand_.isEmpty()) {
            executor_.commandFailed(
                QStringLiteral("closed_entrance"));
            finishIfTerminal();
            return;
        }
        triedOpenThisStep_ = true;
        QString openCommand = lastStepCommand_;
        static const QRegularExpression goVerb(
            QStringLiteral("^(go|climb)\\b"));
        openCommand.replace(goVerb, QStringLiteral("open"));
        queueRecovery({openCommand}, 500);
        return;
    }
    case TravelResponseCategory::BusyWait: {
        // "...wait N seconds." — stable game grammar; wait it out and
        // re-send.
        static const QRegularExpression waitNumber(
            QStringLiteral("([0-9]+) sec"));
        const QRegularExpressionMatch numberMatch = waitNumber.match(line);
        const qint64 waitMs =
            numberMatch.hasMatch()
                ? numberMatch.captured(1).toLongLong() * 1000
                : 1000;
        queueRecovery({}, waitMs > 0 ? waitMs : 1000);
        return;
    }
    case TravelResponseCategory::Typeahead:
    case TravelResponseCategory::TraversalRetry:
    case TravelResponseCategory::FrozenWorld:
        queueRecovery({}, 1000);
        return;
    case TravelResponseCategory::StateWait:
        // Stunned/webbed/paralyzed: patient retries within the step
        // budget; budget expiry re-plans, which is safe.
        queueRecovery({}, 2000);
        return;
    case TravelResponseCategory::ClimbRetry:
        queueRecovery({QStringLiteral("stand")}, 1000);
        return;
    case TravelResponseCategory::SwimRetry:
        queueRecovery({}, 500);
        return;
    case TravelResponseCategory::VerbCorrection: {
        if (lastStepCommand_.isEmpty())
            return;
        static const QRegularExpression goWord(QStringLiteral("^go\\b"));
        lastStepCommand_.replace(goWord, QStringLiteral("climb"));
        queueRecovery({}, 0);
        return;
    }
    case TravelResponseCategory::VerbCorrectionGo: {
        if (lastStepCommand_.isEmpty())
            return;
        static const QRegularExpression climbWord(
            QStringLiteral("^climb\\b"));
        lastStepCommand_.replace(climbWord, QStringLiteral("go"));
        queueRecovery({}, 0);
        return;
    }
    case TravelResponseCategory::Darkness:
    case TravelResponseCategory::PerformanceBlock:
    default:
        return;
    }
}

void TravelSession::resetRecoveryCountersIfNewStep()
{
    const int step = executor_.result().currentStepIndex;
    if (step == recoveryStep_)
        return;
    recoveryStep_ = step;
    recoveryAttemptsThisStep_ = 0;
    stowFeetAttemptsThisStep_ = 0;
    triedOpenThisStep_ = false;
}

void TravelSession::queueRecovery(const QStringList& commands,
                                  qint64 resendDelayMs,
                                  bool bounded)
{
    // A late reply from the interrupted movement can arrive after its first
    // recovery command was queued. It belongs to the recovery already in
    // progress; starting another batch here is what formerly left stale
    // retreats and movement retries executing after a route re-plan.
    if (recoveryCycleActive_) {
        TravelDebug::log("session",
            QStringLiteral("recovery already active; duplicate condition "
                           "ignored"));
        return;
    }
    if (bounded && ++recoveryAttemptsThisStep_ > 5) {
        TravelDebug::log("session",
            QStringLiteral("recovery cap reached at step %1; failing the "
                           "step").arg(recoveryStep_));
        executor_.commandFailed(
            QStringLiteral("recovery kept failing"));
        finishIfTerminal();
        return;
    }
    recoveryCycleActive_ = true;
    // The dispatcher serializes behind the step's open transaction
    // (live-proven 2026-08-14: the retreats sat queued while the doomed
    // move's transaction ran out its clock). Release it so the recovery
    // commands actually reach the game; the re-send opens a fresh,
    // properly tracked step transaction.
    if (pendingTransactionId_ != 0 && owner_ != nullptr) {
        owner_->cancelResponseTransaction(pendingTransactionId_);
        pendingTransactionId_ = 0;
    }
    for (const QString& command : commands) {
        RecoveryAction action;
        action.command = command;
        recoveryQueue_.append(action);
    }
    RecoveryAction resend;  // empty command = re-send the move
    resend.delayMs = resendDelayMs;
    recoveryQueue_.append(resend);
    TravelDebug::log("session",
        QStringLiteral("recovery queued: [%1] then re-send after %2 ms")
            .arg(commands.join(QStringLiteral(", "))).arg(resendDelayMs));
    emit crossingNote(commands.isEmpty()
        ? QStringLiteral("waiting, then trying that move again")
        : QStringLiteral("recovering: %1")
              .arg(commands.join(QStringLiteral(", "))));
    processRecoveryQueue(0);
}

void TravelSession::processRecoveryQueue(qint64 elapsedMs)
{
    while (!recoveryQueue_.isEmpty()) {
        RecoveryAction& head = recoveryQueue_.first();
        if (head.delayMs > 0) {
            head.delayMs -= elapsedMs;
            if (head.delayMs > 0)
                return;  // still waiting; tick will bring more time
        }
        if (!head.command.isEmpty()) {
            const RecoveryAction action = recoveryQueue_.takeFirst();
            elapsedMs = 0;
            const qint64 transactionId = submitReflex(action.command);
            if (transactionId <= 0) {
                recoveryCycleActive_ = false;
                recoveryQueue_.clear();
                executor_.commandFailed(QStringLiteral(
                    "recovery command submission was refused"));
                finishIfTerminal();
                return;
            }
            recoveryTransactionIds_.insert(transactionId);
            recoveryCommands_.insert(transactionId, action.command);
            return;
        }
        // Keep the resend sentinel at the head until the response-driven
        // recovery sequence has explicitly finished. The movement retry must
        // never enter the dispatcher while a retreat is unresolved.
        if (!recoveryTransactionIds_.isEmpty())
            return;
        recoveryQueue_.takeFirst();
        elapsedMs = 0;
        recoveryCycleActive_ = false;
        engagementRecoveryActive_ = false;
        engagementEscaped_ = false;
        engagementStandRequired_ = false;
        // Sentinel: re-send the interrupted move as a fresh, tracked
        // step transaction so room completion keeps its bookkeeping.
        if (executor_.inProcedureStep()) {
            executor_.requestProcedureResend();
            drainCrossingJournal();
            pump();
        } else if (executor_.inBurstWindow()) {
            // The rewound burst cursor already points at the refused
            // move; pump() re-offers it as a fresh window send.
            // lastStepCommand_ is the walk's last SOLO command here and
            // must not be re-sent.
            TravelDebug::log("session",
                QStringLiteral("re-offering burst step %1 after recovery")
                    .arg(executor_.result().currentStepIndex));
            pump();
        } else if (!lastStepCommand_.isEmpty() && owner_ != nullptr) {
            executor_.stepRetried();
            ResponseTransactionOptions options;
            options.timeoutMs = static_cast<int>(options_.stepTimeoutMs);
            options.dispatchTimeoutMs =
                static_cast<int>(options_.stepTimeoutMs);
            options.completeOnRoom = true;
            options.callerOwnsRebuff = true;
            QString error;
            const qint64 transactionId = owner_->submitCommandResponse(
                lastStepCommand_, {}, options, &error,
                CommandSource::Script);
            if (transactionId > 0) {
                pendingTransactionId_ = transactionId;
                pendingTransactionStep_ =
                    executor_.result().currentStepIndex;
                if (arrivalSequenceProvider_)
                    moveSubmitSequence_.insert(pendingTransactionStep_,
                                               arrivalSequenceProvider_());
            } else {
                executor_.commandFailed(error.isEmpty()
                    ? QStringLiteral("movement retry submission was refused")
                    : error);
                finishIfTerminal();
                return;
            }
            TravelDebug::log("session",
                QStringLiteral("re-sent step command '%1' after recovery "
                               "txn=%2")
                    .arg(lastStepCommand_).arg(transactionId));
        }
    }
}

qint64 TravelSession::submitReflex(const QString& command)
{
    if (owner_ == nullptr)
        return 0;
    ResponseTransactionOptions options;
    options.timeoutMs = 10000;
    options.dispatchTimeoutMs = 10000;
    options.completeOnPrompt = true;
    QString error;
    const qint64 transactionId = owner_->submitCommandResponse(
        command, {}, options, &error, CommandSource::Script);
    if (transactionId > 0)
        reflexTransactionIds_.insert(transactionId);
    TravelDebug::log("session",
        QStringLiteral("reflex submit '%1' txn=%2").arg(command)
            .arg(transactionId));
    return transactionId;
}

void TravelSession::setSessionState(const SessionState* state)
{
    sessionState_ = state;
}

void TravelSession::setMapIssuesPath(const QString& path)
{
    mapIssuesPath_ = path;
}

void TravelSession::setMapLearnedPath(const QString& path)
{
    mapLearnedPath_ = path;
}

// ---------------------------------------------------------------- .automap

void TravelSession::setMapAutomapPath(const QString& path)
{
    mapAutomapPath_ = path;
}

void TravelSession::setCharacterName(const QString& name)
{
    characterName_ = name;
}

void TravelSession::appendAutomapRecord(const QJsonObject& record)
{
    if (mapAutomapPath_.isEmpty())
        return;
    QJsonObject stamped = record;
    stamped.insert(QStringLiteral("ts"),
                   QDateTime::currentDateTime().toString(Qt::ISODate));
    if (!characterName_.isEmpty())
        stamped.insert(QStringLiteral("character"), characterName_);
    QFile file(mapAutomapPath_);
    QDir().mkpath(QFileInfo(mapAutomapPath_).path());
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(QJsonDocument(stamped).toJson(QJsonDocument::Compact));
        file.write("\n");
    }
}

QString TravelSession::automap(const QString& word)
{
    const QString verb = word.trimmed().toLower();
    if (verb == QStringLiteral("status")) {
        if (!recording_)
            return QStringLiteral("automap is off. Type .automap to start recording "
                                  "your moves.");
        return QStringLiteral("automap is recording: %1 move(s) so far, %2 through "
                              "the dark; %3 command(s) waiting since the last room. "
                              "Type .automap stop when done.")
            .arg(recordMoves_).arg(recordDarkRooms_).arg(recordCommands_.size());
    }
    if (verb == QStringLiteral("stop")) {
        if (!recording_)
            return QStringLiteral("automap was not recording.");
        recording_ = false;
        QJsonObject record;
        record.insert(QStringLiteral("kind"), QStringLiteral("stop"));
        record.insert(QStringLiteral("moves"), recordMoves_);
        record.insert(QStringLiteral("dark_rooms"), recordDarkRooms_);
        appendAutomapRecord(record);
        const QString summary = QStringLiteral(
            "automap stopped: %1 move(s) recorded, %2 through the dark. Open the "
            "Data Editor, Map tab, Walks, to put them on the map.")
            .arg(recordMoves_).arg(recordDarkRooms_);
        recordCommands_.clear();
        recordDarkSteps_ = 0;
        return summary;
    }
    if (verb.isEmpty() || verb == QStringLiteral("start")) {
        if (mapAutomapPath_.isEmpty())
            return QStringLiteral("automap cannot record here: this session has no "
                                  "map-automap file.");
        if (recording_)
            return QStringLiteral("automap is already recording. Type .automap "
                                  "status or .automap stop.");
        recording_ = true;
        recordMoves_ = 0;
        recordDarkRooms_ = 0;
        recordDarkSteps_ = 0;
        recordCommands_.clear();
        recordLastRoom_ = lastObservedRoomId_;
        QJsonObject record;
        record.insert(QStringLiteral("kind"), QStringLiteral("start"));
        record.insert(QStringLiteral("room"), static_cast<double>(recordLastRoom_));
        if (sessionState_) {
            record.insert(QStringLiteral("title"), sessionState_->roomTitle());
            record.insert(QStringLiteral("exits"),
                          QJsonArray::fromStringList(sessionState_->roomExitDirections()));
        }
        appendAutomapRecord(record);
        return QStringLiteral("automap is recording from room %1. Walk the area by "
                              "hand, one exit at a time, light kept off. In a dark "
                              "room: light up, L, light off, next exit. Type "
                              ".automap stop when done.")
            .arg(recordLastRoom_ > 0 ? QString::number(recordLastRoom_)
                                     : QStringLiteral("(unknown)"));
    }
    return QStringLiteral("automap: say start, stop or status.");
}

void TravelSession::onCommandDispatched(const QString& text, int source)
{
    if (!recording_)
        return;
    const QString command = text.trimmed();
    if (command.isEmpty() || command.startsWith(QLatin1Char('.')))
        return;   // a script command (".automap stop") is not a move
    recordCommands_ << command;
    Q_UNUSED(source);
}

void TravelSession::recordRoom(qint64 roomId)
{
    if (roomId <= 0 || roomId == recordLastRoom_)
        return;
    QJsonObject record;
    record.insert(QStringLiteral("kind"), QStringLiteral("move"));
    record.insert(QStringLiteral("from"), static_cast<double>(recordLastRoom_));
    record.insert(QStringLiteral("to"), static_cast<double>(roomId));
    record.insert(QStringLiteral("commands"), QJsonArray::fromStringList(recordCommands_));
    record.insert(QStringLiteral("dark_steps"), recordDarkSteps_);
    if (sessionState_) {
        record.insert(QStringLiteral("title"), sessionState_->roomTitle());
        record.insert(QStringLiteral("exits"),
                      QJsonArray::fromStringList(sessionState_->roomExitDirections()));
    }
    appendAutomapRecord(record);
    ++recordMoves_;
    if (recordDarkSteps_ > 0)
        ++recordDarkRooms_;
    recordLastRoom_ = roomId;
    recordCommands_.clear();
    recordDarkSteps_ = 0;
}

bool TravelSession::active() const
{
    return active_;
}

qint64 TravelSession::observedRoomId() const
{
    // Idle callers (notably dr.travel.search without an explicit `from`)
    // need the same authority as a new trip.  The attempt cursor is useful
    // while travel is active, but after an unrelated room transition it must
    // not become a second source of current-room truth.
    if (!active_ && sessionState_ != nullptr) {
        bool ok = false;
        const qint64 roomId = sessionState_->roomNumber().toLongLong(&ok);
        return ok ? roomId : -1;
    }
    return hasObservedRoom_ ? lastObservedRoomId_ : -1;
}

TravelSessionStatus TravelSession::status() const
{
    TravelSessionStatus value;
    value.active = active_;
    value.execution = executor_.result();
    value.pendingTransactionId = pendingTransactionId_;
    value.destinationRoomId = destinationRoomId_;
    value.lastResponse = lastResponse_;
    return value;
}

TravelStartResult TravelSession::startToRoom(qint64 destinationRoomId)
{
    TravelStartResult result;
    if (graph_ == nullptr || owner_ == nullptr) {
        result.reason = TravelStartReason::Unavailable;
        return result;
    }
    result.resolution = graph_->resolveRoom(destinationRoomId);
    return beginResolved(result.resolution);
}

TravelStartResult TravelSession::startToTag(const QString& tag)
{
    TravelStartResult result;
    if (graph_ == nullptr || owner_ == nullptr) {
        result.reason = TravelStartReason::Unavailable;
        return result;
    }
    result.resolution = graph_->resolveTag(tag);
    return beginResolved(result.resolution);
}

TravelStartResult TravelSession::beginResolved(
    const TravelDestinationResult& resolution)
{
    TravelStartResult result;
    result.resolution = resolution;
    if (active_) {
        result.reason = TravelStartReason::Busy;
        return result;
    }
    if (!resolution.resolved) {
        result.reason = resolution.reason == TravelDestinationReason::AmbiguousTag
            ? TravelStartReason::AmbiguousDestination
            : TravelStartReason::Unresolved;
        return result;
    }
    synchronizeObservedRoomFromState();
    if (!hasObservedRoom_) {
        result.reason = TravelStartReason::UnknownLocation;
        result.diagnostic = QStringLiteral(
            "no room identity has been observed yet");
        return result;
    }
    // Dark rooms send no room number, so the last one seen is where the
    // character WAS. Planning from it walks blind commands into the wrong
    // room (Alaint, lava tube, 2026-09-30: sixteen "go tube" from inside
    // the tube). Stop until a lit room identifies itself.
    if (inDarkSinceLastRoom_) {
        result.reason = TravelStartReason::UnknownLocation;
        result.diagnostic = QStringLiteral(
            "lost in the dark: no lit room has been seen since room %1; "
            "walk to a lit room by hand").arg(lastObservedRoomId_);
        TravelDebug::log("session",
            QStringLiteral("start refused: %1").arg(result.diagnostic));
        return result;
    }
    // Pre-flight from structured state (go2's own shape, upgraded: it
    // waits on what it knows before moving blindly). Dead is refused
    // outright — never command a ghost. Posture is FIXED, not refused:
    // the stand goes out ahead of the first move, which always runs
    // solo, so the game processes them in order.
    if (sessionState_ != nullptr &&
        sessionState_->status(QStringLiteral("IconDEAD")) ==
            QStringLiteral("y")) {
        result.reason = TravelStartReason::Dead;
        result.diagnostic = QStringLiteral("the character is dead");
        return result;
    }
    QHash<QString, QString> travelerFacts;
    if (travelerFactsProvider_)
        travelerFacts = travelerFactsProvider_();
    QSet<QPair<qint64, qint64>> avoided = refusedCrossings_;
    // A guard refusal steers only the reroute that starts in the guard's
    // room; used or not, it is gone after this start.
    if (guardDetourPending_ &&
        guardDetourEdge_.first == lastObservedRoomId_)
        avoided.insert(guardDetourEdge_);
    guardDetourPending_ = false;
    result.route = graph_->planRoute(lastObservedRoomId_, resolution.roomId,
                                     {}, &travelerFacts, &avoided);
    // Last resort: if the benches themselves severed the goal, retry
    // ignoring them. Some crossings are the ONLY link between regions
    // (Seord Kerwaith is the single land bridge from the whole south to
    // Shard, and its exits genuinely shift — live 2026-08-15); a risky
    // way beats stranding the character. The benched edge may fail
    // again, but each failure costs one replan, not the trip.
    if (!result.route.ok &&
        result.route.reason != TravelRouteReason::UnknownStartRoom &&
        !avoided.isEmpty()) {
        TravelRouteResult unbenched = graph_->planRoute(
            lastObservedRoomId_, resolution.roomId, {}, &travelerFacts,
            nullptr);
        if (unbenched.ok) {
            TravelDebug::log("session",
                QStringLiteral("last resort: benches severed the goal; "
                               "retrying the benched way (%1 benched)")
                    .arg(avoided.size()));
            emit crossingNote(QStringLiteral(
                "the only way through is one that failed before; "
                "trying it again"));
            result.route = unbenched;
        }
    }
    if (result.route.reason == TravelRouteReason::AlreadyAtDestination) {
        result.reason = TravelStartReason::AlreadyThere;
        return result;
    }
    if (!result.route.ok) {
        result.reason = result.route.reason == TravelRouteReason::UnknownStartRoom
            ? TravelStartReason::UnknownLocation
            : TravelStartReason::NoRoute;
        QStringList benched;
        for (const auto& edge : avoided)
            benched << QStringLiteral("%1->%2").arg(edge.first).arg(edge.second);
        TravelDebug::log("session",
            QStringLiteral("plan failed: %1 -> %2 reason=%3 benched=[%4] "
                           "facts=%5 athletics=%6")
                .arg(lastObservedRoomId_).arg(resolution.roomId)
                .arg(static_cast<int>(result.route.reason))
                .arg(benched.join(QStringLiteral(", ")))
                .arg(travelerFacts.size())
                .arg(travelerFacts.value(QStringLiteral("athletics"),
                                         QStringLiteral("-"))));
        return result;
    }
    TravelDebug::log("session",
        QStringLiteral("planned: %1 -> %2 steps=%3 cost=%4 facts=%5 "
                       "athletics=%6")
            .arg(lastObservedRoomId_).arg(resolution.roomId)
            .arg(result.route.steps.size())
            .arg(result.route.totalCostMs)
            .arg(travelerFacts.size())
            .arg(travelerFacts.value(QStringLiteral("athletics"),
                                     QStringLiteral("-"))));
    TravelExecutionOptions executionOptions = options_;
    executionOptions.travelerFacts = travelerFacts;
    // The game's typeahead=N means N commands queued BEYOND the one being
    // processed. The executor stores a total in-flight window, hence +1.
    // Absent/invalid (or an explicit zero) remains 1 = careful walking.
    bool windowParsed = false;
    const int window =
        travelerFacts.value(QStringLiteral("typeahead")).toInt(&windowParsed);
    if (windowParsed)
        executionOptions.typeaheadWindow = qBound(0, window, 9) + 1;
    if (!executor_.begin(lastObservedRoomId_, result.route.steps,
                         executionOptions)) {
        result.reason = TravelStartReason::RouteNotExecutable;
        result.diagnostic = executor_.result().diagnostic;
        return result;
    }
    active_ = true;
    // Line fence (2026-08-18): text emitted by the parser BEFORE this
    // moment cannot be an answer to any travel command — it belongs to
    // whatever the script asked earlier (Braxa live-hit: a tap-anvil
    // rejection delivered after the walk began was claimed as the first
    // step's failure). Lines carry the bridge's emission sequence;
    // anything at or below this fence is ignored by onGameLine.
    lineFence_ = arrivalSequenceProvider_ ? arrivalSequenceProvider_() : 0;
    moveSubmitSequence_.clear();
    destinationRoomId_ = resolution.roomId;
    pendingTransactionId_ = 0;
    lastResponse_ = TravelResponseMatch();
    lastStepCommand_.clear();
    recoveryQueue_.clear();
    recoveryTransactionIds_.clear();
    recoveryCommands_.clear();
    recoveryCycleActive_ = false;
    engagementRecoveryActive_ = false;
    engagementEscaped_ = false;
    engagementStandRequired_ = false;
    recoveryStep_ = -2;
    recoveryAttemptsThisStep_ = 0;
    stowFeetAttemptsThisStep_ = 0;
    triedOpenThisStep_ = false;
    if (sessionState_ != nullptr &&
        (sessionState_->status(QStringLiteral("IconSITTING")) ==
             QStringLiteral("y") ||
         sessionState_->status(QStringLiteral("IconKNEELING")) ==
             QStringLiteral("y") ||
         sessionState_->status(QStringLiteral("IconPRONE")) ==
             QStringLiteral("y"))) {
        TravelDebug::log("session",
            QStringLiteral("pre-flight: not standing; sending stand"));
        emit crossingNote(QStringLiteral("standing up first"));
        submitReflex(QStringLiteral("stand"));
    }
    result.started = true;
    result.reason = TravelStartReason::Started;
    emit travelStarted();
    pump();
    finishIfTerminal();
    return result;
}

void TravelSession::synchronizeObservedRoomFromState()
{
    if (sessionState_ == nullptr)
        return;
    bool parsed = false;
    const qint64 roomId = sessionState_->roomNumber().trimmed().toLongLong(&parsed);
    if (!parsed || roomId < 0)
        return;
    if (!hasObservedRoom_ || lastObservedRoomId_ != roomId) {
        TravelDebug::log("session",
            QStringLiteral("start boundary synchronized observed room %1 -> %2")
                .arg(hasObservedRoom_ ? QString::number(lastObservedRoomId_)
                                      : QStringLiteral("unknown"))
                .arg(roomId));
        lastObservedRoomId_ = roomId;
        hasObservedRoom_ = true;
    }
}

void TravelSession::onRoomNumber(const QString& roomNumber)
{
    bool parsed = false;
    const qint64 roomId = roomNumber.trimmed().toLongLong(&parsed);
    if (active_)
        TravelDebug::log("session",
            QStringLiteral("room number update '%1' (parsed=%2, was %3)")
                .arg(roomNumber).arg(parsed).arg(lastObservedRoomId_));
    // Map learning: an identity TRANSITION during non-burst travel is
    // one observed edge — record it (burst paths are already-mapped by
    // construction; crossings' interiors and blind spots are not).
    if (active_ && parsed && roomId >= 0 && hasObservedRoom_ &&
        roomId != lastObservedRoomId_ && !mapLearnedPath_.isEmpty() &&
        !executor_.inBurstWindow()) {
        const QString command = executor_.inProcedureStep()
            ? executor_.lastProcedureCommand()
            : lastStepCommand_;
        if (!command.isEmpty()) {
            QJsonObject learned;
            learned.insert(QStringLiteral("ts"),
                QDateTime::currentDateTime().toString(Qt::ISODate));
            learned.insert(QStringLiteral("from"), lastObservedRoomId_);
            learned.insert(QStringLiteral("to"), roomId);
            learned.insert(QStringLiteral("command"), command);
            // Transitions inside a crossing are PASSAGE INTERIORS
            // (river, ice): their promoted edges must carry the
            // crossing's capability gate, never become public streets
            // (live 2026-08-14: a non-swimmer was routed through the
            // Segoltha on foot via ungated learned edges).
            learned.insert(QStringLiteral("interior"),
                           executor_.inProcedureStep());
            learned.insert(QStringLiteral("title"),
                sessionState_ != nullptr ? sessionState_->roomTitle()
                                         : QString());
            QFile learnedFile(mapLearnedPath_);
            QDir().mkpath(QFileInfo(mapLearnedPath_).path());
            if (learnedFile.open(QIODevice::Append | QIODevice::Text)) {
                learnedFile.write(QJsonDocument(learned)
                                      .toJson(QJsonDocument::Compact));
                learnedFile.write("\n");
            }
        }
    }
    if (parsed && roomId >= 0) {
        // Dark rooms re-announce the last lit room's number; only a
        // DIFFERENT number (or a completed push) proves a lit room.
        if (roomId != lastObservedRoomId_)
            inDarkSinceLastRoom_ = false;
        lastObservedRoomId_ = roomId;
        hasObservedRoom_ = true;
    }
    if (!active_)
        return;
    if (parsed && roomId >= 0)
        executor_.roomObserved(roomId, true);
    else
        executor_.roomObserved(-1, false);
    // Arrival can advance the step while its movement transaction is still
    // settling; that transaction belongs to the finished step, so release
    // it rather than letting it block or acknowledge the next step.
    if (pendingTransactionId_ != 0 &&
            executor_.result().currentStepIndex != pendingTransactionStep_) {
        if (owner_ != nullptr)
            owner_->cancelResponseTransaction(pendingTransactionId_);
        pendingTransactionId_ = 0;
    }
    drainCrossingJournal();
    pump();
    finishIfTerminal();
}

void TravelSession::onTransactionFinished(qint64 transactionId)
{
    // Burst transactions settle asynchronously: the rooms confirmed (or
    // failed to confirm) the moves long before; only hard transport
    // failures matter here.
    if (active_)
        TravelDebug::log("session",
            QStringLiteral("transaction finished txn=%1 (burst=%2 "
                           "pending=%3)")
                .arg(transactionId)
                .arg(burstTransactionIds_.contains(transactionId))
                .arg(pendingTransactionId_));
    if (reflexTransactionIds_.remove(transactionId)) {
        const bool recoveryCommand =
            recoveryTransactionIds_.remove(transactionId);
        const QString recoveryCommandText =
            recoveryCommands_.take(transactionId);
        ResponseTransactionResult reflexResult;
        const bool haveResult = owner_ != nullptr &&
            owner_->takeResponseTransactionResult(transactionId,
                                                  &reflexResult);
        if (!active_ || !recoveryCommand)
            return;
        if (haveResult && reflexResult.reason == ResponseReason::Disconnected) {
            recoveryQueue_.clear();
            recoveryCycleActive_ = false;
            executor_.disconnected();
            finishIfTerminal();
            return;
        }
        if (haveResult && reflexResult.reason == ResponseReason::Timeout) {
            recoveryQueue_.clear();
            recoveryCycleActive_ = false;
            // A recovery command that never answered is route-state
            // uncertainty, not proof that the edge is bad. Surface Timeout so
            // go2 settles and re-plans from the observed room.
            executor_.tick(options_.stepTimeoutMs + 1);
            finishIfTerminal();
            return;
        }
        if (haveResult &&
            (reflexResult.reason == ResponseReason::RegexError ||
             reflexResult.reason == ResponseReason::InvalidPattern ||
             reflexResult.reason == ResponseReason::DataLoss)) {
            recoveryQueue_.clear();
            recoveryCycleActive_ = false;
            executor_.commandFailed(reflexResult.error.isEmpty()
                ? QStringLiteral("recovery command transaction failed")
                : reflexResult.error);
            finishIfTerminal();
            return;
        }
        if (engagementRecoveryActive_ &&
            recoveryCommandText == QStringLiteral("retreat") &&
            !engagementEscaped_) {
            // RETREAT is a response-driven loop: a partial retreat, a grip,
            // or any other non-escape answer tries again. If posture blocked
            // the attempt, stand first and then return to retreating.
            //
            // BOUNDED. Real escapes classify progress within a handful of
            // retreats; a cycle this deep means the escape signal is not
            // reaching classification (the exact failure that spammed
            // retreat ~7/s for six hours — Alaint, live 2026-08-29, a
            // ban-risk event). Fail the step instead: go2 re-plans, and a
            // genuinely re-engaged character starts a fresh cycle.
            if (++engagementRetreatAttempts_ > 30) {
                recoveryQueue_.clear();
                recoveryCycleActive_ = false;
                engagementRecoveryActive_ = false;
                engagementStandRequired_ = false;
                TravelDebug::log("session",
                    QStringLiteral("engagement retreat cap reached at step "
                                   "%1; failing the step")
                        .arg(recoveryStep_));
                emit crossingNote(QStringLiteral(
                    "retreating is not working; stopping to re-plan"));
                executor_.commandFailed(
                    QStringLiteral("engagement retreat cap reached"));
                finishIfTerminal();
                return;
            }
            RecoveryAction retreat;
            retreat.command = QStringLiteral("retreat");
            recoveryQueue_.prepend(retreat);
            if (engagementStandRequired_) {
                RecoveryAction stand;
                stand.command = QStringLiteral("stand");
                recoveryQueue_.prepend(stand);
                engagementStandRequired_ = false;
            }
        }
        processRecoveryQueue(0);
        return;
    }
    if (burstTransactionIds_.remove(transactionId)) {
        if (!active_)
            return;
        if (burstDrainHold_ && burstTransactionIds_.isEmpty()) {
            burstDrainHold_ = false;
            TravelDebug::log("session",
                QStringLiteral("burst drain complete; re-sends released"));
            if (!pendingBurstFailure_.isEmpty()) {
                const QString category = pendingBurstFailure_;
                pendingBurstFailure_.clear();
                TravelDebug::log("session",
                    QStringLiteral("held burst rejection now fails step "
                                   "%1 (%2)")
                        .arg(executor_.result().currentStepIndex)
                        .arg(category));
                executor_.commandFailed(category);
                finishIfTerminal();
                return;
            }
        }
        ResponseTransactionResult burstResult;
        if (owner_ != nullptr &&
            owner_->takeResponseTransactionResult(transactionId,
                                                  &burstResult) &&
            burstResult.reason == ResponseReason::Disconnected) {
            executor_.disconnected();
            finishIfTerminal();
        }
        return;
    }
    if (!active_ || transactionId != pendingTransactionId_)
        return;
    pendingTransactionId_ = 0;
    ResponseTransactionResult result;
    const bool haveResult = owner_ != nullptr &&
        owner_->takeResponseTransactionResult(transactionId, &result);
    if (haveResult && result.reason == ResponseReason::Disconnected) {
        executor_.disconnected();
        finishIfTerminal();
        return;
    }
    if (haveResult && result.reason == ResponseReason::Timeout) {
        if (executor_.inProcedureStep()) {
            // Crossing commands often settle by TEXT, not by a room
            // change; a room-less transaction is not failure evidence.
            // The procedure paces itself from its own data bounds.
            pump();
            finishIfTerminal();
            return;
        }
        // The dispatcher saw no room change within the step budget; let the
        // executor express that as its typed Timeout outcome.
        executor_.tick(options_.stepTimeoutMs + 1);
        finishIfTerminal();
        return;
    }
    if (haveResult && (result.reason == ResponseReason::RegexError ||
                       result.reason == ResponseReason::InvalidPattern ||
                       result.reason == ResponseReason::DataLoss)) {
        executor_.commandFailed(result.error.isEmpty()
            ? QStringLiteral("command transaction failed") : result.error);
        finishIfTerminal();
        return;
    }
    if (executor_.active() && !executor_.inProcedureStep() &&
            executor_.result().currentStepIndex == pendingTransactionStep_) {
        executor_.commandDispatched();
    }
    pump();
    finishIfTerminal();
}

void TravelSession::tick(qint64 elapsedMs)
{
    if (!active_)
        return;
    // Stop-on-death (the Croflux lesson): a walk NEVER commands a
    // corpse. Checked here so death mid-journey ends the run within one
    // tick regardless of what text arrives.
    if (sessionState_ != nullptr &&
        sessionState_->status(QStringLiteral("IconDEAD")) ==
            QStringLiteral("y")) {
        recoveryQueue_.clear();
        recoveryCycleActive_ = false;
        engagementRecoveryActive_ = false;
        executor_.interrupted(QStringLiteral("the character died"));
        finishIfTerminal();
        return;
    }
    processRecoveryQueue(elapsedMs);
    executor_.setRoundtimePending(sessionState_ != nullptr &&
        sessionState_->roundtimeWithSafety() > 0);
    executor_.setStunPending(sessionState_ != nullptr &&
        sessionState_->status(QStringLiteral("IconSTUNNED")) ==
            QStringLiteral("y"));
    executor_.tick(elapsedMs);
    drainCrossingJournal();
    pump();
    finishIfTerminal();
}

void TravelSession::onDisconnected()
{
    // A fresh login is a fresh world: refusals (night gates, empty
    // purse) may no longer hold.
    refusedCrossings_.clear();
    guardDetourPending_ = false;
    if (!active_)
        return;
    executor_.disconnected();
    finishIfTerminal();
}

void TravelSession::cancel()
{
    if (!active_)
        return;
    recoveryQueue_.clear();
    recoveryCycleActive_ = false;
    engagementRecoveryActive_ = false;
    if (pendingTransactionId_ != 0 && owner_ != nullptr)
        owner_->cancelResponseTransaction(pendingTransactionId_);
    pendingTransactionId_ = 0;
    if (owner_ != nullptr) {
        for (qint64 burstId : burstTransactionIds_)
            owner_->cancelResponseTransaction(burstId);
    }
    burstTransactionIds_.clear();
    burstDrainHold_ = false;
    pendingBurstFailure_.clear();
    executor_.cancel();
    finishIfTerminal();
}

// Submit at most one outstanding movement command; ordering, pacing, and
// roundtime stay with the shared dispatcher. Deliberately no content
// patterns: failure evidence is room observation and timeout only, so no
// game message text is baked into engine code.
void TravelSession::pump()
{
    if (!active_ || owner_ == nullptr || !executor_.active())
        return;
    if (recoveryCycleActive_)
        return;
    // Burst window: submit every command the window offers, acknowledge
    // each at submission, and let their transactions settle
    // asynchronously — rooms confirm the moves, not the transactions.
    while (executor_.inBurstWindow() && !burstDrainHold_) {
        // The wall applies inside the window too (Matza and Ratti, the
        // winding path off the Prairie, live 2026-09-19 and 2026-09-21):
        // "go path" answered with a 30 s roundtime, the window kept
        // offering the next moves, the dispatcher held them, and their
        // 15 s dispatch budgets all expired in the same second long
        // before the roundtime ended. Nothing walks during roundtime or
        // a stun anyway: hold the window and offer the moves when the
        // game will take them. The executor's clock already treats
        // roundtime inside a burst as not-a-stall.
        if (sessionState_ != nullptr &&
            (sessionState_->roundtimeWithSafety() > 0 ||
             sessionState_->status(QStringLiteral("IconSTUNNED")) ==
                 QStringLiteral("y")))
            break;
        const QString burstCommand = executor_.pendingCommand();
        if (burstCommand.isEmpty())
            break;
        ResponseTransactionOptions burstOptions;
        burstOptions.timeoutMs = static_cast<int>(options_.stepTimeoutMs);
        burstOptions.dispatchTimeoutMs =
            static_cast<int>(options_.stepTimeoutMs);
        burstOptions.completeOnRoom = true;
        burstOptions.allowPipelinedDispatch = true;
        // All window commands leave before any room response. Keep each
        // transaction aligned with its own ordered room receipt rather than
        // letting room one complete the whole window.
        burstOptions.completeOnRoomOrdinal = executor_.burstInFlight() + 1;
        burstOptions.callerOwnsRebuff = true;
        QString burstError;
        const qint64 burstId = owner_->submitCommandResponse(
            burstCommand, {}, burstOptions, &burstError,
            CommandSource::Script);
        if (burstId <= 0) {
            executor_.commandFailed(burstError.isEmpty()
                ? QStringLiteral("command submission was refused")
                : burstError);
            return;
        }
        burstTransactionIds_.insert(burstId);
        executor_.commandDispatched();
        if (arrivalSequenceProvider_)
            moveSubmitSequence_.insert(executor_.result().currentStepIndex +
                                           executor_.burstInFlight() - 1,
                                       arrivalSequenceProvider_());
        TravelDebug::log("session",
            QStringLiteral("burst submit '%1' txn=%2 (%3 in flight)")
                .arg(burstCommand).arg(burstId)
                .arg(executor_.burstInFlight()));
        // Per-move narration removed (user directive 2026-08-19): the
        // command's own echo already shows the move; go2 prints nothing
        // more per step. TravelDebug retains the submit record.
    }
    if (pendingTransactionId_ != 0 || executor_.inBurstWindow())
        return;
    // The wall, Lich's move() pre-flight (waitrt?; wait_while { stunned? }):
    // a move is not submitted while the game is holding the character.
    // Submitting into roundtime opened the transaction and started its
    // dispatch timeout, so a roundtime longer than the step budget timed
    // the step out before the move could be sent (Matza, 30s roundtime at
    // the rock trolls, live 2026-09-15). The executor holds its clock for
    // exactly this window, bounded by wallWaitTimeoutMs.
    if (sessionState_ != nullptr &&
        (sessionState_->roundtimeWithSafety() > 0 ||
         sessionState_->status(QStringLiteral("IconSTUNNED")) ==
             QStringLiteral("y")))
        return;
    const QString command = executor_.pendingCommand();
    if (command.isEmpty())
        return;
    ResponseTransactionOptions options;
    options.timeoutMs = static_cast<int>(options_.stepTimeoutMs);
    options.dispatchTimeoutMs = static_cast<int>(options_.stepTimeoutMs);
    // Crossing commands settle by TEXT at the next prompt; waiting for
    // a room arrival that a text-answered command never produces held
    // every crossing step hostage for the full step budget
    // (live-proven 2026-08-14). Movement steps still settle by room, and
    // travel owns a rebuffed move's retry (the engine's send layer owns a
    // rebuffed crossing send's — one actor each, user law 2026-09-15).
    // A prelude command inside a multi-command step ("stow left" before
    // "climb creeper", every converted Lich "fput; fput; move" edge)
    // settles at the next prompt too: waiting for a room change it cannot
    // produce burned the whole step budget and benched the edge six times
    // running (Draegoth, Mountainous Route, live 2026-09-16). Only the
    // step's last command is judged by the room.
    if (executor_.inProcedureStep() || !executor_.pendingCommandIsFinalInStep()) {
        options.completeOnPrompt = true;
    } else {
        options.completeOnRoom = true;
        options.callerOwnsRebuff = true;
    }
    QString error;
    const qint64 transactionId = owner_->submitCommandResponse(
        command, {}, options, &error, CommandSource::Script);
    if (transactionId <= 0) {
        executor_.commandFailed(error.isEmpty()
            ? QStringLiteral("command submission was refused") : error);
        return;
    }
    pendingTransactionId_ = transactionId;
    pendingTransactionStep_ = executor_.result().currentStepIndex;
    if (arrivalSequenceProvider_)
        moveSubmitSequence_.insert(pendingTransactionStep_,
                                   arrivalSequenceProvider_());
    if (!executor_.inProcedureStep())
        lastStepCommand_ = command;  // what a recovery re-sends
    TravelDebug::log("session",
        QStringLiteral("step submit '%1' txn=%2 step=%3")
            .arg(command).arg(transactionId).arg(pendingTransactionStep_));
    // Crossing commands are acknowledged at submission: their replies
    // arrive as game text the procedure reads directly, so waiting for
    // the room-bound transaction to settle would stall the exchange.
    if (executor_.inProcedureStep()) {
        executor_.commandDispatched();
        drainCrossingJournal();
    }
}

void TravelSession::finishIfTerminal()
{
    if (!active_ || executor_.active())
        return;
    // Some map actions move the character and then impose roundtime or a
    // stun as part of the arrival (Kilam's paid trapdoor in Shard is the
    // canonical example). Room identity proves that travel arrived, but it
    // does not mean the caller can safely issue its next command yet. Keep
    // the shared travel promise pending until both structured gates clear.
    if (executor_.result().ok && sessionState_ != nullptr &&
        (sessionState_->roundtimeWithSafety() > 0 ||
         sessionState_->status(QStringLiteral("IconSTUNNED")) ==
             QStringLiteral("y")))
        return;
    // A failure after dark rooms leaves the character somewhere the map
    // cannot name. A re-plan would start from the last lit room and send
    // its commands blind (Alaint, lava tube, 2026-09-30: eight retries,
    // then eight more for the next walk). Stop for good instead - and
    // since nothing is wrong with the edge, nothing is benched.
    if (inDarkSinceLastRoom_) {
        switch (executor_.result().reason) {
        case TravelExecutionReason::CommandFailure:
        case TravelExecutionReason::CrossingUnavailable:
        case TravelExecutionReason::WrongRoom:
        case TravelExecutionReason::Timeout:
            executor_.reclassifyFailure(TravelExecutionReason::Interrupted,
                QStringLiteral("lost in the dark after '%1' (%2): no lit "
                               "room has been seen since room %3; walk to a "
                               "lit room by hand")
                    .arg(lastStepCommand_, executor_.result().diagnostic)
                    .arg(lastObservedRoomId_));
            emit crossingNote(QStringLiteral(
                "lost in the dark after '%1'; stopping - walk to a lit "
                "room by hand").arg(lastStepCommand_));
            break;
        default:
            break;
        }
    }
    TravelDebug::log("session",
        QStringLiteral("travel finished: reason=%1 diagnostic='%2'")
            .arg(static_cast<int>(executor_.result().reason))
            .arg(executor_.result().diagnostic));
    // Map-issue capture: a walk that ends on a map-quality failure
    // reports itself — one JSON line, ready-made override material.
    // Written BEFORE the cleanup below clears the evidence.
    switch (executor_.result().reason) {
    case TravelExecutionReason::CommandFailure:
    case TravelExecutionReason::CrossingUnavailable:
    case TravelExecutionReason::WrongRoom:
    case TravelExecutionReason::Timeout: {
        if (mapIssuesPath_.isEmpty())
            break;
        qint64 fromRoomId = -1;
        qint64 toRoomId = -1;
        executor_.failedEdge(&fromRoomId, &toRoomId);
        QJsonObject issue;
        issue.insert(QStringLiteral("ts"),
                     QDateTime::currentDateTime().toString(Qt::ISODate));
        issue.insert(QStringLiteral("from"), fromRoomId);
        issue.insert(QStringLiteral("to"), toRoomId);
        issue.insert(QStringLiteral("observed_room"),
                     executor_.result().observedRoomId);
        issue.insert(QStringLiteral("command"), lastStepCommand_);
        issue.insert(QStringLiteral("reason"),
                     static_cast<int>(executor_.result().reason));
        issue.insert(QStringLiteral("diagnostic"),
                     executor_.result().diagnostic);
        issue.insert(QStringLiteral("matched_text"),
                     lastResponse_.matchedText);
        QFile issues(mapIssuesPath_);
        QDir().mkpath(QFileInfo(mapIssuesPath_).path());
        if (issues.open(QIODevice::Append | QIODevice::Text)) {
            issues.write(QJsonDocument(issue)
                             .toJson(QJsonDocument::Compact));
            issues.write("\n");
        }
        break;
    }
    default:
        break;
    }
    active_ = false;
    if (pendingTransactionId_ != 0 && owner_ != nullptr)
        owner_->cancelResponseTransaction(pendingTransactionId_);
    pendingTransactionId_ = 0;
    if (owner_ != nullptr) {
        for (qint64 burstId : burstTransactionIds_)
            owner_->cancelResponseTransaction(burstId);
        for (qint64 reflexId : reflexTransactionIds_)
            owner_->cancelResponseTransaction(reflexId);
    }
    burstTransactionIds_.clear();
    burstDrainHold_ = false;
    pendingBurstFailure_.clear();
    recoveryQueue_.clear();
    reflexTransactionIds_.clear();
    recoveryTransactionIds_.clear();
    recoveryCommands_.clear();
    recoveryCycleActive_ = false;
    engagementRecoveryActive_ = false;
    engagementEscaped_ = false;
    engagementStandRequired_ = false;
    lastStepCommand_.clear();
    // A crossing that refused this character stops being a candidate for
    // the rest of the session, so the very next start routes around it
    // (the typed version of go2's edge poisoning). A hard game rejection
    // of an edge's own command ("I could not find what you were
    // referring to." on a stale map way, live-hit 2026-08-14) marks
    // that edge exactly the same way: the map is wrong there, so stop
    // offering it and let the next start route around it.
    // WrongRoom benches the same way: a desync at step N means either
    // the step's command silently failed (hidden passage the character
    // can't see — Undershard well, live-hit 2026-08-14) or a push was
    // lost. Without the bench, every replan produced the identical
    // route and the identical desync, forever. If the edge was actually
    // fine (lost push), the session just walks a slightly longer way.
    if (executor_.result().reason ==
            TravelExecutionReason::CrossingUnavailable ||
        executor_.result().reason ==
            TravelExecutionReason::CommandFailure ||
        executor_.result().reason ==
            TravelExecutionReason::WrongRoom ||
        executor_.result().reason ==
            TravelExecutionReason::Timeout) {
        qint64 fromRoomId = -1;
        qint64 toRoomId = -1;
        if (executor_.failedEdge(&fromRoomId, &toRoomId)) {
            // WrongRoom AND hard command failures are circumstantial on
            // the first offense: a lost push desyncs a good edge, and
            // some areas genuinely SHIFT their exits between visits
            // (Seord Kerwaith, live 03:46 — "west" worked at 02:12,
            // refused at 02:56; one bench then made Shard unreachable
            // from the mountain). Lich's decade-old answer is retry,
            // not poison. First offense replans free — the fresh plan
            // usually re-offers the same edge and it works; only a
            // REPEAT on the same edge benches it. CrossingUnavailable
            // (a procedure refusing this character) still benches
            // immediately — that answer is authoritative.
            const auto edgeKey = qMakePair(fromRoomId, toRoomId);
            // A guard in the way (guarded_entrance) is about NOW, not
            // about the edge: no free retry (the guard is still there),
            // and no memory at all — only the reroute starting here goes
            // around it. Brachius 2026-09-25: "always try that opening; if
            // Saemus is blocking it, go the swim route"; 2026-09-26: "it
            // just needs to not remember at all".
            const bool guarded = executor_.result().diagnostic ==
                QLatin1String(travelResponseCategoryName(
                    TravelResponseCategory::GuardedEntrance));
            // Timeout joins the retryable family (live 2026-08-26: a
            // stalled segoltha crossing was re-planned EIGHT times into
            // the identical stall because timeouts never benched — one
            // free retry, then the bench sends the replan the other way,
            // e.g. the ferry).
            const bool retryable = executor_.result().reason ==
                    TravelExecutionReason::WrongRoom ||
                executor_.result().reason ==
                    TravelExecutionReason::CommandFailure ||
                executor_.result().reason ==
                    TravelExecutionReason::Timeout;
            if (guarded) {
                guardDetourPending_ = true;
                guardDetourEdge_ = edgeKey;
                TravelDebug::log("session",
                    QStringLiteral("guard refusal: the reroute from here "
                                   "avoids edge %1->%2 once")
                        .arg(fromRoomId).arg(toRoomId));
                emit crossingNote(QStringLiteral(
                    "a guard is blocking that way; going another way "
                    "this trip"));
            } else if (retryable && ++wrongRoomOffenses_[edgeKey] < 2) {
                TravelDebug::log("session",
                    QStringLiteral("first offense on %1->%2 (reason=%3); "
                                   "replanning without a bench")
                        .arg(fromRoomId).arg(toRoomId)
                        .arg(static_cast<int>(executor_.result().reason)));
            } else {
                refusedCrossings_.insert(edgeKey);
                TravelDebug::log("session",
                    QStringLiteral("session bench: edge %1->%2 (reason=%3, "
                                   "%4 benched total)")
                        .arg(fromRoomId).arg(toRoomId)
                        .arg(static_cast<int>(executor_.result().reason))
                        .arg(refusedCrossings_.size()));
                emit crossingNote(QStringLiteral(
                    "that crossing is closed to this character for now; "
                    "future trips will go another way"));
            }
        }
    }
    // A successful arrival clears the wrong-room offense memory: a
    // scatter that the replan absorbed is proof the ROUTE works, not
    // evidence against the edge. Without this, expected scatters
    // (Mistwood lost-path) accumulated across the session until the
    // second one benched the crossing and the walking road fell back
    // to the barge (live 08:19, lap 27 of the soak).
    if (executor_.result().ok)
        wrongRoomOffenses_.clear();
    emit travelFinished(executor_.result().ok);
}

} // namespace GrayEngine
