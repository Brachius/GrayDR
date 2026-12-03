#ifndef GRAYDR_ENGINE_RESOURCELEASES_H
#define GRAYDR_ENGINE_RESOURCELEASES_H

#include <QMap>
#include <QString>

namespace GrayEngine {

enum class CommandResource {
    None,
    Movement,
    Combat,
    Hands,
    Inventory,
    SpellPreparation
};

QString commandResourceName(CommandResource resource);

struct ResourceLease {
    qint64 token = 0;
    CommandResource resource = CommandResource::None;
    QString owner;
    qint64 expiresAtMs = 0;
};

struct LeaseAcquireResult {
    bool acquired = false;
    qint64 token = 0;
    QString blockingOwner;
    qint64 expiresAtMs = 0;
};

class ResourceLeaseManager {
public:
    LeaseAcquireResult acquire(CommandResource resource, QString owner,
                               qint64 nowMs, qint64 ttlMs);
    bool renew(qint64 token, QString owner, qint64 nowMs, qint64 ttlMs);
    bool validate(CommandResource resource, qint64 token, QString owner,
                  qint64 nowMs);
    bool validateNow(CommandResource resource, qint64 token, QString owner);
    bool release(qint64 token, QString owner);
    int releaseOwner(QString owner);

    qint64 requestHandoff(qint64 token, QString owner, QString targetOwner,
                          qint64 nowMs, qint64 ttlMs);
    LeaseAcquireResult acknowledgeHandoff(qint64 handoffId, QString targetOwner,
                                          qint64 nowMs, qint64 ttlMs);

    ResourceLease current(CommandResource resource, qint64 nowMs);
    QList<ResourceLease> activeLeases(qint64 nowMs);
    int activeCount(qint64 nowMs);

private:
    struct PendingHandoff {
        qint64 id = 0;
        qint64 leaseToken = 0;
        CommandResource resource = CommandResource::None;
        QString owner;
        QString targetOwner;
        qint64 expiresAtMs = 0;
    };

    void sweep(qint64 nowMs);
    void removeHandoffsForLease(qint64 leaseToken);

    QMap<CommandResource, ResourceLease> leases_;
    QMap<qint64, PendingHandoff> handoffs_;
    qint64 nextLeaseToken_ = 0;
    qint64 nextHandoffId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_RESOURCELEASES_H
