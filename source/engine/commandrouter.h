#ifndef GRAYDR_ENGINE_COMMANDROUTER_H
#define GRAYDR_ENGINE_COMMANDROUTER_H

#include <QObject>
#include <QList>
#include <QString>
#include <QTimer>

#include "resourceleases.h"

namespace GrayEngine {

class SessionState;

enum class CommandSource {
    Manual,
    Script,
    Control
};

enum class CommandRoundtimePolicy {
    Respect,
    Ignore
};

enum class CommandConnectionPolicy {
    Queue,
    Reject
};

enum class CommandClass {
    General,
    Movement,
    Combat,
    Hands,
    Inventory,
    SpellPreparation
};

enum class CommandPriority {
    Background = 0,
    Normal = 100,
    Foreground = 200,
    Urgent = 300
};

enum class CommandCompletionPolicy {
    Immediate,
    Prompt,
    Response
};

struct CommandIntent {
    QString text;
    CommandSource source = CommandSource::Manual;
    QString owner;
    CommandRoundtimePolicy roundtimePolicy = CommandRoundtimePolicy::Respect;
    CommandConnectionPolicy connectionPolicy = CommandConnectionPolicy::Queue;
    CommandClass commandClass = CommandClass::General;
    CommandPriority priority = CommandPriority::Normal;
    CommandCompletionPolicy completionPolicy = CommandCompletionPolicy::Immediate;
    bool allowPipelinedDispatch = false;
    QString cancellationContext;
    qint64 leaseToken = 0;
    bool allowEmpty = false;
    // Dispatch even while another command holds the response lane. Only
    // for a command that IS the lane holder resent after a roundtime
    // rebuff; it completes immediately and never displaces the holder.
    bool bypassActiveLane = false;
    // A command resent after a posture refusal: dispatch only once the
    // IconSTANDING indicator shows (the engine's `stand` went ahead of it).
    bool holdUntilStanding = false;
};

struct QueuedCommand {
    qint64 id = 0;
    QString text;
    CommandSource source = CommandSource::Manual;
    QString owner;
    CommandRoundtimePolicy roundtimePolicy = CommandRoundtimePolicy::Respect;
    CommandConnectionPolicy connectionPolicy = CommandConnectionPolicy::Queue;
    CommandClass commandClass = CommandClass::General;
    CommandPriority priority = CommandPriority::Normal;
    CommandCompletionPolicy completionPolicy = CommandCompletionPolicy::Immediate;
    bool allowPipelinedDispatch = false;
    QString cancellationContext;
    qint64 leaseToken = 0;
    bool allowEmpty = false;
    bool bypassActiveLane = false;
    bool holdUntilStanding = false;
};

class CommandRouter : public QObject {
    Q_OBJECT

public:
    explicit CommandRouter(QObject* parent = nullptr);

    qint64 submit(QString text, CommandSource source);
    qint64 submit(CommandIntent intent);
    bool hasPending() const;
    int pendingCount() const;
    bool isConnected() const;
    QueuedCommand takeNext();
    QueuedCommand takeReady();
    bool cancel(qint64 commandId);
    int cancelContext(QString cancellationContext);
    bool complete(qint64 commandId);
    bool canDispatch();
    bool waitingForCompletion() const;
    QString lastRejection() const;
    QueuedCommand activeCommand() const;
    QList<QueuedCommand> pendingCommands() const;
    void setLeaseManager(ResourceLeaseManager* leaseManager);
    void setSessionState(const SessionState* sessionState);
    void clear();

public slots:
    void markConnected();
    void markDisconnected();
    void notifyPrompt();

signals:
    void commandQueued(QString text, int source);
    void dispatchAvailable();

private:
    static CommandResource requiredResource(CommandClass commandClass);
    bool hasValidLease(const QueuedCommand& command);
    void activate(const QueuedCommand& command);
    void clearActive();
    void armRoundtimeTimer(int milliseconds);

    QList<QueuedCommand> pending_;
    QueuedCommand active_;
    bool hasActive_ = false;
    ResourceLeaseManager* leaseManager_ = nullptr;
    const SessionState* sessionState_ = nullptr;
    QString lastRejection_;
    bool connected_ = false;
    QTimer* roundtimeTimer_ = nullptr;
    qint64 nextCommandId_ = 0;
    // One CLOCK line per blocker hold (stunned / webbed / not standing),
    // not per poll.
    QString blockerHold_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_COMMANDROUTER_H
