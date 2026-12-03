#ifndef GRAYDR_ENGINE_WORKFLOWCLIENT_H
#define GRAYDR_ENGINE_WORKFLOWCLIENT_H

#include <QObject>

#include "workflowleases.h"
#include "workflowmessages.h"

namespace GrayEngine {

// Frontend-neutral, per-character workflow boundary exposed to script engines.
// Runtime adapters resolve the current script identity; callers cannot supply
// or impersonate another script owner.
class WorkflowClient : public QObject {
    Q_OBJECT

public:
    explicit WorkflowClient(QObject* parent = nullptr) : QObject(parent) {}
    ~WorkflowClient() override = default;

    virtual WorkflowLeaseAcquireResult acquire(QString resource,
                                                qint64 ttlMs) = 0;
    virtual bool renew(qint64 fencingToken, qint64 ttlMs) = 0;
    virtual bool release(qint64 fencingToken) = 0;
    virtual qint64 waitForLease(QString resource, qint64 leaseTtlMs,
                                qint64 waitTimeoutMs,
                                QString* error = nullptr) = 0;
    virtual bool cancelWait(qint64 waitId) = 0;
    virtual bool takeWaitResult(qint64 waitId,
                                WorkflowLeaseWaitResult* result) = 0;

    virtual WorkflowHandoffResult requestHandoff(
        qint64 fencingToken, QString targetCharacterId,
        qint64 requestTtlMs) = 0;
    virtual WorkflowHandoffResult acknowledgeHandoff(
        qint64 handoffId, qint64 leaseTtlMs) = 0;
    virtual WorkflowHandoffResult cancelHandoff(qint64 handoffId) = 0;
    virtual QList<WorkflowHandoff> pendingHandoffs() = 0;
    virtual bool handoffResult(qint64 handoffId,
                               WorkflowHandoffResult* result) const = 0;

    virtual WorkflowMessageSendResult sendMessage(
        QString targetCharacterId, QString text, qint64 ttlMs) = 0;
    // Addressed to the target character's RUNNING script of that name
    // (base name, case-insensitive) instead of whichever script started
    // last (Brachius 2026-09-21: an afk restart on Jang made afk the "active"
    // script and every handoff notice went to its mailbox unread). No such
    // script running = not sent. Clients without script-level routing
    // fall back to the character's active script.
    virtual WorkflowMessageSendResult sendMessageToScript(
        QString targetCharacterId, QString targetScriptName, QString text,
        qint64 ttlMs) {
        Q_UNUSED(targetScriptName);
        return sendMessage(std::move(targetCharacterId), std::move(text), ttlMs);
    }
    virtual bool takeNextMessage(WorkflowMessage* result) = 0;
    virtual QList<WorkflowMessage> takeAllMessages() = 0;
    virtual bool characterOnline(QString characterId) const {
        Q_UNUSED(characterId)
        return false;
    }

signals:
    void waitCompleted(qint64 waitId);
    void handoffRequested(qint64 handoffId);
    void handoffCompleted(qint64 handoffId);
    void messageAvailable(qint64 messageId);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_WORKFLOWCLIENT_H
