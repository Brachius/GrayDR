#include <QtTest>

#include <QJsonArray>
#include <QJsonObject>

#include <utility>

#include "../engine/workflowleases.h"
#include "../engine/workflowmessages.h"
#include "../engine/workflowstateprojection.h"

using namespace GrayEngine;

namespace {

WorkflowOwnerIdentity owner(QString character, qint64 generation,
                            qint64 scriptId, QString scriptName) {
    WorkflowOwnerIdentity result;
    result.characterId = std::move(character);
    result.sessionGeneration = generation;
    result.scriptId = scriptId;
    result.scriptName = std::move(scriptName);
    return result;
}

} // namespace

class EngineWorkflowDiagnosticsTest : public QObject {
    Q_OBJECT

private slots:
    void projectsDeterministicCoordinatorState();
    void projectionDoesNotConsumePendingWork();
    void snapshotSweepExpiresActiveRecordsButRetainsOutcomes();
};

void EngineWorkflowDiagnosticsTest::projectsDeterministicCoordinatorState() {
    WorkflowLeaseRegistry leases;
    WorkflowMessageRegistry messages;
    const WorkflowOwnerIdentity jang = owner("Jang", 1, 1, "master-train");
    const WorkflowOwnerIdentity luxur = owner("Luxur", 2, 1, "giver");
    const WorkflowOwnerIdentity tirax = owner("Tirax", 3, 1, "giver");
    const WorkflowOwnerIdentity braxa = owner("Braxa", 4, 1, "giver");

    const WorkflowLeaseAcquireResult acquired =
        leases.acquire("collection", jang, 1000, 10000);
    QVERIFY(acquired.acquired);
    QString error;
    QCOMPARE(leases.waitForLease("collection", luxur, 1010, 5000, 9000, &error), 1);
    QCOMPARE(leases.waitForLease("collection", tirax, 1020, 5000, 9000, &error), 2);
    QCOMPARE(leases.requestHandoff(acquired.fencingToken, jang, braxa,
                                  1030, 8000).reason,
             WorkflowHandoffReason::Requested);
    QCOMPARE(messages.sendMessage("handoff start", luxur, jang, 1040, 7000).reason,
             WorkflowMessageReason::Sent);
    QCOMPARE(messages.sendMessage("handoff ready", tirax, jang, 1050, 7000).reason,
             WorkflowMessageReason::Sent);

    const QJsonObject state = WorkflowStateProjection::toJson(
        leases, messages, 1100);
    QCOMPARE(state.value("schema_version").toInt(), 1);
    QCOMPARE(state.value("observed_at_ms").toDouble(), 1100.0);

    const QJsonObject counts = state.value("counts").toObject();
    QCOMPARE(counts.value("active_leases").toInt(), 1);
    QCOMPARE(counts.value("pending_waits").toInt(), 2);
    QCOMPARE(counts.value("pending_handoffs").toInt(), 1);
    QCOMPARE(counts.value("pending_messages").toInt(), 2);
    QCOMPARE(counts.value("completed_waits").toInt(), 0);
    QCOMPARE(counts.value("completed_handoffs").toInt(), 0);

    const QJsonObject lease = state.value("active_leases").toArray()
                                      .first().toObject();
    QCOMPARE(lease.value("resource").toString(), QString("collection"));
    QCOMPARE(lease.value("fencing_token").toDouble(),
             static_cast<double>(acquired.fencingToken));
    const QJsonObject leaseOwner = lease.value("owner").toObject();
    QCOMPARE(leaseOwner.value("character_id").toString(), QString("Jang"));
    QCOMPARE(leaseOwner.value("session_generation").toDouble(), 1.0);
    QCOMPARE(leaseOwner.value("script_id").toDouble(), 1.0);
    QCOMPARE(leaseOwner.value("script_name").toString(), QString("master-train"));
    QCOMPARE(leaseOwner.value("key").toString(), jang.key());

    const QJsonArray waits = state.value("pending_waits").toArray();
    QCOMPARE(waits.size(), 2);
    QCOMPARE(waits.at(0).toObject().value("wait_id").toDouble(), 1.0);
    QCOMPARE(waits.at(0).toObject().value("owner").toObject()
                 .value("character_id").toString(), QString("Luxur"));
    QCOMPARE(waits.at(1).toObject().value("wait_id").toDouble(), 2.0);
    QCOMPARE(waits.at(1).toObject().value("owner").toObject()
                 .value("character_id").toString(), QString("Tirax"));

    const QJsonObject handoff = state.value("pending_handoffs").toArray()
                                        .first().toObject();
    QCOMPARE(handoff.value("source_owner").toObject()
                 .value("character_id").toString(), QString("Jang"));
    QCOMPARE(handoff.value("target_owner").toObject()
                 .value("character_id").toString(), QString("Braxa"));

    const QJsonArray queuedMessages = state.value("pending_messages").toArray();
    QCOMPARE(queuedMessages.size(), 2);
    QCOMPARE(queuedMessages.at(0).toObject().value("text").toString(),
             QString("handoff start"));
    QCOMPARE(queuedMessages.at(1).toObject().value("text").toString(),
             QString("handoff ready"));
}

void EngineWorkflowDiagnosticsTest::projectionDoesNotConsumePendingWork() {
    WorkflowLeaseRegistry leases;
    WorkflowMessageRegistry messages;
    const WorkflowOwnerIdentity jang = owner("Jang", 1, 1, "coordinator");
    const WorkflowOwnerIdentity luxur = owner("Luxur", 2, 1, "giver");
    const WorkflowLeaseAcquireResult acquired =
        leases.acquire("collection", jang, 1000, 10000);
    QString error;
    const qint64 waitId = leases.waitForLease(
        "collection", luxur, 1010, 5000, 9000, &error);
    const qint64 handoffId = leases.requestHandoff(
        acquired.fencingToken, jang, luxur, 1020, 8000).handoffId;
    messages.sendMessage("handoff start", luxur, jang, 1030, 7000);

    const QJsonObject first = WorkflowStateProjection::toJson(
        leases, messages, 1100);
    const QJsonObject second = WorkflowStateProjection::toJson(
        leases, messages, 1100);
    QCOMPARE(first, second);
    QCOMPARE(leases.pendingWaitCount(), 1);
    QCOMPARE(leases.pendingHandoffCount(), 1);
    QCOMPARE(messages.pendingCount(), 1);
    WorkflowHandoff handoff;
    QVERIFY(leases.pendingHandoff(handoffId, &handoff));
    QVERIFY(!leases.completedWaitResult(waitId, nullptr));
    WorkflowMessage message;
    QVERIFY(messages.takeNext(jang, 1100, &message));
    QCOMPARE(message.text, QString("handoff start"));
}

void EngineWorkflowDiagnosticsTest::snapshotSweepExpiresActiveRecordsButRetainsOutcomes() {
    WorkflowLeaseRegistry leases;
    WorkflowMessageRegistry messages;
    const WorkflowOwnerIdentity jang = owner("Jang", 1, 1, "coordinator");
    const WorkflowOwnerIdentity luxur = owner("Luxur", 2, 1, "giver");
    const WorkflowLeaseAcquireResult acquired =
        leases.acquire("collection", jang, 1000, 10);
    QString error;
    const qint64 waitId = leases.waitForLease(
        "collection", luxur, 1001, 100, 10, &error);
    const qint64 handoffId = leases.requestHandoff(
        acquired.fencingToken, jang, luxur, 1002, 10).handoffId;
    messages.sendMessage("handoff ready", luxur, jang, 1003, 10);

    const QJsonObject state = WorkflowStateProjection::toJson(
        leases, messages, 1020);
    const QJsonObject counts = state.value("counts").toObject();
    QCOMPARE(counts.value("active_leases").toInt(), 0);
    QCOMPARE(counts.value("pending_waits").toInt(), 0);
    QCOMPARE(counts.value("pending_handoffs").toInt(), 0);
    QCOMPARE(counts.value("pending_messages").toInt(), 0);
    QCOMPARE(counts.value("completed_waits").toInt(), 1);
    QCOMPARE(counts.value("completed_handoffs").toInt(), 1);

    WorkflowLeaseWaitResult waitResult;
    QVERIFY(leases.takeWaitResult(waitId, &waitResult));
    QCOMPARE(waitResult.reason, WorkflowLeaseWaitReason::TimedOut);
    WorkflowHandoffResult handoffResult;
    QVERIFY(leases.takeHandoffResult(handoffId, &handoffResult));
    QCOMPARE(handoffResult.reason, WorkflowHandoffReason::LeaseEnded);
}

QTEST_MAIN(EngineWorkflowDiagnosticsTest)
#include "tst_engine_workflow_diagnostics.moc"
