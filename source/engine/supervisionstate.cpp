#include "supervisionstate.h"

#include <QJsonArray>

#include "commandrouter.h"
#include "cooperativetasks.h"
#include "resourceleases.h"
#include "scriptsupervisor.h"

namespace {

QString commandClassName(GrayEngine::CommandClass value) {
    switch (value) {
    case GrayEngine::CommandClass::General: return QStringLiteral("general");
    case GrayEngine::CommandClass::Movement: return QStringLiteral("movement");
    case GrayEngine::CommandClass::Combat: return QStringLiteral("combat");
    case GrayEngine::CommandClass::Hands: return QStringLiteral("hands");
    case GrayEngine::CommandClass::Inventory: return QStringLiteral("inventory");
    case GrayEngine::CommandClass::SpellPreparation:
        return QStringLiteral("spell_preparation");
    }
    return QStringLiteral("unknown");
}

QString priorityName(GrayEngine::CommandPriority value) {
    switch (value) {
    case GrayEngine::CommandPriority::Background: return QStringLiteral("background");
    case GrayEngine::CommandPriority::Normal: return QStringLiteral("normal");
    case GrayEngine::CommandPriority::Foreground: return QStringLiteral("foreground");
    case GrayEngine::CommandPriority::Urgent: return QStringLiteral("urgent");
    }
    return QStringLiteral("unknown");
}

QString completionName(GrayEngine::CommandCompletionPolicy value) {
    switch (value) {
    case GrayEngine::CommandCompletionPolicy::Immediate: return QStringLiteral("immediate");
    case GrayEngine::CommandCompletionPolicy::Prompt: return QStringLiteral("prompt");
    case GrayEngine::CommandCompletionPolicy::Response: return QStringLiteral("response");
    }
    return QStringLiteral("unknown");
}

QString lifecycleName(GrayEngine::ScriptLifecycleState value) {
    switch (value) {
    case GrayEngine::ScriptLifecycleState::Running: return QStringLiteral("running");
    case GrayEngine::ScriptLifecycleState::Finished: return QStringLiteral("finished");
    case GrayEngine::ScriptLifecycleState::Failed: return QStringLiteral("failed");
    case GrayEngine::ScriptLifecycleState::Stopped: return QStringLiteral("stopped");
    case GrayEngine::ScriptLifecycleState::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

QJsonObject commandJson(const GrayEngine::QueuedCommand& command) {
    QJsonObject object;
    object.insert(QStringLiteral("id"), static_cast<double>(command.id));
    object.insert(QStringLiteral("owner"), command.owner);
    object.insert(QStringLiteral("class"), commandClassName(command.commandClass));
    object.insert(QStringLiteral("priority"), priorityName(command.priority));
    object.insert(QStringLiteral("completion"), completionName(command.completionPolicy));
    object.insert(QStringLiteral("cancellation_context"), command.cancellationContext);
    object.insert(QStringLiteral("lease_token"), static_cast<double>(command.leaseToken));
    return object;
}

} // namespace

namespace GrayEngine {

QJsonObject SupervisionStateProjection::toJson(qint64 activeScriptId,
                                                const ScriptSupervisor& scripts,
                                                const CooperativeTaskOrchestrator& tasks,
                                                ResourceLeaseManager& leases,
                                                const CommandRouter& router,
                                                qint64 nowMs) {
    QJsonObject object;
    object.insert(QStringLiteral("schema_version"), SupervisionStateSchemaVersion);
    object.insert(QStringLiteral("active_script_id"), static_cast<double>(activeScriptId));

    QJsonArray scriptArray;
    for (const ScriptRecord& script : scripts.records()) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), static_cast<double>(script.id));
        item.insert(QStringLiteral("name"), script.name);
        item.insert(QStringLiteral("owner"), script.owner);
        item.insert(QStringLiteral("cancellation_context"), script.cancellationContext);
        item.insert(QStringLiteral("priority"), priorityName(script.priority));
        item.insert(QStringLiteral("state"), lifecycleName(script.state));
        item.insert(QStringLiteral("started_at_ms"), static_cast<double>(script.startedAtMs));
        item.insert(QStringLiteral("finished_at_ms"), static_cast<double>(script.finishedAtMs));
        item.insert(QStringLiteral("error"), script.error);
        item.insert(QStringLiteral("active_task_id"),
                    static_cast<double>(tasks.current(script.owner).id));
        scriptArray.append(item);
    }
    object.insert(QStringLiteral("scripts"), scriptArray);

    QJsonArray taskArray;
    for (const CooperativeTaskRecord& task : tasks.records()) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), static_cast<double>(task.id));
        item.insert(QStringLiteral("owner"), task.owner);
        item.insert(QStringLiteral("name"), task.name);
        item.insert(QStringLiteral("after_interrupt"),
                    cooperativeTaskPolicyName(task.policy));
        item.insert(QStringLiteral("state"), cooperativeTaskStateName(task.state));
        item.insert(QStringLiteral("started_at_ms"),
                    static_cast<double>(task.startedAtMs));
        item.insert(QStringLiteral("updated_at_ms"),
                    static_cast<double>(task.updatedAtMs));
        item.insert(QStringLiteral("finished_at_ms"),
                    static_cast<double>(task.finishedAtMs));
        item.insert(QStringLiteral("interrupt_requested_at_ms"),
                    static_cast<double>(task.interruptRequestedAtMs));
        item.insert(QStringLiteral("interrupt_reason"), task.interruptReason);
        item.insert(QStringLiteral("last_checkpoint"), task.lastCheckpoint);
        item.insert(QStringLiteral("error"), task.error);
        taskArray.append(item);
    }
    object.insert(QStringLiteral("tasks"), taskArray);

    QJsonArray leaseArray;
    for (const ResourceLease& lease : leases.activeLeases(nowMs)) {
        QJsonObject item;
        item.insert(QStringLiteral("token"), static_cast<double>(lease.token));
        item.insert(QStringLiteral("resource"), commandResourceName(lease.resource));
        item.insert(QStringLiteral("owner"), lease.owner);
        item.insert(QStringLiteral("expires_at_ms"), static_cast<double>(lease.expiresAtMs));
        leaseArray.append(item);
    }
    object.insert(QStringLiteral("leases"), leaseArray);

    QJsonObject lane;
    lane.insert(QStringLiteral("waiting_for_completion"), router.waitingForCompletion());
    lane.insert(QStringLiteral("pending_count"), router.pendingCount());
    lane.insert(QStringLiteral("last_rejection"), router.lastRejection());
    const QueuedCommand active = router.activeCommand();
    lane.insert(QStringLiteral("active"), active.id > 0
                    ? QJsonValue(commandJson(active)) : QJsonValue(QJsonValue::Null));
    QJsonArray pending;
    for (const QueuedCommand& command : router.pendingCommands())
        pending.append(commandJson(command));
    lane.insert(QStringLiteral("pending"), pending);
    object.insert(QStringLiteral("lane"), lane);
    return object;
}

} // namespace GrayEngine
