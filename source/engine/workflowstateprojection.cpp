#include "workflowstateprojection.h"

#include "workflowleases.h"
#include "workflowmessages.h"

#include <QJsonArray>

namespace GrayEngine {

namespace {

QJsonObject ownerObject(const WorkflowOwnerIdentity& owner) {
    if (!owner.isValid()) return {};
    return QJsonObject{
        {QStringLiteral("character_id"), owner.characterId},
        {QStringLiteral("session_generation"),
         static_cast<double>(owner.sessionGeneration)},
        {QStringLiteral("script_id"), static_cast<double>(owner.scriptId)},
        {QStringLiteral("script_name"), owner.scriptName},
        {QStringLiteral("key"), owner.key()}
    };
}

} // namespace

QJsonObject WorkflowStateProjection::toJson(
        WorkflowLeaseRegistry& leases, WorkflowMessageRegistry& messages,
        qint64 nowMs) {
    const QList<WorkflowLeaseWait> waits = leases.pendingWaitsSnapshot(nowMs);
    const QList<WorkflowHandoff> handoffs =
        leases.pendingHandoffsSnapshot(nowMs);
    const QList<WorkflowLease> activeLeases = leases.activeLeases(nowMs);
    const QList<WorkflowMessage> queuedMessages =
        messages.pendingMessagesSnapshot(nowMs);

    QJsonArray leaseArray;
    for (const WorkflowLease& lease : activeLeases) {
        leaseArray.append(QJsonObject{
            {QStringLiteral("resource"), lease.resource},
            {QStringLiteral("fencing_token"),
             static_cast<double>(lease.fencingToken)},
            {QStringLiteral("owner"), ownerObject(lease.owner)},
            {QStringLiteral("expires_at_ms"),
             static_cast<double>(lease.expiresAtMs)}
        });
    }

    QJsonArray waitArray;
    for (const WorkflowLeaseWait& wait : waits) {
        waitArray.append(QJsonObject{
            {QStringLiteral("wait_id"), static_cast<double>(wait.waitId)},
            {QStringLiteral("resource"), wait.resource},
            {QStringLiteral("owner"), ownerObject(wait.owner)},
            {QStringLiteral("lease_ttl_ms"),
             static_cast<double>(wait.leaseTtlMs)},
            {QStringLiteral("deadline_ms"),
             static_cast<double>(wait.deadlineMs)},
            {QStringLiteral("blocking_owner"),
             ownerObject(wait.blockingOwner)},
            {QStringLiteral("blocking_expires_at_ms"),
             static_cast<double>(wait.blockingExpiresAtMs)}
        });
    }

    QJsonArray handoffArray;
    for (const WorkflowHandoff& handoff : handoffs) {
        handoffArray.append(QJsonObject{
            {QStringLiteral("handoff_id"),
             static_cast<double>(handoff.handoffId)},
            {QStringLiteral("resource"), handoff.resource},
            {QStringLiteral("source_fencing_token"),
             static_cast<double>(handoff.sourceFencingToken)},
            {QStringLiteral("source_owner"), ownerObject(handoff.sourceOwner)},
            {QStringLiteral("target_owner"), ownerObject(handoff.targetOwner)},
            {QStringLiteral("request_expires_at_ms"),
             static_cast<double>(handoff.requestExpiresAtMs)}
        });
    }

    QJsonArray messageArray;
    for (const WorkflowMessage& message : queuedMessages) {
        messageArray.append(QJsonObject{
            {QStringLiteral("message_id"),
             static_cast<double>(message.messageId)},
            {QStringLiteral("source_owner"), ownerObject(message.sourceOwner)},
            {QStringLiteral("target_owner"), ownerObject(message.targetOwner)},
            {QStringLiteral("text"), message.text},
            {QStringLiteral("sent_at_ms"),
             static_cast<double>(message.sentAtMs)},
            {QStringLiteral("expires_at_ms"),
             static_cast<double>(message.expiresAtMs)}
        });
    }

    const QJsonObject counts{
        {QStringLiteral("active_leases"), leaseArray.size()},
        {QStringLiteral("pending_waits"), waitArray.size()},
        {QStringLiteral("completed_waits"), leases.completedWaitCount()},
        {QStringLiteral("pending_handoffs"), handoffArray.size()},
        {QStringLiteral("completed_handoffs"), leases.completedHandoffCount()},
        {QStringLiteral("pending_messages"), messageArray.size()}
    };

    return QJsonObject{
        {QStringLiteral("schema_version"), schemaVersion()},
        {QStringLiteral("observed_at_ms"), static_cast<double>(nowMs)},
        {QStringLiteral("counts"), counts},
        {QStringLiteral("active_leases"), leaseArray},
        {QStringLiteral("pending_waits"), waitArray},
        {QStringLiteral("pending_handoffs"), handoffArray},
        {QStringLiteral("pending_messages"), messageArray}
    };
}

} // namespace GrayEngine
