#include "cooperativetasks.h"

#include <utility>

namespace GrayEngine {

QString cooperativeTaskPolicyName(CooperativeTaskPolicy policy) {
    switch (policy) {
    case CooperativeTaskPolicy::FinishCurrent: return QStringLiteral("finish_current");
    case CooperativeTaskPolicy::Resume: return QStringLiteral("resume");
    case CooperativeTaskPolicy::Restart: return QStringLiteral("restart");
    case CooperativeTaskPolicy::Advance: return QStringLiteral("advance");
    }
    return QStringLiteral("unknown");
}

QString cooperativeTaskStateName(CooperativeTaskState state) {
    switch (state) {
    case CooperativeTaskState::Unknown: return QStringLiteral("unknown");
    case CooperativeTaskState::Running: return QStringLiteral("running");
    case CooperativeTaskState::InterruptRequested:
        return QStringLiteral("interrupt_requested");
    case CooperativeTaskState::Paused: return QStringLiteral("paused");
    case CooperativeTaskState::Interrupted: return QStringLiteral("interrupted");
    case CooperativeTaskState::Finished: return QStringLiteral("finished");
    case CooperativeTaskState::Failed: return QStringLiteral("failed");
    case CooperativeTaskState::Cancelled: return QStringLiteral("cancelled");
    }
    return QStringLiteral("unknown");
}

QString cooperativeCheckpointReasonName(CooperativeCheckpointReason reason) {
    switch (reason) {
    case CooperativeCheckpointReason::Invalid: return QStringLiteral("invalid");
    case CooperativeCheckpointReason::Continue: return QStringLiteral("continue");
    case CooperativeCheckpointReason::Interrupted: return QStringLiteral("interrupted");
    case CooperativeCheckpointReason::FinishCurrent:
        return QStringLiteral("finish_current");
    }
    return QStringLiteral("invalid");
}

bool cooperativeTaskPolicyFromName(QString name, CooperativeTaskPolicy* policy) {
    if (policy == nullptr) return false;
    name = name.trimmed().toLower();
    if (name == QStringLiteral("finish_current")) {
        *policy = CooperativeTaskPolicy::FinishCurrent;
    } else if (name == QStringLiteral("resume")) {
        *policy = CooperativeTaskPolicy::Resume;
    } else if (name == QStringLiteral("restart")) {
        *policy = CooperativeTaskPolicy::Restart;
    } else if (name == QStringLiteral("advance")) {
        *policy = CooperativeTaskPolicy::Advance;
    } else {
        return false;
    }
    return true;
}

qint64 CooperativeTaskOrchestrator::begin(QString owner, QString name,
                                           CooperativeTaskPolicy policy,
                                           qint64 nowMs, QString* error) {
    owner = owner.trimmed();
    name = name.trimmed();
    if (owner.isEmpty() || name.isEmpty() || name.size() > maximumNameLength()
            || !validPolicy(policy)) {
        if (error) *error = QStringLiteral("invalid cooperative task");
        return 0;
    }
    if (currentByOwner_.contains(owner)) {
        if (error) *error = QStringLiteral("owner already has an active task");
        return 0;
    }

    CooperativeTaskRecord record;
    record.id = ++nextTaskId_;
    record.owner = std::move(owner);
    record.name = std::move(name);
    record.policy = policy;
    record.state = CooperativeTaskState::Running;
    record.startedAtMs = nowMs;
    record.updatedAtMs = nowMs;
    records_.insert(record.id, record);
    currentByOwner_.insert(record.owner, record.id);
    if (error) error->clear();
    return record.id;
}

bool CooperativeTaskOrchestrator::requestInterrupt(
        QString owner, qint64 taskId, QString reason,
        qint64 nowMs, QString* error) {
    owner = owner.trimmed();
    reason = reason.trimmed();
    auto iterator = records_.find(taskId);
    if (owner.isEmpty() || reason.isEmpty() || reason.size() > maximumReasonLength()
            || iterator == records_.end() || iterator->owner != owner) {
        if (error) *error = QStringLiteral("invalid task interruption request");
        return false;
    }
    if (iterator->state == CooperativeTaskState::InterruptRequested) {
        if (error) error->clear();
        return true;
    }
    if (iterator->state != CooperativeTaskState::Running) {
        if (error) *error = QStringLiteral("task is not running");
        return false;
    }

    iterator->state = CooperativeTaskState::InterruptRequested;
    iterator->interruptRequestedAtMs = nowMs;
    iterator->interruptReason = std::move(reason);
    iterator->updatedAtMs = nowMs;
    if (error) error->clear();
    return true;
}

CooperativeCheckpointResult CooperativeTaskOrchestrator::checkpoint(
        QString owner, qint64 taskId, QString checkpointName, qint64 nowMs) {
    CooperativeCheckpointResult result;
    result.taskId = taskId;
    owner = owner.trimmed();
    checkpointName = checkpointName.trimmed();
    auto iterator = records_.find(taskId);
    if (owner.isEmpty() || checkpointName.isEmpty()
            || checkpointName.size() > maximumCheckpointLength()
            || iterator == records_.end() || iterator->owner != owner
            || (iterator->state != CooperativeTaskState::Running
                && iterator->state != CooperativeTaskState::InterruptRequested)) {
        return result;
    }

    iterator->lastCheckpoint = checkpointName;
    iterator->updatedAtMs = nowMs;
    result.accepted = true;
    result.taskId = iterator->id;
    result.policy = iterator->policy;
    result.checkpoint = iterator->lastCheckpoint;
    result.interruptReason = iterator->interruptReason;
    if (iterator->state == CooperativeTaskState::Running) {
        result.reason = CooperativeCheckpointReason::Continue;
        result.state = iterator->state;
        return result;
    }

    if (iterator->policy == CooperativeTaskPolicy::FinishCurrent) {
        result.reason = CooperativeCheckpointReason::FinishCurrent;
        result.state = iterator->state;
        return result;
    }

    result.reason = CooperativeCheckpointReason::Interrupted;
    if (iterator->policy == CooperativeTaskPolicy::Resume) {
        iterator->state = CooperativeTaskState::Paused;
    } else {
        iterator->state = CooperativeTaskState::Interrupted;
        iterator->finishedAtMs = nowMs;
        result.state = iterator->state;
        clearCurrent(iterator.value());
        pruneCompletedHistory();
        return result;
    }
    result.state = iterator->state;
    return result;
}

bool CooperativeTaskOrchestrator::resume(QString owner, qint64 taskId,
                                          qint64 nowMs, QString* error) {
    owner = owner.trimmed();
    auto iterator = records_.find(taskId);
    if (owner.isEmpty() || iterator == records_.end() || iterator->owner != owner
            || iterator->state != CooperativeTaskState::Paused
            || iterator->policy != CooperativeTaskPolicy::Resume) {
        if (error) *error = QStringLiteral("task cannot be resumed");
        return false;
    }

    iterator->state = CooperativeTaskState::Running;
    iterator->updatedAtMs = nowMs;
    iterator->interruptRequestedAtMs = 0;
    iterator->interruptReason.clear();
    if (error) error->clear();
    return true;
}

bool CooperativeTaskOrchestrator::complete(
        QString owner, qint64 taskId, bool success, QString error,
        qint64 nowMs) {
    owner = owner.trimmed();
    auto iterator = records_.find(taskId);
    if (owner.isEmpty() || iterator == records_.end() || iterator->owner != owner
            || terminal(iterator->state)) {
        return false;
    }

    iterator->state = success
        ? CooperativeTaskState::Finished : CooperativeTaskState::Failed;
    iterator->updatedAtMs = nowMs;
    iterator->finishedAtMs = nowMs;
    iterator->error = std::move(error);
    clearCurrent(iterator.value());
    pruneCompletedHistory();
    return true;
}

int CooperativeTaskOrchestrator::cancelOwner(QString owner, qint64 nowMs) {
    owner = owner.trimmed();
    const qint64 taskId = currentByOwner_.value(owner);
    auto iterator = records_.find(taskId);
    if (owner.isEmpty() || iterator == records_.end() || terminal(iterator->state))
        return 0;

    iterator->state = CooperativeTaskState::Cancelled;
    iterator->updatedAtMs = nowMs;
    iterator->finishedAtMs = nowMs;
    clearCurrent(iterator.value());
    pruneCompletedHistory();
    return 1;
}

CooperativeTaskRecord CooperativeTaskOrchestrator::record(qint64 taskId) const {
    return records_.value(taskId);
}

CooperativeTaskRecord CooperativeTaskOrchestrator::current(QString owner) const {
    owner = owner.trimmed();
    return records_.value(currentByOwner_.value(owner));
}

QList<CooperativeTaskRecord> CooperativeTaskOrchestrator::records() const {
    return records_.values();
}

bool CooperativeTaskOrchestrator::validPolicy(CooperativeTaskPolicy policy) {
    switch (policy) {
    case CooperativeTaskPolicy::FinishCurrent:
    case CooperativeTaskPolicy::Resume:
    case CooperativeTaskPolicy::Restart:
    case CooperativeTaskPolicy::Advance:
        return true;
    }
    return false;
}

bool CooperativeTaskOrchestrator::terminal(CooperativeTaskState state) {
    return state == CooperativeTaskState::Interrupted
        || state == CooperativeTaskState::Finished
        || state == CooperativeTaskState::Failed
        || state == CooperativeTaskState::Cancelled;
}

void CooperativeTaskOrchestrator::clearCurrent(
        const CooperativeTaskRecord& record) {
    if (currentByOwner_.value(record.owner) == record.id)
        currentByOwner_.remove(record.owner);
}

void CooperativeTaskOrchestrator::pruneCompletedHistory() {
    int completed = 0;
    for (const CooperativeTaskRecord& record : records_) {
        if (terminal(record.state)) ++completed;
    }
    while (completed > completedHistoryLimit()) {
        auto iterator = records_.begin();
        while (iterator != records_.end() && !terminal(iterator->state))
            ++iterator;
        if (iterator == records_.end()) return;
        records_.erase(iterator);
        --completed;
    }
}

} // namespace GrayEngine
