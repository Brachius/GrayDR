#include "resourceleases.h"

#include <QDateTime>

#include <utility>

namespace GrayEngine {

QString commandResourceName(CommandResource resource) {
    switch (resource) {
    case CommandResource::Movement: return QStringLiteral("movement");
    case CommandResource::Combat: return QStringLiteral("combat");
    case CommandResource::Hands: return QStringLiteral("hands");
    case CommandResource::Inventory: return QStringLiteral("inventory");
    case CommandResource::SpellPreparation: return QStringLiteral("spell-preparation");
    case CommandResource::None: return QStringLiteral("none");
    }
    return QStringLiteral("unknown");
}

LeaseAcquireResult ResourceLeaseManager::acquire(CommandResource resource, QString owner,
                                                  qint64 nowMs, qint64 ttlMs) {
    LeaseAcquireResult result;
    if (resource == CommandResource::None || owner.isEmpty() || ttlMs <= 0) return result;
    sweep(nowMs);

    const auto existing = leases_.find(resource);
    if (existing != leases_.end()) {
        if (existing->owner != owner) {
            result.blockingOwner = existing->owner;
            result.expiresAtMs = existing->expiresAtMs;
            return result;
        }
        existing->expiresAtMs = nowMs + ttlMs;
        result.acquired = true;
        result.token = existing->token;
        result.expiresAtMs = existing->expiresAtMs;
        return result;
    }

    ResourceLease lease;
    lease.token = ++nextLeaseToken_;
    lease.resource = resource;
    lease.owner = std::move(owner);
    lease.expiresAtMs = nowMs + ttlMs;
    leases_.insert(resource, lease);
    result.acquired = true;
    result.token = lease.token;
    result.expiresAtMs = lease.expiresAtMs;
    return result;
}

bool ResourceLeaseManager::renew(qint64 token, QString owner, qint64 nowMs, qint64 ttlMs) {
    if (token <= 0 || owner.isEmpty() || ttlMs <= 0) return false;
    sweep(nowMs);
    for (auto iterator = leases_.begin(); iterator != leases_.end(); ++iterator) {
        if (iterator->token == token && iterator->owner == owner) {
            iterator->expiresAtMs = nowMs + ttlMs;
            return true;
        }
    }
    return false;
}

bool ResourceLeaseManager::validate(CommandResource resource, qint64 token, QString owner,
                                    qint64 nowMs) {
    sweep(nowMs);
    const auto iterator = leases_.constFind(resource);
    return iterator != leases_.constEnd() && iterator->token == token
        && iterator->owner == owner;
}

bool ResourceLeaseManager::validateNow(CommandResource resource, qint64 token, QString owner) {
    return validate(resource, token, std::move(owner), QDateTime::currentMSecsSinceEpoch());
}

bool ResourceLeaseManager::release(qint64 token, QString owner) {
    for (auto iterator = leases_.begin(); iterator != leases_.end(); ++iterator) {
        if (iterator->token == token && iterator->owner == owner) {
            removeHandoffsForLease(token);
            leases_.erase(iterator);
            return true;
        }
    }
    return false;
}

int ResourceLeaseManager::releaseOwner(QString owner) {
    int released = 0;
    for (auto iterator = leases_.begin(); iterator != leases_.end();) {
        if (iterator->owner == owner) {
            const qint64 token = iterator->token;
            iterator = leases_.erase(iterator);
            removeHandoffsForLease(token);
            ++released;
        } else {
            ++iterator;
        }
    }
    for (auto iterator = handoffs_.begin(); iterator != handoffs_.end();) {
        if (iterator->owner == owner || iterator->targetOwner == owner)
            iterator = handoffs_.erase(iterator);
        else
            ++iterator;
    }
    return released;
}

qint64 ResourceLeaseManager::requestHandoff(qint64 token, QString owner,
                                             QString targetOwner, qint64 nowMs,
                                             qint64 ttlMs) {
    if (token <= 0 || owner.isEmpty() || targetOwner.isEmpty()
            || owner == targetOwner || ttlMs <= 0) return 0;
    sweep(nowMs);
    for (const ResourceLease& lease : leases_) {
        if (lease.token != token || lease.owner != owner) continue;
        PendingHandoff handoff;
        handoff.id = ++nextHandoffId_;
        handoff.leaseToken = token;
        handoff.resource = lease.resource;
        handoff.owner = std::move(owner);
        handoff.targetOwner = std::move(targetOwner);
        handoff.expiresAtMs = nowMs + ttlMs;
        handoffs_.insert(handoff.id, handoff);
        return handoff.id;
    }
    return 0;
}

LeaseAcquireResult ResourceLeaseManager::acknowledgeHandoff(qint64 handoffId,
                                                             QString targetOwner,
                                                             qint64 nowMs,
                                                             qint64 ttlMs) {
    LeaseAcquireResult result;
    if (handoffId <= 0 || targetOwner.isEmpty() || ttlMs <= 0) return result;
    sweep(nowMs);
    const auto pending = handoffs_.find(handoffId);
    if (pending == handoffs_.end() || pending->targetOwner != targetOwner) return result;
    const auto lease = leases_.find(pending->resource);
    if (lease == leases_.end() || lease->token != pending->leaseToken
            || lease->owner != pending->owner) {
        handoffs_.erase(pending);
        return result;
    }

    const qint64 oldToken = lease->token;
    lease->token = ++nextLeaseToken_;
    lease->owner = std::move(targetOwner);
    lease->expiresAtMs = nowMs + ttlMs;
    result.acquired = true;
    result.token = lease->token;
    result.expiresAtMs = lease->expiresAtMs;
    removeHandoffsForLease(oldToken);
    return result;
}

ResourceLease ResourceLeaseManager::current(CommandResource resource, qint64 nowMs) {
    sweep(nowMs);
    return leases_.value(resource);
}

QList<ResourceLease> ResourceLeaseManager::activeLeases(qint64 nowMs) {
    sweep(nowMs);
    return leases_.values();
}

int ResourceLeaseManager::activeCount(qint64 nowMs) {
    sweep(nowMs);
    return leases_.size();
}

void ResourceLeaseManager::sweep(qint64 nowMs) {
    for (auto iterator = leases_.begin(); iterator != leases_.end();) {
        if (iterator->expiresAtMs <= nowMs) {
            const qint64 token = iterator->token;
            iterator = leases_.erase(iterator);
            removeHandoffsForLease(token);
        } else {
            ++iterator;
        }
    }
    for (auto iterator = handoffs_.begin(); iterator != handoffs_.end();) {
        if (iterator->expiresAtMs <= nowMs)
            iterator = handoffs_.erase(iterator);
        else
            ++iterator;
    }
}

void ResourceLeaseManager::removeHandoffsForLease(qint64 leaseToken) {
    for (auto iterator = handoffs_.begin(); iterator != handoffs_.end();) {
        if (iterator->leaseToken == leaseToken)
            iterator = handoffs_.erase(iterator);
        else
            ++iterator;
    }
}

} // namespace GrayEngine
