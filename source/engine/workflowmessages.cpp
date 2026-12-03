#include "workflowmessages.h"

#include <utility>

namespace GrayEngine {

WorkflowMessageRegistry::WorkflowMessageRegistry(QObject* parent)
    : QObject(parent) {
}

WorkflowMessageSendResult WorkflowMessageRegistry::sendMessage(
        QString text, WorkflowOwnerIdentity sourceOwner,
        WorkflowOwnerIdentity targetOwner, qint64 nowMs, qint64 ttlMs) {
    WorkflowMessage message;
    message.sourceOwner = std::move(sourceOwner);
    message.targetOwner = std::move(targetOwner);
    message.text = std::move(text);
    message.sentAtMs = nowMs;

    if (!validOwner(message.sourceOwner) ||
            !validOwner(message.targetOwner) ||
            message.sourceOwner == message.targetOwner ||
            message.text.trimmed().isEmpty() ||
            message.text.size() > maximumTextLength() ||
            !validTtl(ttlMs)) {
        return sendResult(message, WorkflowMessageReason::InvalidRequest);
    }

    evaluate(nowMs);
    if (pendingMessages_.size() >= maximumPendingCount()) {
        return sendResult(message, WorkflowMessageReason::Capacity);
    }

    message.messageId = ++nextMessageId_;
    message.expiresAtMs = nowMs + ttlMs;
    pendingMessages_.insert(message.messageId, message);
    emit messageAvailable(message.messageId);
    return sendResult(message, WorkflowMessageReason::Sent);
}

bool WorkflowMessageRegistry::pendingMessage(
        qint64 messageId, WorkflowMessage* result) const {
    const auto found = pendingMessages_.constFind(messageId);
    if (found == pendingMessages_.constEnd()) return false;
    if (result) *result = found.value();
    return true;
}

QList<WorkflowMessage> WorkflowMessageRegistry::pendingForTarget(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs) {
    evaluate(nowMs);
    QList<WorkflowMessage> result;
    for (auto message = pendingMessages_.constBegin();
         message != pendingMessages_.constEnd(); ++message) {
        if (message.value().targetOwner == targetOwner) {
            result.append(message.value());
        }
    }
    return result;
}

bool WorkflowMessageRegistry::takeNext(
        const WorkflowOwnerIdentity& targetOwner,
        qint64 nowMs, WorkflowMessage* result) {
    evaluate(nowMs);
    for (auto message = pendingMessages_.begin();
         message != pendingMessages_.end(); ++message) {
        if (message.value().targetOwner != targetOwner) continue;
        if (result) *result = message.value();
        pendingMessages_.erase(message);
        return true;
    }
    return false;
}

QList<WorkflowMessage> WorkflowMessageRegistry::takeAll(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs) {
    evaluate(nowMs);
    QList<WorkflowMessage> result;
    for (auto message = pendingMessages_.begin();
         message != pendingMessages_.end();) {
        if (message.value().targetOwner != targetOwner) {
            ++message;
            continue;
        }
        result.append(message.value());
        message = pendingMessages_.erase(message);
    }
    return result;
}

int WorkflowMessageRegistry::ownerEnded(
        const WorkflowOwnerIdentity& owner, qint64 nowMs) {
    evaluate(nowMs);
    int removed = 0;
    for (auto message = pendingMessages_.begin();
         message != pendingMessages_.end();) {
        if (message.value().targetOwner != owner) {
            ++message;
            continue;
        }
        message = pendingMessages_.erase(message);
        ++removed;
    }
    return removed;
}

void WorkflowMessageRegistry::evaluate(qint64 nowMs) {
    for (auto message = pendingMessages_.begin();
         message != pendingMessages_.end();) {
        if (message.value().expiresAtMs > nowMs) {
            ++message;
            continue;
        }
        message = pendingMessages_.erase(message);
    }
}

int WorkflowMessageRegistry::pendingCount() const {
    return pendingMessages_.size();
}

QList<WorkflowMessage> WorkflowMessageRegistry::pendingMessagesSnapshot(
        qint64 nowMs) {
    evaluate(nowMs);
    return pendingMessages_.values();
}

bool WorkflowMessageRegistry::validOwner(
        const WorkflowOwnerIdentity& owner) {
    return owner.isValid();
}

bool WorkflowMessageRegistry::validTtl(qint64 ttlMs) {
    return ttlMs > 0 && ttlMs <= maximumTtlMs();
}

WorkflowMessageSendResult WorkflowMessageRegistry::sendResult(
        const WorkflowMessage& message, WorkflowMessageReason reason) {
    WorkflowMessageSendResult result;
    result.reason = reason;
    result.messageId = message.messageId;
    result.sourceOwner = message.sourceOwner;
    result.targetOwner = message.targetOwner;
    result.text = message.text;
    result.sentAtMs = message.sentAtMs;
    result.expiresAtMs = message.expiresAtMs;
    return result;
}

} // namespace GrayEngine
