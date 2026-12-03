#ifndef GRAYDR_ENGINE_SUPERVISIONSTATE_H
#define GRAYDR_ENGINE_SUPERVISIONSTATE_H

#include <QJsonObject>

namespace GrayEngine {

class CommandRouter;
class CooperativeTaskOrchestrator;
class ResourceLeaseManager;
class ScriptSupervisor;

constexpr int SupervisionStateSchemaVersion = 1;

class SupervisionStateProjection {
public:
    static QJsonObject toJson(qint64 activeScriptId,
                              const ScriptSupervisor& scripts,
                              const CooperativeTaskOrchestrator& tasks,
                              ResourceLeaseManager& leases,
                              const CommandRouter& router,
                              qint64 nowMs);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_SUPERVISIONSTATE_H
