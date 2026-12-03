#include "workflowleases.h"

#include <QDateTime>

#include <utility>

namespace GrayEngine {

bool WorkflowSessionIdentity::isValid() const {
    return !characterId.isEmpty() && generation > 0;
}

bool WorkflowOwnerIdentity::isValid() const {
    return !characterId.isEmpty() && sessionGeneration > 0
        && scriptId > 0 && !scriptName.isEmpty();
}

QString WorkflowOwnerIdentity::key() const {
    if (!isValid()) return QString();
    return QStringLiteral("%1@%2/script:%3")
        .arg(characterId).arg(sessionGeneration).arg(scriptId);
}

bool operator==(const WorkflowOwnerIdentity& left,
                const WorkflowOwnerIdentity& right) {
    return left.characterId == right.characterId
        && left.sessionGeneration == right.sessionGeneration
        && left.scriptId == right.scriptId;
}

bool operator!=(const WorkflowOwnerIdentity& left,
                const WorkflowOwnerIdentity& right) {
    return !(left == right);
}

WorkflowSessionIdentity WorkflowIdentitySource::beginSession(QString characterId) {
    characterId = characterId.trimmed();
    if (characterId.isEmpty()) return {};
    WorkflowSessionIdentity session;
    session.characterId = std::move(characterId);
    session.generation = ++nextSessionGeneration_;
    return session;
}

WorkflowOwnerIdentity WorkflowIdentitySource::scriptOwner(
        const WorkflowSessionIdentity& session, qint64 scriptId,
        QString scriptName) const {
    scriptName = scriptName.trimmed();
    if (!session.isValid() || scriptId <= 0 || scriptName.isEmpty()) return {};
    WorkflowOwnerIdentity owner;
    owner.characterId = session.characterId;
    owner.sessionGeneration = session.generation;
    owner.scriptId = scriptId;
    owner.scriptName = std::move(scriptName);
    return owner;
}

WorkflowLeaseRegistry::WorkflowLeaseRegistry(QObject* parent)
    : QObject(parent) {}

WorkflowLeaseAcquireResult WorkflowLeaseRegistry::acquire(
        QString resource, WorkflowOwnerIdentity owner,
        qint64 nowMs, qint64 ttlMs) {
    WorkflowLeaseAcquireResult result;
    result.resource = resource;
    result.owner = owner;
    if (!validResourceName(resource) || !owner.isValid() || !validTtl(ttlMs))
        return result;

    sweep(nowMs);
    auto existing = leases_.find(resource);
    if (existing != leases_.end()) {
        if (existing->owner != owner) {
            result.reason = WorkflowLeaseReason::Busy;
            result.blockingOwner = existing->owner;
            result.expiresAtMs = existing->expiresAtMs;
            return result;
        }
        existing->expiresAtMs = nowMs + ttlMs;
        result.acquired = true;
        result.reason = WorkflowLeaseReason::Renewed;
        result.fencingToken = existing->fencingToken;
        result.expiresAtMs = existing->expiresAtMs;
        return result;
    }

    if (leases_.size() >= maximumActiveLeaseCount()) {
        result.reason = WorkflowLeaseReason::Capacity;
        return result;
    }

    WorkflowLease lease;
    lease.resource = resource;
    lease.fencingToken = ++nextFencingToken_;
    lease.owner = std::move(owner);
    lease.expiresAtMs = nowMs + ttlMs;
    leases_.insert(resource, lease);
    result.acquired = true;
    result.reason = WorkflowLeaseReason::Acquired;
    result.fencingToken = lease.fencingToken;
    result.expiresAtMs = lease.expiresAtMs;
    return result;
}

bool WorkflowLeaseRegistry::renew(qint64 fencingToken,
                                  const WorkflowOwnerIdentity& owner,
                                  qint64 nowMs, qint64 ttlMs) {
    if (fencingToken <= 0 || !owner.isValid() || !validTtl(ttlMs)) return false;
    sweep(nowMs);
    for (auto iterator = leases_.begin(); iterator != leases_.end(); ++iterator) {
        if (iterator->fencingToken == fencingToken && iterator->owner == owner) {
            iterator->expiresAtMs = nowMs + ttlMs;
            return true;
        }
    }
    return false;
}

bool WorkflowLeaseRegistry::release(qint64 fencingToken,
                                    const WorkflowOwnerIdentity& owner) {
    return release(fencingToken, owner, QDateTime::currentMSecsSinceEpoch());
}

bool WorkflowLeaseRegistry::release(qint64 fencingToken,
                                    const WorkflowOwnerIdentity& owner,
                                    qint64 nowMs) {
    if (fencingToken <= 0 || !owner.isValid()) return false;
    for (auto iterator = leases_.begin(); iterator != leases_.end(); ++iterator) {
        if (iterator->fencingToken == fencingToken && iterator->owner == owner) {
            leases_.erase(iterator);
            completeHandoffsForLease(fencingToken,
                                     WorkflowHandoffReason::LeaseEnded);
            evaluateWaits(nowMs);
            return true;
        }
    }
    return false;
}

int WorkflowLeaseRegistry::releaseOwner(const WorkflowOwnerIdentity& owner,
                                        qint64 nowMs) {
    if (!owner.isValid()) return 0;
    QMap<qint64, WorkflowHandoffReason> endingHandoffs;
    const QList<qint64> handoffIds = pendingHandoffs_.keys();
    for (qint64 handoffId : handoffIds) {
        const auto iterator = pendingHandoffs_.constFind(handoffId);
        if (iterator == pendingHandoffs_.constEnd()) continue;
        if (iterator->sourceOwner == owner)
            endingHandoffs.insert(handoffId, WorkflowHandoffReason::SourceEnded);
        else if (iterator->targetOwner == owner)
            endingHandoffs.insert(handoffId, WorkflowHandoffReason::TargetEnded);
    }

    int released = 0;
    for (auto iterator = leases_.begin(); iterator != leases_.end();) {
        if (iterator->owner == owner) {
            iterator = leases_.erase(iterator);
            ++released;
        } else {
            ++iterator;
        }
    }
    for (auto iterator = endingHandoffs.constBegin();
         iterator != endingHandoffs.constEnd(); ++iterator)
        completeHandoff(iterator.key(), iterator.value());

    const QList<qint64> waitIds = pendingWaits_.keys();
    for (qint64 waitId : waitIds) {
        const auto iterator = pendingWaits_.find(waitId);
        if (iterator == pendingWaits_.end() || iterator->owner != owner) continue;
        WorkflowLeaseWaitResult result;
        result.waitId = iterator->id;
        result.reason = WorkflowLeaseWaitReason::OwnerEnded;
        result.resource = iterator->resource;
        result.owner = iterator->owner;
        result.blockingOwner = iterator->blockingOwner;
        result.blockingExpiresAtMs = iterator->blockingExpiresAtMs;
        pendingWaits_.erase(iterator);
        completeWait(std::move(result));
    }
    evaluateWaits(nowMs);
    return released;
}

bool WorkflowLeaseRegistry::validate(QString resource, qint64 fencingToken,
                                     const WorkflowOwnerIdentity& owner,
                                     qint64 nowMs) {
    sweep(nowMs);
    const auto iterator = leases_.constFind(resource);
    return iterator != leases_.constEnd()
        && iterator->fencingToken == fencingToken
        && iterator->owner == owner;
}

WorkflowLease WorkflowLeaseRegistry::current(QString resource, qint64 nowMs) {
    sweep(nowMs);
    return leases_.value(resource);
}

QList<WorkflowLease> WorkflowLeaseRegistry::activeLeases(qint64 nowMs) {
    sweep(nowMs);
    return leases_.values();
}

int WorkflowLeaseRegistry::activeCount(qint64 nowMs) {
    sweep(nowMs);
    return leases_.size();
}

qint64 WorkflowLeaseRegistry::waitForLease(
        QString resource, WorkflowOwnerIdentity owner, qint64 nowMs,
        qint64 leaseTtlMs, qint64 waitTimeoutMs, QString* error) {
    if (!validResourceName(resource) || !owner.isValid()
            || !validTtl(leaseTtlMs) || !validTtl(waitTimeoutMs)) {
        if (error) *error = QStringLiteral("invalid workflow lease wait request");
        return 0;
    }

    const WorkflowLeaseAcquireResult acquisition = acquire(
        resource, owner, nowMs, leaseTtlMs);
    if (acquisition.acquired) {
        WorkflowLeaseWaitResult result;
        result.waitId = ++nextWaitId_;
        result.reason = WorkflowLeaseWaitReason::Acquired;
        result.resource = resource;
        result.owner = owner;
        result.fencingToken = acquisition.fencingToken;
        result.expiresAtMs = acquisition.expiresAtMs;
        completeWait(result);
        return result.waitId;
    }
    if (acquisition.reason != WorkflowLeaseReason::Busy) {
        if (error) *error = acquisition.reason == WorkflowLeaseReason::Capacity
            ? QStringLiteral("workflow lease registry capacity reached")
            : QStringLiteral("workflow lease wait could not be queued");
        return 0;
    }
    if (pendingWaits_.size() >= maximumPendingWaitCount()) {
        if (error) *error = QStringLiteral("workflow lease wait capacity reached");
        return 0;
    }

    PendingWait wait;
    wait.id = ++nextWaitId_;
    wait.resource = std::move(resource);
    wait.owner = std::move(owner);
    wait.leaseTtlMs = leaseTtlMs;
    wait.deadlineMs = nowMs + waitTimeoutMs;
    wait.blockingOwner = acquisition.blockingOwner;
    wait.blockingExpiresAtMs = acquisition.expiresAtMs;
    pendingWaits_.insert(wait.id, wait);
    return wait.id;
}

bool WorkflowLeaseRegistry::cancelWait(qint64 waitId) {
    const auto iterator = pendingWaits_.find(waitId);
    if (iterator == pendingWaits_.end()) return false;
    WorkflowLeaseWaitResult result;
    result.waitId = iterator->id;
    result.reason = WorkflowLeaseWaitReason::Cancelled;
    result.resource = iterator->resource;
    result.owner = iterator->owner;
    result.blockingOwner = iterator->blockingOwner;
    result.blockingExpiresAtMs = iterator->blockingExpiresAtMs;
    pendingWaits_.erase(iterator);
    completeWait(std::move(result));
    return true;
}

bool WorkflowLeaseRegistry::cancelWait(
        qint64 waitId, const WorkflowOwnerIdentity& owner) {
    const auto iterator = pendingWaits_.constFind(waitId);
    if (iterator == pendingWaits_.constEnd() || iterator->owner != owner)
        return false;
    return cancelWait(waitId);
}

void WorkflowLeaseRegistry::evaluateWaits(qint64 nowMs) {
    sweep(nowMs);
    const QList<qint64> waitIds = pendingWaits_.keys();
    for (qint64 waitId : waitIds) {
        auto iterator = pendingWaits_.find(waitId);
        if (iterator == pendingWaits_.end()) continue;
        if (iterator->deadlineMs <= nowMs) {
            WorkflowLeaseWaitResult result;
            result.waitId = iterator->id;
            result.reason = WorkflowLeaseWaitReason::TimedOut;
            result.resource = iterator->resource;
            result.owner = iterator->owner;
            result.blockingOwner = iterator->blockingOwner;
            result.blockingExpiresAtMs = iterator->blockingExpiresAtMs;
            pendingWaits_.erase(iterator);
            completeWait(std::move(result));
            continue;
        }

        const WorkflowLeaseAcquireResult acquisition = acquire(
            iterator->resource, iterator->owner, nowMs, iterator->leaseTtlMs);
        if (!acquisition.acquired) {
            if (acquisition.reason == WorkflowLeaseReason::Busy) {
                iterator->blockingOwner = acquisition.blockingOwner;
                iterator->blockingExpiresAtMs = acquisition.expiresAtMs;
            }
            continue;
        }

        WorkflowLeaseWaitResult result;
        result.waitId = iterator->id;
        result.reason = WorkflowLeaseWaitReason::Acquired;
        result.resource = iterator->resource;
        result.owner = iterator->owner;
        result.fencingToken = acquisition.fencingToken;
        result.expiresAtMs = acquisition.expiresAtMs;
        pendingWaits_.erase(iterator);
        completeWait(std::move(result));
    }
}

bool WorkflowLeaseRegistry::completedWaitResult(
        qint64 waitId, WorkflowLeaseWaitResult* result) const {
    if (result == nullptr) return false;
    const auto iterator = completedWaits_.constFind(waitId);
    if (iterator == completedWaits_.constEnd()) return false;
    *result = iterator.value();
    return true;
}

bool WorkflowLeaseRegistry::takeWaitResult(
        qint64 waitId, WorkflowLeaseWaitResult* result) {
    if (result == nullptr) return false;
    const auto iterator = completedWaits_.find(waitId);
    if (iterator == completedWaits_.end()) return false;
    *result = iterator.value();
    completedWaits_.erase(iterator);
    return true;
}

int WorkflowLeaseRegistry::pendingWaitCount() const {
    return pendingWaits_.size();
}

int WorkflowLeaseRegistry::completedWaitCount() const {
    return completedWaits_.size();
}

QList<WorkflowLeaseWait> WorkflowLeaseRegistry::pendingWaitsSnapshot(
        qint64 nowMs) {
    evaluateWaits(nowMs);
    QList<WorkflowLeaseWait> result;
    for (const PendingWait& pending : pendingWaits_) {
        WorkflowLeaseWait wait;
        wait.waitId = pending.id;
        wait.resource = pending.resource;
        wait.owner = pending.owner;
        wait.leaseTtlMs = pending.leaseTtlMs;
        wait.deadlineMs = pending.deadlineMs;
        wait.blockingOwner = pending.blockingOwner;
        wait.blockingExpiresAtMs = pending.blockingExpiresAtMs;
        result.append(std::move(wait));
    }
    return result;
}

WorkflowHandoffResult WorkflowLeaseRegistry::requestHandoff(
        qint64 fencingToken, WorkflowOwnerIdentity sourceOwner,
        WorkflowOwnerIdentity targetOwner, qint64 nowMs,
        qint64 requestTtlMs) {
    WorkflowHandoffResult result;
    if (fencingToken <= 0 || !sourceOwner.isValid() || !targetOwner.isValid()
            || sourceOwner == targetOwner || !validTtl(requestTtlMs))
        return result;

    sweep(nowMs);
    auto lease = leases_.end();
    for (auto iterator = leases_.begin(); iterator != leases_.end(); ++iterator) {
        if (iterator->fencingToken == fencingToken) {
            lease = iterator;
            break;
        }
    }
    if (lease == leases_.end()) {
        result.reason = WorkflowHandoffReason::StaleLease;
        return result;
    }
    if (lease->owner != sourceOwner) {
        result.reason = WorkflowHandoffReason::WrongOwner;
        return result;
    }
    for (const WorkflowHandoff& pending : pendingHandoffs_) {
        if (pending.sourceFencingToken == fencingToken) {
            result = handoffResult(pending,
                                   WorkflowHandoffReason::AlreadyPending);
            return result;
        }
    }
    if (pendingHandoffs_.size() >= maximumPendingHandoffCount()) {
        result.reason = WorkflowHandoffReason::Capacity;
        return result;
    }

    WorkflowHandoff handoff;
    handoff.handoffId = ++nextHandoffId_;
    handoff.resource = lease->resource;
    handoff.sourceFencingToken = fencingToken;
    handoff.sourceOwner = std::move(sourceOwner);
    handoff.targetOwner = std::move(targetOwner);
    handoff.requestExpiresAtMs = nowMs + requestTtlMs;
    pendingHandoffs_.insert(handoff.handoffId, handoff);
    result = handoffResult(handoff, WorkflowHandoffReason::Requested);
    emit handoffRequested(handoff.handoffId);
    return result;
}

WorkflowHandoffResult WorkflowLeaseRegistry::acknowledgeHandoff(
        qint64 handoffId, const WorkflowOwnerIdentity& targetOwner,
        qint64 nowMs, qint64 leaseTtlMs) {
    WorkflowHandoffResult result;
    if (handoffId <= 0 || !targetOwner.isValid() || !validTtl(leaseTtlMs))
        return result;
    sweep(nowMs);
    auto pending = pendingHandoffs_.find(handoffId);
    if (pending == pendingHandoffs_.end()) {
        result = completedHandoffs_.value(handoffId);
        if (result.handoffId == 0) {
            result.reason = WorkflowHandoffReason::NotFound;
        } else if (result.targetOwner != targetOwner) {
            result = {};
            result.reason = WorkflowHandoffReason::WrongOwner;
        }
        return result;
    }
    if (pending->targetOwner != targetOwner)
        return handoffResult(*pending, WorkflowHandoffReason::WrongOwner);

    auto lease = leases_.find(pending->resource);
    if (lease == leases_.end()
            || lease->fencingToken != pending->sourceFencingToken
            || lease->owner != pending->sourceOwner) {
        return completeHandoff(handoffId, WorkflowHandoffReason::LeaseEnded);
    }

    lease->fencingToken = ++nextFencingToken_;
    lease->owner = targetOwner;
    lease->expiresAtMs = nowMs + leaseTtlMs;
    return completeHandoff(handoffId, WorkflowHandoffReason::Acknowledged,
                           lease->fencingToken, lease->expiresAtMs);
}

WorkflowHandoffResult WorkflowLeaseRegistry::cancelHandoff(
        qint64 handoffId, const WorkflowOwnerIdentity& sourceOwner,
        qint64 nowMs) {
    WorkflowHandoffResult result;
    if (handoffId <= 0 || !sourceOwner.isValid()) return result;
    sweep(nowMs);
    const auto pending = pendingHandoffs_.constFind(handoffId);
    if (pending == pendingHandoffs_.constEnd()) {
        result = completedHandoffs_.value(handoffId);
        if (result.handoffId == 0) {
            result.reason = WorkflowHandoffReason::NotFound;
        } else if (result.sourceOwner != sourceOwner) {
            result = {};
            result.reason = WorkflowHandoffReason::WrongOwner;
        }
        return result;
    }
    if (pending->sourceOwner != sourceOwner)
        return handoffResult(*pending, WorkflowHandoffReason::WrongOwner);
    return completeHandoff(handoffId, WorkflowHandoffReason::Cancelled);
}

QList<WorkflowHandoff> WorkflowLeaseRegistry::pendingHandoffsForTarget(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs) {
    QList<WorkflowHandoff> result;
    if (!targetOwner.isValid()) return result;
    sweep(nowMs);
    for (const WorkflowHandoff& handoff : pendingHandoffs_) {
        if (handoff.targetOwner == targetOwner) result.append(handoff);
    }
    return result;
}

bool WorkflowLeaseRegistry::pendingHandoff(
        qint64 handoffId, WorkflowHandoff* result) const {
    if (result == nullptr) return false;
    const auto iterator = pendingHandoffs_.constFind(handoffId);
    if (iterator == pendingHandoffs_.constEnd()) return false;
    *result = iterator.value();
    return true;
}

bool WorkflowLeaseRegistry::completedHandoffResult(
        qint64 handoffId, WorkflowHandoffResult* result) const {
    if (result == nullptr) return false;
    const auto iterator = completedHandoffs_.constFind(handoffId);
    if (iterator == completedHandoffs_.constEnd()) return false;
    *result = iterator.value();
    return true;
}

bool WorkflowLeaseRegistry::takeHandoffResult(
        qint64 handoffId, WorkflowHandoffResult* result) {
    if (result == nullptr) return false;
    const auto iterator = completedHandoffs_.find(handoffId);
    if (iterator == completedHandoffs_.end()) return false;
    *result = iterator.value();
    completedHandoffs_.erase(iterator);
    return true;
}

int WorkflowLeaseRegistry::pendingHandoffCount() const {
    return pendingHandoffs_.size();
}

int WorkflowLeaseRegistry::completedHandoffCount() const {
    return completedHandoffs_.size();
}

QList<WorkflowHandoff> WorkflowLeaseRegistry::pendingHandoffsSnapshot(
        qint64 nowMs) {
    sweep(nowMs);
    return pendingHandoffs_.values();
}

bool WorkflowLeaseRegistry::validResourceName(const QString& resource) {
    if (resource.isEmpty() || resource.size() > maximumResourceNameLength())
        return false;
    for (const QChar character : resource) {
        if (character.isLetterOrNumber()) continue;
        if (character == QLatin1Char('-') || character == QLatin1Char('_')
                || character == QLatin1Char('.') || character == QLatin1Char(':')
                || character == QLatin1Char('/')) continue;
        return false;
    }
    return true;
}

bool WorkflowLeaseRegistry::validTtl(qint64 ttlMs) {
    return ttlMs > 0 && ttlMs <= maximumTtlMs();
}

void WorkflowLeaseRegistry::sweep(qint64 nowMs) {
    const QList<qint64> handoffIds = pendingHandoffs_.keys();
    for (qint64 handoffId : handoffIds) {
        const auto handoff = pendingHandoffs_.constFind(handoffId);
        if (handoff == pendingHandoffs_.constEnd()) continue;
        const auto lease = leases_.constFind(handoff->resource);
        if (lease == leases_.constEnd()
                || lease->fencingToken != handoff->sourceFencingToken
                || lease->owner != handoff->sourceOwner) {
            completeHandoff(handoffId, WorkflowHandoffReason::LeaseEnded);
        } else if (lease->expiresAtMs <= nowMs
                   && lease->expiresAtMs <= handoff->requestExpiresAtMs) {
            completeHandoff(handoffId, WorkflowHandoffReason::LeaseEnded);
        } else if (handoff->requestExpiresAtMs <= nowMs) {
            completeHandoff(handoffId,
                            WorkflowHandoffReason::RequestExpired);
        }
    }

    for (auto iterator = leases_.begin(); iterator != leases_.end();) {
        if (iterator->expiresAtMs <= nowMs)
            iterator = leases_.erase(iterator);
        else
            ++iterator;
    }
}

void WorkflowLeaseRegistry::completeWait(WorkflowLeaseWaitResult result) {
    const qint64 waitId = result.waitId;
    completedWaits_.insert(waitId, std::move(result));
    while (completedWaits_.size() > maximumCompletedWaitCount())
        completedWaits_.erase(completedWaits_.begin());
    emit waitCompleted(waitId);
}

WorkflowHandoffResult WorkflowLeaseRegistry::handoffResult(
        const WorkflowHandoff& handoff, WorkflowHandoffReason reason,
        qint64 fencingToken, qint64 leaseExpiresAtMs) {
    WorkflowHandoffResult result;
    result.handoffId = handoff.handoffId;
    result.reason = reason;
    result.resource = handoff.resource;
    result.sourceFencingToken = handoff.sourceFencingToken;
    result.fencingToken = fencingToken;
    result.sourceOwner = handoff.sourceOwner;
    result.targetOwner = handoff.targetOwner;
    result.requestExpiresAtMs = handoff.requestExpiresAtMs;
    result.leaseExpiresAtMs = leaseExpiresAtMs;
    return result;
}

WorkflowHandoffResult WorkflowLeaseRegistry::completeHandoff(
        qint64 handoffId, WorkflowHandoffReason reason,
        qint64 fencingToken, qint64 leaseExpiresAtMs) {
    const auto iterator = pendingHandoffs_.find(handoffId);
    if (iterator == pendingHandoffs_.end()) {
        WorkflowHandoffResult result;
        result.reason = WorkflowHandoffReason::NotFound;
        return result;
    }
    const WorkflowHandoffResult result = handoffResult(
        iterator.value(), reason, fencingToken, leaseExpiresAtMs);
    pendingHandoffs_.erase(iterator);
    completedHandoffs_.insert(handoffId, result);
    while (completedHandoffs_.size() > maximumCompletedHandoffCount())
        completedHandoffs_.erase(completedHandoffs_.begin());
    emit handoffCompleted(handoffId);
    return result;
}

void WorkflowLeaseRegistry::completeHandoffsForLease(
        qint64 fencingToken, WorkflowHandoffReason reason) {
    const QList<qint64> handoffIds = pendingHandoffs_.keys();
    for (qint64 handoffId : handoffIds) {
        const auto iterator = pendingHandoffs_.constFind(handoffId);
        if (iterator != pendingHandoffs_.constEnd()
                && iterator->sourceFencingToken == fencingToken)
            completeHandoff(handoffId, reason);
    }
}

} // namespace GrayEngine
