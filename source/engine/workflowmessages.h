#ifndef GRAYDR_ENGINE_WORKFLOWMESSAGES_H
#define GRAYDR_ENGINE_WORKFLOWMESSAGES_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

#include "workflowleases.h"

namespace GrayEngine {

enum class WorkflowMessageReason {
    Sent,
    InvalidRequest,
    Capacity
};

struct WorkflowMessage {
    qint64 messageId = 0;
    WorkflowOwnerIdentity sourceOwner;
    WorkflowOwnerIdentity targetOwner;
    QString text;
    qint64 sentAtMs = 0;
    qint64 expiresAtMs = 0;
};

struct WorkflowMessageSendResult {
    WorkflowMessageReason reason = WorkflowMessageReason::InvalidRequest;
    qint64 messageId = 0;
    WorkflowOwnerIdentity sourceOwner;
    WorkflowOwnerIdentity targetOwner;
    QString text;
    qint64 sentAtMs = 0;
    qint64 expiresAtMs = 0;
};

class WorkflowMessageRegistry : public QObject {
    Q_OBJECT

public:
    explicit WorkflowMessageRegistry(QObject* parent = nullptr);

    static int maximumTextLength() { return 1024; }
    static int maximumPendingCount() { return 1024; }
    static qint64 maximumTtlMs() { return 3600000; }

    WorkflowMessageSendResult sendMessage(
        QString text, WorkflowOwnerIdentity sourceOwner,
        WorkflowOwnerIdentity targetOwner, qint64 nowMs, qint64 ttlMs);
    bool pendingMessage(qint64 messageId, WorkflowMessage* result) const;
    QList<WorkflowMessage> pendingForTarget(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs);
    bool takeNext(const WorkflowOwnerIdentity& targetOwner,
                  qint64 nowMs, WorkflowMessage* result);
    QList<WorkflowMessage> takeAll(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs);
    int ownerEnded(const WorkflowOwnerIdentity& owner, qint64 nowMs);
    void evaluate(qint64 nowMs);
    int pendingCount() const;
    QList<WorkflowMessage> pendingMessagesSnapshot(qint64 nowMs);

signals:
    void messageAvailable(qint64 messageId);

private:
    static bool validOwner(const WorkflowOwnerIdentity& owner);
    static bool validTtl(qint64 ttlMs);
    static WorkflowMessageSendResult sendResult(
        const WorkflowMessage& message, WorkflowMessageReason reason);

    QMap<qint64, WorkflowMessage> pendingMessages_;
    qint64 nextMessageId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_WORKFLOWMESSAGES_H
