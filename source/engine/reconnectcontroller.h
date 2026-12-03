#ifndef GRAYDR_ENGINE_RECONNECTCONTROLLER_H
#define GRAYDR_ENGINE_RECONNECTCONTROLLER_H

#include <QList>
#include <QObject>
#include <QString>

#include <functional>

namespace GrayEngine {

// Automatic reconnect after a game disconnect (per character, opt-in).
//
// Frontend-neutral policy only: the frontend reports what happened
// (disconnect, user quit, shutdown, connected, first room, recovery
// result) and performs the requests this object emits (authenticate +
// reconnect, run the recovery activity, restart master-train). Timing
// is injected through a scheduler so tests drive it deterministically.
//
// Sequence for an unexpected drop with auto_reconnect on:
//   disconnect -> wait grace*1 -> attempt 1 -> (drop/fail) -> wait
//   grace*2 -> attempt 2 ... up to max attempts -> gaveUp.
//   connected (first prompt) + first room -> recoveryRequested ->
//   recovery ok and master-train was running at the drop ->
//   masterTrainRestartRequested.
class ReconnectController : public QObject {
    Q_OBJECT

public:
    // Invoked with a delay in milliseconds and the callback to run once
    // that delay has elapsed. The default uses QTimer::singleShot.
    using Scheduler = std::function<void(int delayMs, std::function<void()>)>;
    // Wall-clock milliseconds; the default reads the system clock.
    using Clock = std::function<qint64()>;

    enum class Phase { Idle, Waiting, Connecting, Recovering };

    explicit ReconnectController(QObject* parent = nullptr);

    void setScheduler(Scheduler scheduler);
    void setClock(Clock clock);
    // Settings are re-read by the frontend at every drop so Studio edits
    // apply to the next disconnect. reconnectsPerHour 0 = no limit.
    void configure(bool enabled, int graceSeconds, int maxAttempts,
                   int reconnectsPerHour = 0);

    bool enabled() const { return enabled_; }
    int graceSeconds() const { return graceSeconds_; }
    int maxAttempts() const { return maxAttempts_; }
    Phase phase() const { return phase_; }
    int attempt() const { return attempt_; }
    bool masterTrainWasRunning() const { return masterTrainWasRunning_; }
    // Backoff: grace, 2x grace, 3x grace, ...
    int delayMsForAttempt(int attempt) const;

    // The user asked to leave (typed quit/exit, menu Disconnect, Exit,
    // Close Session). The next drop is theirs and is never retried.
    void noteUserQuit();
    // Any other manual command clears a pending quit note: a "quit" the
    // game refused must not suppress a real drop minutes later.
    void noteUserCommand();
    // The application is shutting down: nothing reconnects, ever.
    void noteShutdown();
    bool shutdownNoted() const { return shutdown_; }
    bool userQuitNoted() const { return userQuit_; }

    // The game socket dropped. masterTrainRunning is the running-scripts
    // registry's answer at that moment.
    void onDisconnected(bool masterTrainRunning);
    // The frontend could not even start an attempt (authentication
    // failed, socket refused, launcher unavailable).
    void onAttemptFailed(const QString& reason);
    // The engine reached game-ready (first prompt) on the new link.
    void onConnected();
    // The first room after the reconnect is known.
    void onRoomObserved();
    // The reconnect-recovery activity finished.
    void onRecoveryFinished(bool ok, const QString& error);
    // Abandon any pending attempt (e.g. the character is already connected
    // in another window). A note explains why.
    void cancel(const QString& reason);

signals:
    // One plain line per attempt and outcome, for the window and the log.
    void note(QString line);
    void attemptScheduled(int attempt, int delayMs);
    void reconnectRequested(int attempt);
    void gaveUp(QString reason);
    void suppressed(QString reason);
    void recoveryRequested();
    void masterTrainRestartRequested();
    void completed(bool ok, QString error);

private:
    void schedule(int attempt);
    void fire(int attempt, quint64 generation);
    void scheduleNextOrGiveUp(const QString& reason);
    void reset();

    Scheduler scheduler_;
    Clock clock_;
    bool enabled_ = false;
    int graceSeconds_ = 45;
    int maxAttempts_ = 5;
    int reconnectsPerHour_ = 0;
    // When each reconnect of the last hour started (the per-hour limit).
    QList<qint64> recentReconnects_;
    Phase phase_ = Phase::Idle;
    int attempt_ = 0;
    bool masterTrainWasRunning_ = false;
    bool userQuit_ = false;
    bool shutdown_ = false;
    bool connectedSeen_ = false;
    bool roomSeen_ = false;
    bool recoveryStarted_ = false;
    quint64 generation_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RECONNECTCONTROLLER_H
