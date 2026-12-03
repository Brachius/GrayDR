#ifndef GRAYDR_ENGINE_RUNTIMEWORKFLOWCLIENT_H
#define GRAYDR_ENGINE_RUNTIMEWORKFLOWCLIENT_H

#include "workflowclient.h"

namespace GrayEngine {

class RuntimeCoordinator;

class RuntimeWorkflowClient : public WorkflowClient {
    Q_OBJECT

public:
    RuntimeWorkflowClient(RuntimeCoordinator* coordinator, QString characterId,
                          QObject* parent = nullptr);
    RuntimeWorkflowClient(RuntimeCoordinator* coordinator, QString characterId,
                          qint64 scriptId, QObject* parent = nullptr);

    WorkflowLeaseAcquireResult acquire(QString resource,
                                        qint64 ttlMs) override;
    bool renew(qint64 fencingToken, qint64 ttlMs) override;
    bool release(qint64 fencingToken) override;
    qint64 waitForLease(QString resource, qint64 leaseTtlMs,
                        qint64 waitTimeoutMs,
                        QString* error = nullptr) override;
    bool cancelWait(qint64 waitId) override;
    bool takeWaitResult(qint64 waitId,
                        WorkflowLeaseWaitResult* result) override;

    WorkflowHandoffResult requestHandoff(
        qint64 fencingToken, QString targetCharacterId,
        qint64 requestTtlMs) override;
    WorkflowHandoffResult acknowledgeHandoff(
        qint64 handoffId, qint64 leaseTtlMs) override;
    WorkflowHandoffResult cancelHandoff(qint64 handoffId) override;
    QList<WorkflowHandoff> pendingHandoffs() override;
    bool handoffResult(qint64 handoffId,
                       WorkflowHandoffResult* result) const override;

    WorkflowMessageSendResult sendMessage(
        QString targetCharacterId, QString text, qint64 ttlMs) override;
    WorkflowMessageSendResult sendMessageToScript(
        QString targetCharacterId, QString targetScriptName, QString text,
        qint64 ttlMs) override;
    bool takeNextMessage(WorkflowMessage* result) override;
    QList<WorkflowMessage> takeAllMessages() override;
    bool characterOnline(QString characterId) const override;

private:
    WorkflowOwnerIdentity activeOwner() const;

    RuntimeCoordinator* coordinator_ = nullptr;
    QString characterId_;
    qint64 scriptId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RUNTIMEWORKFLOWCLIENT_H
