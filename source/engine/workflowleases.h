#ifndef GRAYDR_ENGINE_WORKFLOWLEASES_H
#define GRAYDR_ENGINE_WORKFLOWLEASES_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

namespace GrayEngine {

struct WorkflowSessionIdentity {
    QString characterId;
    qint64 generation = 0;

    bool isValid() const;
};

struct WorkflowOwnerIdentity {
    QString characterId;
    qint64 sessionGeneration = 0;
    qint64 scriptId = 0;
    QString scriptName;

    bool isValid() const;
    QString key() const;
};

bool operator==(const WorkflowOwnerIdentity& left,
                const WorkflowOwnerIdentity& right);
bool operator!=(const WorkflowOwnerIdentity& left,
                const WorkflowOwnerIdentity& right);

class WorkflowIdentitySource {
public:
    WorkflowSessionIdentity beginSession(QString characterId);
    WorkflowOwnerIdentity scriptOwner(const WorkflowSessionIdentity& session,
                                      qint64 scriptId, QString scriptName) const;

private:
    qint64 nextSessionGeneration_ = 0;
};

enum class WorkflowLeaseReason {
    Acquired,
    Renewed,
    Busy,
    InvalidRequest,
    Capacity
};

struct WorkflowLease {
    QString resource;
    qint64 fencingToken = 0;
    WorkflowOwnerIdentity owner;
    qint64 expiresAtMs = 0;
};

struct WorkflowLeaseAcquireResult {
    bool acquired = false;
    WorkflowLeaseReason reason = WorkflowLeaseReason::InvalidRequest;
    QString resource;
    qint64 fencingToken = 0;
    WorkflowOwnerIdentity owner;
    WorkflowOwnerIdentity blockingOwner;
    qint64 expiresAtMs = 0;
};

enum class WorkflowLeaseWaitReason {
    Acquired,
    TimedOut,
    Cancelled,
    OwnerEnded
};

struct WorkflowLeaseWaitResult {
    qint64 waitId = 0;
    WorkflowLeaseWaitReason reason = WorkflowLeaseWaitReason::Cancelled;
    QString resource;
    WorkflowOwnerIdentity owner;
    qint64 fencingToken = 0;
    qint64 expiresAtMs = 0;
    WorkflowOwnerIdentity blockingOwner;
    qint64 blockingExpiresAtMs = 0;
};

struct WorkflowLeaseWait {
    qint64 waitId = 0;
    QString resource;
    WorkflowOwnerIdentity owner;
    qint64 leaseTtlMs = 0;
    qint64 deadlineMs = 0;
    WorkflowOwnerIdentity blockingOwner;
    qint64 blockingExpiresAtMs = 0;
};

enum class WorkflowHandoffReason {
    Requested,
    Acknowledged,
    InvalidRequest,
    WrongOwner,
    StaleLease,
    AlreadyPending,
    Capacity,
    NotFound,
    RequestExpired,
    LeaseEnded,
    SourceEnded,
    TargetEnded,
    Cancelled
};

struct WorkflowHandoff {
    qint64 handoffId = 0;
    QString resource;
    qint64 sourceFencingToken = 0;
    WorkflowOwnerIdentity sourceOwner;
    WorkflowOwnerIdentity targetOwner;
    qint64 requestExpiresAtMs = 0;
};

struct WorkflowHandoffResult {
    qint64 handoffId = 0;
    WorkflowHandoffReason reason = WorkflowHandoffReason::InvalidRequest;
    QString resource;
    qint64 sourceFencingToken = 0;
    qint64 fencingToken = 0;
    WorkflowOwnerIdentity sourceOwner;
    WorkflowOwnerIdentity targetOwner;
    qint64 requestExpiresAtMs = 0;
    qint64 leaseExpiresAtMs = 0;
};

class WorkflowLeaseRegistry : public QObject {
    Q_OBJECT

public:
    explicit WorkflowLeaseRegistry(QObject* parent = nullptr);

    static int maximumResourceNameLength() { return 128; }
    static int maximumActiveLeaseCount() { return 1024; }
    static int maximumPendingWaitCount() { return 1024; }
    static int maximumCompletedWaitCount() { return 256; }
    static int maximumPendingHandoffCount() { return 512; }
    static int maximumCompletedHandoffCount() { return 256; }
    static qint64 maximumTtlMs() { return 3600000; }

    WorkflowLeaseAcquireResult acquire(QString resource,
                                       WorkflowOwnerIdentity owner,
                                       qint64 nowMs, qint64 ttlMs);
    bool renew(qint64 fencingToken, const WorkflowOwnerIdentity& owner,
               qint64 nowMs, qint64 ttlMs);
    bool release(qint64 fencingToken, const WorkflowOwnerIdentity& owner);
    bool release(qint64 fencingToken, const WorkflowOwnerIdentity& owner,
                 qint64 nowMs);
    int releaseOwner(const WorkflowOwnerIdentity& owner, qint64 nowMs);
    bool validate(QString resource, qint64 fencingToken,
                  const WorkflowOwnerIdentity& owner, qint64 nowMs);
    WorkflowLease current(QString resource, qint64 nowMs);
    QList<WorkflowLease> activeLeases(qint64 nowMs);
    int activeCount(qint64 nowMs);

    qint64 waitForLease(QString resource, WorkflowOwnerIdentity owner,
                        qint64 nowMs, qint64 leaseTtlMs,
                        qint64 waitTimeoutMs, QString* error = nullptr);
    bool cancelWait(qint64 waitId);
    bool cancelWait(qint64 waitId, const WorkflowOwnerIdentity& owner);
    void evaluateWaits(qint64 nowMs);
    bool completedWaitResult(qint64 waitId,
                             WorkflowLeaseWaitResult* result) const;
    bool takeWaitResult(qint64 waitId, WorkflowLeaseWaitResult* result);
    int pendingWaitCount() const;
    int completedWaitCount() const;
    QList<WorkflowLeaseWait> pendingWaitsSnapshot(qint64 nowMs);

    WorkflowHandoffResult requestHandoff(
        qint64 fencingToken, WorkflowOwnerIdentity sourceOwner,
        WorkflowOwnerIdentity targetOwner, qint64 nowMs,
        qint64 requestTtlMs);
    WorkflowHandoffResult acknowledgeHandoff(
        qint64 handoffId, const WorkflowOwnerIdentity& targetOwner,
        qint64 nowMs, qint64 leaseTtlMs);
    WorkflowHandoffResult cancelHandoff(
        qint64 handoffId, const WorkflowOwnerIdentity& sourceOwner,
        qint64 nowMs);
    QList<WorkflowHandoff> pendingHandoffsForTarget(
        const WorkflowOwnerIdentity& targetOwner, qint64 nowMs);
    bool pendingHandoff(qint64 handoffId, WorkflowHandoff* result) const;
    bool completedHandoffResult(qint64 handoffId,
                                WorkflowHandoffResult* result) const;
    bool takeHandoffResult(qint64 handoffId, WorkflowHandoffResult* result);
    int pendingHandoffCount() const;
    int completedHandoffCount() const;
    QList<WorkflowHandoff> pendingHandoffsSnapshot(qint64 nowMs);

signals:
    void waitCompleted(qint64 waitId);
    void handoffRequested(qint64 handoffId);
    void handoffCompleted(qint64 handoffId);

private:
    struct PendingWait {
        qint64 id = 0;
        QString resource;
        WorkflowOwnerIdentity owner;
        qint64 leaseTtlMs = 0;
        qint64 deadlineMs = 0;
        WorkflowOwnerIdentity blockingOwner;
        qint64 blockingExpiresAtMs = 0;
    };

    static bool validResourceName(const QString& resource);
    static bool validTtl(qint64 ttlMs);
    void sweep(qint64 nowMs);
    void completeWait(WorkflowLeaseWaitResult result);
    static WorkflowHandoffResult handoffResult(
        const WorkflowHandoff& handoff, WorkflowHandoffReason reason,
        qint64 fencingToken = 0, qint64 leaseExpiresAtMs = 0);
    WorkflowHandoffResult completeHandoff(
        qint64 handoffId, WorkflowHandoffReason reason,
        qint64 fencingToken = 0, qint64 leaseExpiresAtMs = 0);
    void completeHandoffsForLease(qint64 fencingToken,
                                  WorkflowHandoffReason reason);

    QMap<QString, WorkflowLease> leases_;
    QMap<qint64, PendingWait> pendingWaits_;
    QMap<qint64, WorkflowLeaseWaitResult> completedWaits_;
    QMap<qint64, WorkflowHandoff> pendingHandoffs_;
    QMap<qint64, WorkflowHandoffResult> completedHandoffs_;
    qint64 nextFencingToken_ = 0;
    qint64 nextWaitId_ = 0;
    qint64 nextHandoffId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_WORKFLOWLEASES_H
