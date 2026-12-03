#include <QtTest>

#include "../engine/cooperativetasks.h"

using namespace GrayEngine;

class EngineTasksTest : public QObject {
    Q_OBJECT

private slots:
    void beginsOneTaskPerOwner();
    void continuesUntilAnInterruptIsRequested();
    void pausesAndResumesAtASafeCheckpoint();
    void restartTerminatesOnlyAtACheckpoint();
    void advanceTerminatesOnlyAtACheckpoint();
    void finishCurrentNeverPausesTheTask();
    void repeatedRequestsKeepTheFirstReason();
    void rejectsWrongOwnersAndInvalidTransitions();
    void cancellingAnOwnerEndsItsActiveTask();
    void keepsDifferentOwnersIndependent();
    void boundsCompletedHistoryWithoutDroppingActiveTasks();
};

void EngineTasksTest::beginsOneTaskPerOwner() {
    CooperativeTaskOrchestrator tasks;
    QString error;
    const qint64 id = tasks.begin("script:1", "magic-training",
                                  CooperativeTaskPolicy::Resume, 1000, &error);
    QVERIFY2(id > 0, qPrintable(error));
    QCOMPARE(tasks.current("script:1").id, id);
    QCOMPARE(tasks.current("script:1").state, CooperativeTaskState::Running);
    QCOMPARE(tasks.begin("script:1", "other", CooperativeTaskPolicy::Restart,
                         1001, &error), qint64(0));
    QCOMPARE(error, QStringLiteral("owner already has an active task"));
}

void EngineTasksTest::continuesUntilAnInterruptIsRequested() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "crafting",
                                  CooperativeTaskPolicy::Resume, 1000);
    const CooperativeCheckpointResult result = tasks.checkpoint(
        "script:1", id, "between-actions", 1010);
    QVERIFY(result.accepted);
    QCOMPARE(result.reason, CooperativeCheckpointReason::Continue);
    QCOMPARE(result.state, CooperativeTaskState::Running);
    QCOMPARE(tasks.record(id).lastCheckpoint, QStringLiteral("between-actions"));
}

void EngineTasksTest::pausesAndResumesAtASafeCheckpoint() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "magic-training",
                                  CooperativeTaskPolicy::Resume, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "handoff:Luxur", 1010));
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::InterruptRequested);

    const CooperativeCheckpointResult result = tasks.checkpoint(
        "script:1", id, "after-cast-cleanup", 1020);
    QCOMPARE(result.reason, CooperativeCheckpointReason::Interrupted);
    QCOMPARE(result.policy, CooperativeTaskPolicy::Resume);
    QCOMPARE(result.state, CooperativeTaskState::Paused);
    QCOMPARE(result.interruptReason, QStringLiteral("handoff:Luxur"));
    QCOMPARE(tasks.current("script:1").id, id);

    QString error;
    QVERIFY2(tasks.resume("script:1", id, 1030, &error), qPrintable(error));
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::Running);
    QVERIFY(tasks.record(id).interruptReason.isEmpty());
    QCOMPARE(tasks.checkpoint("script:1", id, "next-action", 1040).reason,
             CooperativeCheckpointReason::Continue);
}

void EngineTasksTest::restartTerminatesOnlyAtACheckpoint() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "hunting",
                                  CooperativeTaskPolicy::Restart, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "handoff", 1010));
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::InterruptRequested);
    QCOMPARE(tasks.current("script:1").id, id);

    const CooperativeCheckpointResult result = tasks.checkpoint(
        "script:1", id, "after-combat-cleanup", 1020);
    QCOMPARE(result.reason, CooperativeCheckpointReason::Interrupted);
    QCOMPARE(result.policy, CooperativeTaskPolicy::Restart);
    QCOMPARE(result.state, CooperativeTaskState::Interrupted);
    QCOMPARE(tasks.current("script:1").id, qint64(0));

    const qint64 replacement = tasks.begin(
        "script:1", "hunting", CooperativeTaskPolicy::Restart, 1030);
    QVERIFY(replacement > id);
}

void EngineTasksTest::advanceTerminatesOnlyAtACheckpoint() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "crystal-arcana",
                                  CooperativeTaskPolicy::Advance, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "handoff", 1010));
    const CooperativeCheckpointResult result = tasks.checkpoint(
        "script:1", id, "after-current-crystal", 1020);
    QCOMPARE(result.reason, CooperativeCheckpointReason::Interrupted);
    QCOMPARE(result.policy, CooperativeTaskPolicy::Advance);
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::Interrupted);
    QVERIFY(tasks.begin("script:1", "next-training-entry",
                        CooperativeTaskPolicy::Resume, 1030) > id);
}

void EngineTasksTest::finishCurrentNeverPausesTheTask() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "repair-pickup",
                                  CooperativeTaskPolicy::FinishCurrent, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "handoff", 1010));
    const CooperativeCheckpointResult first = tasks.checkpoint(
        "script:1", id, "between-commands", 1020);
    QCOMPARE(first.reason, CooperativeCheckpointReason::FinishCurrent);
    QCOMPARE(first.state, CooperativeTaskState::InterruptRequested);
    QCOMPARE(tasks.current("script:1").id, id);

    QVERIFY(tasks.complete("script:1", id, true, QString(), 1030));
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::Finished);
    QCOMPARE(tasks.record(id).interruptReason, QStringLiteral("handoff"));
    QCOMPARE(tasks.current("script:1").id, qint64(0));
}

void EngineTasksTest::repeatedRequestsKeepTheFirstReason() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "training",
                                  CooperativeTaskPolicy::Resume, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "first-handoff", 1010));
    QVERIFY(tasks.requestInterrupt("script:1", id, "later-handoff", 1020));
    QCOMPARE(tasks.record(id).interruptReason, QStringLiteral("first-handoff"));
    QCOMPARE(tasks.record(id).interruptRequestedAtMs, qint64(1010));
}

void EngineTasksTest::rejectsWrongOwnersAndInvalidTransitions() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "training",
                                  CooperativeTaskPolicy::Restart, 1000);
    QString error;
    QVERIFY(!tasks.requestInterrupt("script:2", id, "handoff", 1010, &error));
    QCOMPARE(tasks.checkpoint("script:2", id, "safe", 1020).reason,
             CooperativeCheckpointReason::Invalid);
    QVERIFY(!tasks.resume("script:1", id, 1030, &error));
    QVERIFY(tasks.complete("script:1", id, true, QString(), 1040));
    QVERIFY(!tasks.complete("script:1", id, true, QString(), 1050));
}

void EngineTasksTest::cancellingAnOwnerEndsItsActiveTask() {
    CooperativeTaskOrchestrator tasks;
    const qint64 id = tasks.begin("script:1", "training",
                                  CooperativeTaskPolicy::Resume, 1000);
    QVERIFY(tasks.requestInterrupt("script:1", id, "handoff", 1010));
    tasks.checkpoint("script:1", id, "safe", 1020);
    QCOMPARE(tasks.cancelOwner("script:1", 1030), 1);
    QCOMPARE(tasks.record(id).state, CooperativeTaskState::Cancelled);
    QCOMPARE(tasks.current("script:1").id, qint64(0));
    QCOMPARE(tasks.cancelOwner("script:1", 1040), 0);
}

void EngineTasksTest::keepsDifferentOwnersIndependent() {
    CooperativeTaskOrchestrator tasks;
    const qint64 first = tasks.begin("script:1", "first",
                                     CooperativeTaskPolicy::Resume, 1000);
    const qint64 second = tasks.begin("script:2", "second",
                                      CooperativeTaskPolicy::Restart, 1000);
    QVERIFY(first > 0 && second > first);
    QVERIFY(tasks.requestInterrupt("script:1", first, "handoff", 1010));
    tasks.checkpoint("script:1", first, "safe", 1020);
    QCOMPARE(tasks.record(first).state, CooperativeTaskState::Paused);
    QCOMPARE(tasks.record(second).state, CooperativeTaskState::Running);
    QCOMPARE(tasks.current("script:2").id, second);
}

void EngineTasksTest::boundsCompletedHistoryWithoutDroppingActiveTasks() {
    CooperativeTaskOrchestrator tasks;
    const qint64 active = tasks.begin("active", "long-running",
                                      CooperativeTaskPolicy::Resume, 1000);
    for (int index = 0; index < 300; ++index) {
        const QString owner = QStringLiteral("owner:%1").arg(index);
        const qint64 id = tasks.begin(owner, "one-shot",
                                      CooperativeTaskPolicy::FinishCurrent,
                                      1100 + index * 2);
        QVERIFY(id > 0);
        QVERIFY(tasks.complete(owner, id, true, QString(), 1101 + index * 2));
    }
    QCOMPARE(tasks.records().size(),
             CooperativeTaskOrchestrator::completedHistoryLimit() + 1);
    QCOMPARE(tasks.record(active).state, CooperativeTaskState::Running);
    QVERIFY(tasks.record(301).id > 0);
    QCOMPARE(tasks.record(2).state, CooperativeTaskState::Unknown);
}

QTEST_MAIN(EngineTasksTest)
#include "tst_engine_tasks.moc"
