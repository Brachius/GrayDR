#include "reconnectcontroller.h"

#include <QDateTime>
#include <QTimer>

#include <utility>

namespace GrayEngine {

ReconnectController::ReconnectController(QObject* parent) : QObject(parent) {
    scheduler_ = [this](int delayMs, std::function<void()> callback) {
        QTimer::singleShot(delayMs, this, std::move(callback));
    };
    clock_ = []() { return QDateTime::currentMSecsSinceEpoch(); };
}

void ReconnectController::setScheduler(Scheduler scheduler) {
    if (scheduler) scheduler_ = std::move(scheduler);
}

void ReconnectController::setClock(Clock clock) {
    if (clock) clock_ = std::move(clock);
}

void ReconnectController::configure(bool enabled, int graceSeconds,
                                    int maxAttempts, int reconnectsPerHour) {
    enabled_ = enabled;
    graceSeconds_ = graceSeconds < 0 ? 0 : graceSeconds;
    maxAttempts_ = maxAttempts < 0 ? 0 : maxAttempts;
    reconnectsPerHour_ = reconnectsPerHour < 0 ? 0 : reconnectsPerHour;
}

int ReconnectController::delayMsForAttempt(int attempt) const {
    if (attempt < 1) attempt = 1;
    return graceSeconds_ * 1000 * attempt;
}

void ReconnectController::noteUserQuit() {
    userQuit_ = true;
}

void ReconnectController::noteUserCommand() {
    userQuit_ = false;
}

void ReconnectController::noteShutdown() {
    shutdown_ = true;
    if (phase_ != Phase::Idle) {
        ++generation_;
        reset();
    }
}

void ReconnectController::onDisconnected(bool masterTrainRunning) {
    if (phase_ == Phase::Connecting) {
        // The new link dropped before the game was ready: the game still
        // counted the character as logged in, or the login was refused.
        scheduleNextOrGiveUp(
            QStringLiteral("the connection dropped before the game was ready"));
        return;
    }
    if (phase_ == Phase::Waiting) return;
    // Recovering: the reconnected session dropped again. Start over from
    // a fresh cycle — the previous cycle already succeeded. master-train
    // was only waiting for the recovery to restart it, so it still counts
    // as running.
    if (phase_ == Phase::Recovering) {
        masterTrainRunning = masterTrainRunning || masterTrainWasRunning_;
        ++generation_;
        reset();
    }

    if (shutdown_) {
        emit note(QStringLiteral("Disconnected while GrayDR is closing; not reconnecting."));
        emit suppressed(QStringLiteral("shutdown"));
        return;
    }
    if (userQuit_) {
        userQuit_ = false;
        emit note(QStringLiteral("Disconnected by your own quit; not reconnecting."));
        emit suppressed(QStringLiteral("user quit"));
        return;
    }
    if (!enabled_) {
        emit note(QStringLiteral(
            "Disconnected. Automatic reconnect is off for this character "
            "(Configuration Studio: Character page, Reconnect automatically)."));
        emit suppressed(QStringLiteral("auto_reconnect off"));
        return;
    }
    if (maxAttempts_ <= 0) {
        emit note(QStringLiteral("Disconnected. Reconnect attempts are set to 0; not reconnecting."));
        emit suppressed(QStringLiteral("no attempts allowed"));
        return;
    }
    // Brachius 2026-10-02: only master-train is worth logging back in for.
    // With it stopped, an idle kick reconnected an idle character that
    // was kicked again, forever (afk cannot prevent a zero-mindstate kick).
    if (!masterTrainRunning) {
        emit note(QStringLiteral(
            "Disconnected while master-train was not running; not reconnecting."));
        emit suppressed(QStringLiteral("master-train not running"));
        return;
    }
    if (reconnectsPerHour_ > 0) {
        const qint64 now = clock_();
        while (!recentReconnects_.isEmpty() &&
               now - recentReconnects_.first() >= 3600000)
            recentReconnects_.removeFirst();
        if (recentReconnects_.size() >= reconnectsPerHour_) {
            emit note(QStringLiteral(
                "Disconnected; already reconnected %1 time(s) in the last hour, "
                "the most allowed (Configuration Studio: Character page, "
                "Connection: reconnects allowed per hour). Not reconnecting.")
                .arg(recentReconnects_.size()));
            emit suppressed(QStringLiteral("hourly reconnect limit"));
            return;
        }
        recentReconnects_.append(now);
    }

    masterTrainWasRunning_ = masterTrainRunning;
    attempt_ = 1;
    emit note(QStringLiteral("Disconnected unexpectedly%1; reconnecting automatically.")
                  .arg(masterTrainRunning
                           ? QStringLiteral(" (master-train was running)")
                           : QString()));
    schedule(attempt_);
}

void ReconnectController::schedule(int attempt) {
    phase_ = Phase::Waiting;
    const int delayMs = delayMsForAttempt(attempt);
    const quint64 generation = ++generation_;
    emit note(QStringLiteral("Reconnect attempt %1 of %2 in %3 seconds.")
                  .arg(attempt).arg(maxAttempts_).arg(delayMs / 1000));
    emit attemptScheduled(attempt, delayMs);
    scheduler_(delayMs, [this, attempt, generation]() {
        fire(attempt, generation);
    });
}

void ReconnectController::fire(int attempt, quint64 generation) {
    if (generation != generation_ || phase_ != Phase::Waiting) return;
    if (shutdown_) {
        reset();
        emit suppressed(QStringLiteral("shutdown"));
        return;
    }
    phase_ = Phase::Connecting;
    connectedSeen_ = false;
    roomSeen_ = false;
    recoveryStarted_ = false;
    emit note(QStringLiteral("Reconnect attempt %1 of %2: logging in.")
                  .arg(attempt).arg(maxAttempts_));
    emit reconnectRequested(attempt);
}

void ReconnectController::onAttemptFailed(const QString& reason) {
    if (phase_ != Phase::Connecting) return;
    scheduleNextOrGiveUp(reason);
}

void ReconnectController::scheduleNextOrGiveUp(const QString& reason) {
    const int failed = attempt_;
    if (failed < maxAttempts_) {
        emit note(QStringLiteral("Reconnect attempt %1 failed: %2")
                      .arg(failed).arg(reason));
        attempt_ = failed + 1;
        schedule(attempt_);
        return;
    }
    const QString message = QStringLiteral(
        "Reconnect attempt %1 failed: %2. Giving up after %3 attempts; "
        "log this character in again from the Sessions window.")
        .arg(failed).arg(reason).arg(maxAttempts_);
    ++generation_;
    reset();
    emit note(message);
    emit gaveUp(message);
    emit completed(false, message);
}

void ReconnectController::onConnected() {
    userQuit_ = false;
    if (phase_ != Phase::Connecting) return;
    phase_ = Phase::Recovering;
    connectedSeen_ = true;
    emit note(QStringLiteral("Reconnect attempt %1 succeeded; waiting for the first room.")
                  .arg(attempt_));
    if (roomSeen_ && !recoveryStarted_) {
        recoveryStarted_ = true;
        emit recoveryRequested();
    }
}

void ReconnectController::onRoomObserved() {
    if (phase_ == Phase::Connecting) {
        // The login stream can deliver the room before the first prompt;
        // remember it and start recovery when the prompt arrives.
        roomSeen_ = true;
        return;
    }
    if (phase_ != Phase::Recovering || recoveryStarted_) return;
    roomSeen_ = true;
    recoveryStarted_ = true;
    emit note(QStringLiteral("First room known after reconnect; running reconnect-recovery."));
    emit recoveryRequested();
}

void ReconnectController::onRecoveryFinished(bool ok, const QString& error) {
    if (phase_ != Phase::Recovering) return;
    const bool hadMasterTrain = masterTrainWasRunning_;
    const bool restartMasterTrain = ok && hadMasterTrain;
    ++generation_;
    reset();
    if (ok) {
        emit note(restartMasterTrain
                      ? QStringLiteral("Reconnect recovery finished; restarting master-train.")
                      : QStringLiteral("Reconnect recovery finished."));
    } else {
        emit note(QStringLiteral(
            "Reconnect recovery FAILED: %1%2")
            .arg(error.isEmpty() ? QStringLiteral("(no error text)") : error)
            .arg(hadMasterTrain
                     ? QStringLiteral(" master-train was NOT restarted.")
                     : QString()));
    }
    if (restartMasterTrain) emit masterTrainRestartRequested();
    emit completed(ok, error);
}

void ReconnectController::cancel(const QString& reason) {
    if (phase_ == Phase::Idle) return;
    ++generation_;
    reset();
    emit note(QStringLiteral("Reconnect cancelled: %1").arg(reason));
    emit suppressed(reason);
}

void ReconnectController::reset() {
    phase_ = Phase::Idle;
    attempt_ = 0;
    masterTrainWasRunning_ = false;
    connectedSeen_ = false;
    roomSeen_ = false;
    recoveryStarted_ = false;
}

} // namespace GrayEngine
