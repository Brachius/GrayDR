#ifndef GRAYDR_ENGINE_COOPERATIVETASKS_H
#define GRAYDR_ENGINE_COOPERATIVETASKS_H

#include <QList>
#include <QMap>
#include <QString>

namespace GrayEngine {

enum class CooperativeTaskPolicy {
    FinishCurrent,
    Resume,
    Restart,
    Advance
};

enum class CooperativeTaskState {
    Unknown,
    Running,
    InterruptRequested,
    Paused,
    Interrupted,
    Finished,
    Failed,
    Cancelled
};

enum class CooperativeCheckpointReason {
    Invalid,
    Continue,
    Interrupted,
    FinishCurrent
};

struct CooperativeTaskRecord {
    qint64 id = 0;
    QString owner;
    QString name;
    CooperativeTaskPolicy policy = CooperativeTaskPolicy::FinishCurrent;
    CooperativeTaskState state = CooperativeTaskState::Unknown;
    qint64 startedAtMs = 0;
    qint64 updatedAtMs = 0;
    qint64 finishedAtMs = 0;
    qint64 interruptRequestedAtMs = 0;
    QString interruptReason;
    QString lastCheckpoint;
    QString error;
};

struct CooperativeCheckpointResult {
    bool accepted = false;
    CooperativeCheckpointReason reason = CooperativeCheckpointReason::Invalid;
    qint64 taskId = 0;
    CooperativeTaskPolicy policy = CooperativeTaskPolicy::FinishCurrent;
    CooperativeTaskState state = CooperativeTaskState::Unknown;
    QString checkpoint;
    QString interruptReason;
};

QString cooperativeTaskPolicyName(CooperativeTaskPolicy policy);
QString cooperativeTaskStateName(CooperativeTaskState state);
QString cooperativeCheckpointReasonName(CooperativeCheckpointReason reason);
bool cooperativeTaskPolicyFromName(QString name, CooperativeTaskPolicy* policy);

class CooperativeTaskOrchestrator {
public:
    static int completedHistoryLimit() { return 256; }
    static int maximumNameLength() { return 128; }
    static int maximumCheckpointLength() { return 128; }
    static int maximumReasonLength() { return 256; }

    qint64 begin(QString owner, QString name, CooperativeTaskPolicy policy,
                 qint64 nowMs, QString* error = nullptr);
    bool requestInterrupt(QString owner, qint64 taskId, QString reason,
                          qint64 nowMs, QString* error = nullptr);
    CooperativeCheckpointResult checkpoint(QString owner, qint64 taskId,
                                           QString checkpoint, qint64 nowMs);
    bool resume(QString owner, qint64 taskId, qint64 nowMs,
                QString* error = nullptr);
    bool complete(QString owner, qint64 taskId, bool success, QString error,
                  qint64 nowMs);
    int cancelOwner(QString owner, qint64 nowMs);

    CooperativeTaskRecord record(qint64 taskId) const;
    CooperativeTaskRecord current(QString owner) const;
    QList<CooperativeTaskRecord> records() const;

private:
    static bool validPolicy(CooperativeTaskPolicy policy);
    static bool terminal(CooperativeTaskState state);
    void clearCurrent(const CooperativeTaskRecord& record);
    void pruneCompletedHistory();

    QMap<qint64, CooperativeTaskRecord> records_;
    QMap<QString, qint64> currentByOwner_;
    qint64 nextTaskId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_COOPERATIVETASKS_H
