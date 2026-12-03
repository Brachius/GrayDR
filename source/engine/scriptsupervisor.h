#ifndef GRAYDR_ENGINE_SCRIPTSUPERVISOR_H
#define GRAYDR_ENGINE_SCRIPTSUPERVISOR_H

#include <QMap>
#include <QString>

#include "commandrouter.h"
#include "resourceleases.h"

namespace GrayEngine {

enum class ScriptLifecycleState {
    Unknown,
    Running,
    Finished,
    Failed,
    Stopped
};

struct ScriptRecord {
    qint64 id = 0;
    QString name;
    QString owner;
    QString cancellationContext;
    CommandPriority priority = CommandPriority::Normal;
    ScriptLifecycleState state = ScriptLifecycleState::Unknown;
    qint64 startedAtMs = 0;
    qint64 finishedAtMs = 0;
    QString error;
};

class ScriptSupervisor {
public:
    ScriptSupervisor(CommandRouter* router, ResourceLeaseManager* leases);

    static int completedHistoryLimit() { return 256; }

    ScriptRecord start(QString name, CommandPriority priority, qint64 nowMs);
    bool stop(qint64 scriptId, qint64 nowMs);
    bool finish(qint64 scriptId, bool success, QString error, qint64 nowMs);
    ScriptRecord record(qint64 scriptId) const;
    QList<ScriptRecord> records() const;
    bool running(qint64 scriptId) const;

    CommandIntent commandIntent(qint64 scriptId, QString text,
                                CommandClass commandClass = CommandClass::General,
                                CommandCompletionPolicy completionPolicy =
                                    CommandCompletionPolicy::Immediate,
                                qint64 leaseToken = 0) const;
    LeaseAcquireResult acquire(qint64 scriptId, CommandResource resource,
                               qint64 nowMs, qint64 ttlMs);
    qint64 requestHandoff(qint64 scriptId, qint64 leaseToken,
                          qint64 targetScriptId, qint64 nowMs, qint64 ttlMs);
    LeaseAcquireResult acknowledgeHandoff(qint64 scriptId, qint64 handoffId,
                                          qint64 nowMs, qint64 ttlMs);

private:
    bool terminate(qint64 scriptId, ScriptLifecycleState state,
                   QString error, qint64 nowMs);
    void pruneCompletedHistory();

    CommandRouter* router_ = nullptr;
    ResourceLeaseManager* leases_ = nullptr;
    QMap<qint64, ScriptRecord> records_;
    qint64 nextScriptId_ = 0;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SCRIPTSUPERVISOR_H
