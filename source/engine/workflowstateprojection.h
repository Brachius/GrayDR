#ifndef GRAYDR_ENGINE_WORKFLOWSTATEPROJECTION_H
#define GRAYDR_ENGINE_WORKFLOWSTATEPROJECTION_H

#include <QJsonObject>

namespace GrayEngine {

class WorkflowLeaseRegistry;
class WorkflowMessageRegistry;

class WorkflowStateProjection {
public:
    static int schemaVersion() { return 1; }
    static QJsonObject toJson(WorkflowLeaseRegistry& leases,
                              WorkflowMessageRegistry& messages,
                              qint64 nowMs);
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_WORKFLOWSTATEPROJECTION_H
