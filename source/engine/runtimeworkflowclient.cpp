#include "runtimeworkflowclient.h"

#include "characterruntime.h"
#include "commandrouter.h"
#include "enginesession.h"
#include "runtimecoordinator.h"

#include <QDateTime>

#include <utility>

namespace GrayEngine {

RuntimeWorkflowClient::RuntimeWorkflowClient(
        RuntimeCoordinator* coordinator, QString characterId, QObject* parent)
    : RuntimeWorkflowClient(coordinator, std::move(characterId), 0, parent) {}

RuntimeWorkflowClient::RuntimeWorkflowClient(
        RuntimeCoordinator* coordinator, QString characterId, qint64 scriptId,
        QObject* parent)
    : WorkflowClient(parent), coordinator_(coordinator),
      characterId_(std::move(characterId)), scriptId_(scriptId) {
    WorkflowLeaseRegistry* leases = coordinator_->workflowLeases();
    connect(leases, &WorkflowLeaseRegistry::waitCompleted, this,
            [this, leases](qint64 waitId) {
        WorkflowLeaseWaitResult result;
        if (leases->completedWaitResult(waitId, &result)
                && result.owner == activeOwner())
            emit waitCompleted(waitId);
    });
    connect(leases, &WorkflowLeaseRegistry::handoffRequested, this,
            [this, leases](qint64 handoffId) {
        WorkflowHandoff handoff;
        if (leases->pendingHandoff(handoffId, &handoff)
                && handoff.targetOwner == activeOwner())
            emit handoffRequested(handoffId);
    });
    connect(leases, &WorkflowLeaseRegistry::handoffCompleted, this,
            [this, leases](qint64 handoffId) {
        WorkflowHandoffResult result;
        const WorkflowOwnerIdentity owner = activeOwner();
        if (owner.isValid()
                && leases->completedHandoffResult(handoffId, &result)
                && (result.sourceOwner == owner || result.targetOwner == owner))
            emit handoffCompleted(handoffId);
    });
    WorkflowMessageRegistry* messages = coordinator_->workflowMessages();
    connect(messages, &WorkflowMessageRegistry::messageAvailable, this,
            [this, messages](qint64 messageId) {
        WorkflowMessage message;
        if (messages->pendingMessage(messageId, &message)
                && message.targetOwner == activeOwner())
            emit messageAvailable(messageId);
    });
}

WorkflowLeaseAcquireResult RuntimeWorkflowClient::acquire(
        QString resource, qint64 ttlMs) {
    return coordinator_->workflowLeases()->acquire(
        std::move(resource), activeOwner(), QDateTime::currentMSecsSinceEpoch(),
        ttlMs);
}

bool RuntimeWorkflowClient::renew(qint64 fencingToken, qint64 ttlMs) {
    return coordinator_->workflowLeases()->renew(
        fencingToken, activeOwner(), QDateTime::currentMSecsSinceEpoch(), ttlMs);
}

bool RuntimeWorkflowClient::release(qint64 fencingToken) {
    return coordinator_->workflowLeases()->release(
        fencingToken, activeOwner(), QDateTime::currentMSecsSinceEpoch());
}

qint64 RuntimeWorkflowClient::waitForLease(
        QString resource, qint64 leaseTtlMs, qint64 waitTimeoutMs,
        QString* error) {
    return coordinator_->workflowLeases()->waitForLease(
        std::move(resource), activeOwner(), QDateTime::currentMSecsSinceEpoch(),
        leaseTtlMs, waitTimeoutMs, error);
}

bool RuntimeWorkflowClient::cancelWait(qint64 waitId) {
    return coordinator_->workflowLeases()->cancelWait(waitId, activeOwner());
}

bool RuntimeWorkflowClient::takeWaitResult(
        qint64 waitId, WorkflowLeaseWaitResult* result) {
    WorkflowLeaseRegistry* leases = coordinator_->workflowLeases();
    WorkflowLeaseWaitResult retained;
    if (!leases->completedWaitResult(waitId, &retained)
            || retained.owner != activeOwner())
        return false;
    return leases->takeWaitResult(waitId, result);
}

WorkflowHandoffResult RuntimeWorkflowClient::requestHandoff(
        qint64 fencingToken, QString targetCharacterId,
        qint64 requestTtlMs) {
    CharacterRuntime* source = coordinator_->character(characterId_);
    CharacterRuntime* target = coordinator_->character(targetCharacterId);
    if (source == nullptr || target == nullptr) return {};
    return coordinator_->requestWorkflowHandoff(
        characterId_, scriptId_, fencingToken,
        std::move(targetCharacterId), target->session()->activeScriptId(),
        requestTtlMs);
}

WorkflowHandoffResult RuntimeWorkflowClient::acknowledgeHandoff(
        qint64 handoffId, qint64 leaseTtlMs) {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->acknowledgeWorkflowHandoff(
        characterId_, scriptId_, handoffId,
        leaseTtlMs);
}

WorkflowHandoffResult RuntimeWorkflowClient::cancelHandoff(qint64 handoffId) {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->cancelWorkflowHandoff(
        characterId_, scriptId_, handoffId);
}

QList<WorkflowHandoff> RuntimeWorkflowClient::pendingHandoffs() {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->pendingWorkflowHandoffs(
        characterId_, scriptId_);
}

bool RuntimeWorkflowClient::handoffResult(
        qint64 handoffId, WorkflowHandoffResult* result) const {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    return runtime != nullptr && coordinator_->workflowHandoffResult(
        characterId_, scriptId_, handoffId, result);
}

WorkflowMessageSendResult RuntimeWorkflowClient::sendMessage(
        QString targetCharacterId, QString text, qint64 ttlMs) {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->sendWorkflowMessage(
        characterId_, scriptId_,
        std::move(targetCharacterId), std::move(text), ttlMs);
}

WorkflowMessageSendResult RuntimeWorkflowClient::sendMessageToScript(
        QString targetCharacterId, QString targetScriptName, QString text,
        qint64 ttlMs) {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->sendWorkflowMessageToScript(
        characterId_, scriptId_, std::move(targetCharacterId),
        std::move(targetScriptName), std::move(text), ttlMs);
}

bool RuntimeWorkflowClient::takeNextMessage(WorkflowMessage* result) {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    return runtime != nullptr && coordinator_->takeNextWorkflowMessage(
        characterId_, scriptId_, result);
}

QList<WorkflowMessage> RuntimeWorkflowClient::takeAllMessages() {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->takeAllWorkflowMessages(
        characterId_, scriptId_);
}

bool RuntimeWorkflowClient::characterOnline(QString characterId) const {
    CharacterRuntime* runtime = coordinator_ == nullptr
        ? nullptr : coordinator_->character(std::move(characterId));
    return runtime != nullptr && runtime->router()->isConnected();
}

WorkflowOwnerIdentity RuntimeWorkflowClient::activeOwner() const {
    CharacterRuntime* runtime = coordinator_->character(characterId_);
    if (runtime == nullptr) return {};
    return coordinator_->workflowOwner(
        characterId_, scriptId_ == 0
            ? runtime->session()->activeScriptId() : scriptId_);
}

} // namespace GrayEngine
