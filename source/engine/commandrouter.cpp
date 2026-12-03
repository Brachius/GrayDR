#include "commandrouter.h"

#include "clockdebug.h"
#include "sessionstate.h"

#include <QDateTime>

#include <limits>
#include <utility>

namespace GrayEngine {

CommandRouter::CommandRouter(QObject* parent) : QObject(parent) {
    roundtimeTimer_ = new QTimer(this);
    roundtimeTimer_->setSingleShot(true);
    roundtimeTimer_->setTimerType(Qt::PreciseTimer);
    connect(roundtimeTimer_, &QTimer::timeout, this, [this]() {
        const int remaining = sessionState_ != nullptr
            ? sessionState_->roundtimeWithSafety() : 0;
        if (remaining > 0) {
            armRoundtimeTimer(remaining);
            return;
        }
        emit dispatchAvailable();
    });
}

qint64 CommandRouter::submit(QString text, CommandSource source) {
    CommandIntent intent;
    intent.text = std::move(text);
    intent.source = source;
    switch (source) {
    case CommandSource::Manual: intent.owner = QStringLiteral("manual"); break;
    case CommandSource::Script: intent.owner = QStringLiteral("lua"); break;
    case CommandSource::Control: intent.owner = QStringLiteral("control"); break;
    }
    return submit(std::move(intent));
}

qint64 CommandRouter::submit(CommandIntent intent) {
    lastRejection_.clear();
    if (intent.text.isEmpty() && !intent.allowEmpty) {
        lastRejection_ = QStringLiteral("empty command is not allowed");
        return 0;
    }
    if (!connected_ && intent.connectionPolicy == CommandConnectionPolicy::Reject) {
        lastRejection_ = QStringLiteral("command transport is disconnected");
        return 0;
    }

    const CommandResource resource = requiredResource(intent.commandClass);
    if (resource != CommandResource::None && intent.source != CommandSource::Manual) {
        const QString resourceName = commandResourceName(resource);
        if (intent.leaseToken <= 0) {
            lastRejection_ = QStringLiteral("missing %1 lease").arg(resourceName);
            return 0;
        }
        if (leaseManager_ == nullptr
                || !leaseManager_->validateNow(resource, intent.leaseToken, intent.owner)) {
            lastRejection_ = QStringLiteral("invalid %1 lease").arg(resourceName);
            return 0;
        }
    }

    const qint64 commandId = ++nextCommandId_;
    QueuedCommand command;
    command.id = commandId;
    command.text = std::move(intent.text);
    command.source = intent.source;
    command.owner = std::move(intent.owner);
    command.roundtimePolicy = intent.roundtimePolicy;
    command.connectionPolicy = intent.connectionPolicy;
    command.commandClass = intent.commandClass;
    command.priority = intent.priority;
    command.completionPolicy = intent.completionPolicy;
    command.allowPipelinedDispatch = intent.allowPipelinedDispatch;
    command.cancellationContext = std::move(intent.cancellationContext);
    command.leaseToken = intent.leaseToken;
    command.allowEmpty = intent.allowEmpty;
    command.bypassActiveLane = intent.bypassActiveLane;
    command.holdUntilStanding = intent.holdUntilStanding;
    int insertionIndex = 0;
    if (command.source == CommandSource::Manual) {
        // Typed input jumps the whole line (Brachius 2026-09-24: "I can't type
        // when it's waiting on something to match"). The active-lane pass
        // below only helps the HEAD of the line; with two scripts sending
        // (hunt + a service) a queued script command sat in front of the
        // keypress and it waited out the whole 15 s reply wait. Typed
        // commands keep their own order among themselves.
        while (insertionIndex < pending_.size()
               && pending_.at(insertionIndex).source == CommandSource::Manual) {
            ++insertionIndex;
        }
    } else {
        const int priority = static_cast<int>(command.priority);
        while (insertionIndex < pending_.size()
               && (pending_.at(insertionIndex).source == CommandSource::Manual
                   || static_cast<int>(pending_.at(insertionIndex).priority) >= priority)) {
            ++insertionIndex;
        }
    }
    pending_.insert(insertionIndex, command);
    emit commandQueued(command.text, static_cast<int>(command.source));
    return commandId;
}

bool CommandRouter::hasPending() const {
    return !pending_.isEmpty();
}

int CommandRouter::pendingCount() const {
    return pending_.size();
}

bool CommandRouter::isConnected() const {
    return connected_;
}

QueuedCommand CommandRouter::takeNext() {
    if (pending_.isEmpty()) {
        return {};
    }

    return pending_.takeFirst();
}

QueuedCommand CommandRouter::takeReady() {
    if (!canDispatch()) {
        return {};
    }

    const QueuedCommand command = takeNext();
    activate(command);
    return command;
}

bool CommandRouter::cancel(qint64 commandId) {
    if (hasActive_ && active_.id == commandId) {
        clearActive();
        return true;
    }
    for (int index = 0; index < pending_.size(); ++index) {
        if (pending_.at(index).id == commandId) {
            pending_.removeAt(index);
            return true;
        }
    }
    return false;
}

int CommandRouter::cancelContext(QString cancellationContext) {
    if (cancellationContext.isEmpty()) return 0;
    int cancelled = 0;
    if (hasActive_ && active_.cancellationContext == cancellationContext) {
        clearActive();
        ++cancelled;
    }
    for (int index = pending_.size() - 1; index >= 0; --index) {
        if (pending_.at(index).cancellationContext == cancellationContext) {
            pending_.removeAt(index);
            ++cancelled;
        }
    }
    return cancelled;
}

bool CommandRouter::complete(qint64 commandId) {
    if (!hasActive_ || active_.id != commandId) return false;
    clearActive();
    return true;
}

bool CommandRouter::canDispatch() {
    if (!connected_) return false;
    while (!pending_.isEmpty() && !hasValidLease(pending_.first())) {
        const CommandResource resource = requiredResource(pending_.first().commandClass);
        lastRejection_ = QStringLiteral("expired or released %1 lease")
            .arg(commandResourceName(resource));
        pending_.removeFirst();
    }
    if (pending_.isEmpty()) return false;
    if (hasActive_) {
        // A typed command never waits behind a script command that is
        // still awaiting its reply (live 2026-09-14: every keypress sat
        // up to 15 s behind a backstab whose reply never matched). Lich
        // sends typed input the moment Enter is pressed; only script
        // lanes serialize on completion. Typed commands complete
        // immediately, so they never displace the active command.
        const QueuedCommand& head = pending_.first();
        const bool exempt = head.source == CommandSource::Manual
            || head.bypassActiveLane;
        if (!exempt || head.completionPolicy != CommandCompletionPolicy::Immediate)
            return false;
    }
    if (pending_.first().roundtimePolicy == CommandRoundtimePolicy::Ignore)
        return true;
    // The game's own blockers gate dispatch exactly like roundtime (user
    // decision 2026-09-18: the send layer makes every scripted command
    // land). A stunned or webbed character can do nothing, so nothing is
    // sent until the indicator clears; a command resent after a posture
    // refusal waits for the engine's `stand` to show IconSTANDING. Typed
    // commands (Ignore policy) are the player's and go out regardless.
    // The dispatcher is woken by every status change (notifyStatus).
    if (sessionState_ != nullptr
            && pending_.first().source != CommandSource::Manual) {
        static const QString yes = QStringLiteral("y");
        QString blocker;
        if (sessionState_->status(QStringLiteral("IconSTUNNED")) == yes)
            blocker = QStringLiteral("stunned");
        else if (sessionState_->status(QStringLiteral("IconWEBBED")) == yes)
            blocker = QStringLiteral("webbed");
        else if (pending_.first().holdUntilStanding
                 && sessionState_->status(QStringLiteral("IconSTANDING")) != yes)
            blocker = QStringLiteral("not standing");
        if (!blocker.isEmpty()) {
            if (blockerHold_ != blocker) {
                blockerHold_ = blocker;
                ClockDebug::log("gate", QStringLiteral("held '%1': %2")
                    .arg(pending_.first().text, blocker));
            }
            return false;
        }
    }
    blockerHold_.clear();
    if (sessionState_ != nullptr) {
        const int remaining = sessionState_->roundtimeWithSafety();
        if (remaining > 0) {
            // One CLOCK line per hold, not per poll (the dispatcher asks
            // again every few ms while the timer runs).
            const bool firstHold = !roundtimeTimer_->isActive();
            armRoundtimeTimer(remaining);
            if (firstHold) {
                const qint64 localNowMs = QDateTime::currentMSecsSinceEpoch();
                ClockDebug::log("gate", QStringLiteral(
                    "remaining=%1ms rt-end=%2 est=%3 offset=%4ms")
                    .arg(remaining)
                    .arg(sessionState_->roundtimeEndpointSeconds())
                    .arg(ClockDebug::serverStamp(
                        localNowMs + sessionState_->serverTimeOffsetMs()))
                    .arg(sessionState_->serverTimeOffsetMs()));
            }
            return false;
        }
    }
    roundtimeTimer_->stop();
    return true;
}

bool CommandRouter::waitingForCompletion() const {
    return hasActive_;
}

QString CommandRouter::lastRejection() const {
    return lastRejection_;
}

QueuedCommand CommandRouter::activeCommand() const {
    return hasActive_ ? active_ : QueuedCommand();
}

QList<QueuedCommand> CommandRouter::pendingCommands() const {
    return pending_;
}

void CommandRouter::setLeaseManager(ResourceLeaseManager* leaseManager) {
    leaseManager_ = leaseManager;
}

void CommandRouter::setSessionState(const SessionState* sessionState) {
    sessionState_ = sessionState;
}

void CommandRouter::clear() {
    pending_.clear();
    clearActive();
}

void CommandRouter::markConnected() {
    connected_ = true;
}

void CommandRouter::markDisconnected() {
    connected_ = false;
    roundtimeTimer_->stop();
    clear();
}

void CommandRouter::notifyPrompt() {
    if (hasActive_ && active_.completionPolicy == CommandCompletionPolicy::Prompt)
        clearActive();
}

void CommandRouter::armRoundtimeTimer(int milliseconds) {
    roundtimeTimer_->start(qMin(milliseconds,
        std::numeric_limits<int>::max()));
}

CommandResource CommandRouter::requiredResource(CommandClass commandClass) {
    switch (commandClass) {
    case CommandClass::Movement: return CommandResource::Movement;
    case CommandClass::Combat: return CommandResource::Combat;
    case CommandClass::Hands: return CommandResource::Hands;
    case CommandClass::Inventory: return CommandResource::Inventory;
    case CommandClass::SpellPreparation: return CommandResource::SpellPreparation;
    case CommandClass::General: return CommandResource::None;
    }
    return CommandResource::None;
}

bool CommandRouter::hasValidLease(const QueuedCommand& command) {
    const CommandResource resource = requiredResource(command.commandClass);
    if (resource == CommandResource::None || command.source == CommandSource::Manual)
        return true;
    return leaseManager_ != nullptr
        && leaseManager_->validateNow(resource, command.leaseToken, command.owner);
}

void CommandRouter::activate(const QueuedCommand& command) {
    if (command.completionPolicy == CommandCompletionPolicy::Immediate) return;
    active_ = command;
    hasActive_ = true;
}

void CommandRouter::clearActive() {
    active_ = QueuedCommand();
    hasActive_ = false;
}

} // namespace GrayEngine
