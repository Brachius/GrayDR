#include "scriptsupervisor.h"

#include <utility>

namespace GrayEngine {

ScriptSupervisor::ScriptSupervisor(CommandRouter* router, ResourceLeaseManager* leases)
    : router_(router), leases_(leases) {
    Q_ASSERT(router_ != nullptr);
    Q_ASSERT(leases_ != nullptr);
}

ScriptRecord ScriptSupervisor::start(QString name, CommandPriority priority, qint64 nowMs) {
    if (name.isEmpty()) return {};
    ScriptRecord script;
    script.id = ++nextScriptId_;
    script.name = std::move(name);
    script.owner = QStringLiteral("script:%1").arg(script.id);
    script.cancellationContext = script.owner;
    script.priority = priority;
    script.state = ScriptLifecycleState::Running;
    script.startedAtMs = nowMs;
    records_.insert(script.id, script);
    return script;
}

bool ScriptSupervisor::stop(qint64 scriptId, qint64 nowMs) {
    return terminate(scriptId, ScriptLifecycleState::Stopped, QString(), nowMs);
}

bool ScriptSupervisor::finish(qint64 scriptId, bool success, QString error, qint64 nowMs) {
    return terminate(scriptId,
                     success ? ScriptLifecycleState::Finished : ScriptLifecycleState::Failed,
                     std::move(error), nowMs);
}

ScriptRecord ScriptSupervisor::record(qint64 scriptId) const {
    return records_.value(scriptId);
}

QList<ScriptRecord> ScriptSupervisor::records() const {
    return records_.values();
}

bool ScriptSupervisor::running(qint64 scriptId) const {
    return records_.value(scriptId).state == ScriptLifecycleState::Running;
}

CommandIntent ScriptSupervisor::commandIntent(qint64 scriptId, QString text,
                                               CommandClass commandClass,
                                               CommandCompletionPolicy completionPolicy,
                                               qint64 leaseToken) const {
    CommandIntent intent;
    const ScriptRecord script = records_.value(scriptId);
    if (script.state != ScriptLifecycleState::Running) return intent;
    intent.text = std::move(text);
    intent.source = CommandSource::Script;
    intent.owner = script.owner;
    intent.cancellationContext = script.cancellationContext;
    intent.priority = script.priority;
    intent.commandClass = commandClass;
    intent.completionPolicy = completionPolicy;
    intent.leaseToken = leaseToken;
    return intent;
}

LeaseAcquireResult ScriptSupervisor::acquire(qint64 scriptId, CommandResource resource,
                                              qint64 nowMs, qint64 ttlMs) {
    const ScriptRecord script = records_.value(scriptId);
    if (script.state != ScriptLifecycleState::Running) return {};
    return leases_->acquire(resource, script.owner, nowMs, ttlMs);
}

qint64 ScriptSupervisor::requestHandoff(qint64 scriptId, qint64 leaseToken,
                                        qint64 targetScriptId, qint64 nowMs,
                                        qint64 ttlMs) {
    const ScriptRecord script = records_.value(scriptId);
    const ScriptRecord target = records_.value(targetScriptId);
    if (script.state != ScriptLifecycleState::Running
            || target.state != ScriptLifecycleState::Running) return 0;
    return leases_->requestHandoff(leaseToken, script.owner, target.owner, nowMs, ttlMs);
}

LeaseAcquireResult ScriptSupervisor::acknowledgeHandoff(qint64 scriptId,
                                                         qint64 handoffId,
                                                         qint64 nowMs,
                                                         qint64 ttlMs) {
    const ScriptRecord script = records_.value(scriptId);
    if (script.state != ScriptLifecycleState::Running) return {};
    return leases_->acknowledgeHandoff(handoffId, script.owner, nowMs, ttlMs);
}

bool ScriptSupervisor::terminate(qint64 scriptId, ScriptLifecycleState state,
                                 QString error, qint64 nowMs) {
    const auto iterator = records_.find(scriptId);
    if (iterator == records_.end() || iterator->state != ScriptLifecycleState::Running)
        return false;
    // A successful script is allowed to enqueue a final general command and
    // return. Failure and explicit stop are cancellation boundaries; normal
    // completion is not. Leased/classified commands still cannot dispatch
    // after completion because releasing the owner invalidates their token.
    if (state != ScriptLifecycleState::Finished)
        router_->cancelContext(iterator->cancellationContext);
    leases_->releaseOwner(iterator->owner);
    iterator->state = state;
    iterator->finishedAtMs = nowMs;
    iterator->error = std::move(error);
    pruneCompletedHistory();
    return true;
}

void ScriptSupervisor::pruneCompletedHistory() {
    int completed = 0;
    for (const ScriptRecord& record : records_) {
        if (record.state != ScriptLifecycleState::Running) ++completed;
    }

    while (completed > completedHistoryLimit()) {
        auto iterator = records_.begin();
        while (iterator != records_.end()
               && iterator->state == ScriptLifecycleState::Running) {
            ++iterator;
        }
        if (iterator == records_.end()) return;
        records_.erase(iterator);
        --completed;
    }
}

} // namespace GrayEngine
