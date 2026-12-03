#include <QtTest/QtTest>

#include <QDateTime>
#include <QSignalSpy>

#include "characterruntime.h"
#include "enginesession.h"
#include "runtimecoordinator.h"
#include "workflowleases.h"

class EngineWorkflowLifecycleTest : public QObject {
    Q_OBJECT

private:
    static GrayEngine::WorkflowOwnerIdentity startWaitingScript(
            GrayEngine::RuntimeCoordinator& coordinator,
            const QString& character, const QString& source = QStringLiteral("dr.wait_prompt()")) {
        GrayEngine::CharacterRuntime* runtime = coordinator.addCharacter(character);
        QString error;
        if (!runtime->session()->run(source, &error)) return {};
        return coordinator.workflowOwner(character, runtime->session()->activeScriptId());
    }

private slots:
    void onlyRunningSupervisorRecordsCanBecomeWorkflowOwners() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));

        QVERIFY(!coordinator.workflowOwner(QStringLiteral("Luxur"), 1).isValid());
        QString error;
        QVERIFY2(luxur->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const qint64 scriptId = luxur->session()->activeScriptId();
        const auto owner = coordinator.workflowOwner(QStringLiteral("Luxur"), scriptId);
        QVERIFY(owner.isValid());
        QCOMPARE(owner.scriptName, QStringLiteral("inline"));
        QVERIFY(!coordinator.workflowOwner(QStringLiteral("Luxur"), scriptId + 1).isValid());

        coordinator.stopScript(QStringLiteral("Luxur"));
        QVERIFY(!coordinator.workflowOwner(QStringLiteral("Luxur"), scriptId).isValid());
    }

    void stopReleasesLeaseAndWakesTheFirstWaiterWithANewerFence() {
        GrayEngine::RuntimeCoordinator coordinator;
        const auto luxur = startWaitingScript(coordinator, QStringLiteral("Luxur"));
        const auto croflux = startWaitingScript(coordinator, QStringLiteral("croflux"));
        const auto third = startWaitingScript(coordinator, QStringLiteral("Braxa"));
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const QString resource = QStringLiteral("master-train:healing");
        const auto held = coordinator.workflowLeases()->acquire(
            resource, luxur, nowMs, 15000);
        QVERIFY(held.acquired);
        const qint64 firstWait = coordinator.workflowLeases()->waitForLease(
            resource, croflux, nowMs + 1, 15000, 30000);
        const qint64 secondWait = coordinator.workflowLeases()->waitForLease(
            resource, third, nowMs + 2, 15000, 30000);
        QVERIFY(firstWait > 0);
        QVERIFY(secondWait > firstWait);
        QSignalSpy completed(coordinator.workflowLeases(),
                             &GrayEngine::WorkflowLeaseRegistry::waitCompleted);

        coordinator.stopScript(QStringLiteral("Luxur"));

        QCOMPARE(completed.count(), 1);
        GrayEngine::WorkflowLeaseWaitResult firstResult;
        QVERIFY(coordinator.workflowLeases()->takeWaitResult(firstWait, &firstResult));
        QCOMPARE(firstResult.reason, GrayEngine::WorkflowLeaseWaitReason::Acquired);
        QVERIFY(firstResult.fencingToken > held.fencingToken);
        QCOMPARE(firstResult.owner, croflux);
        QCOMPARE(coordinator.workflowLeases()->pendingWaitCount(), 1);
        QVERIFY(!coordinator.workflowLeases()->validate(
            resource, held.fencingToken, luxur,
            QDateTime::currentMSecsSinceEpoch()));

        QVERIFY(coordinator.workflowLeases()->release(
            firstResult.fencingToken, croflux,
            QDateTime::currentMSecsSinceEpoch()));
        QCOMPARE(completed.count(), 2);
        GrayEngine::WorkflowLeaseWaitResult secondResult;
        QVERIFY(coordinator.workflowLeases()->takeWaitResult(secondWait, &secondResult));
        QCOMPARE(secondResult.reason, GrayEngine::WorkflowLeaseWaitReason::Acquired);
        QVERIFY(secondResult.fencingToken > firstResult.fencingToken);
        QCOMPARE(secondResult.owner, third);
    }

    void normalFinishReleasesWorkflowLeases() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        QString error;
        QVERIFY2(luxur->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const auto owner = coordinator.workflowOwner(
            QStringLiteral("Luxur"), luxur->session()->activeScriptId());
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), owner, nowMs, 15000).acquired);

        luxur->session()->notifyPrompt();

        QCOMPARE(coordinator.workflowLeases()->activeCount(
                     QDateTime::currentMSecsSinceEpoch()), 0);
    }

    void luaFailureReleasesWorkflowLeases() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        QString error;
        QVERIFY2(luxur->session()->run(
            QStringLiteral("dr.wait_prompt(); error('boom')"), &error), qPrintable(error));
        const auto owner = coordinator.workflowOwner(
            QStringLiteral("Luxur"), luxur->session()->activeScriptId());
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), owner, nowMs, 15000).acquired);

        luxur->session()->notifyPrompt();

        QCOMPARE(coordinator.workflowLeases()->activeCount(
                     QDateTime::currentMSecsSinceEpoch()), 0);
    }

    void ownerTerminationCancelsItsPendingWait() {
        GrayEngine::RuntimeCoordinator coordinator;
        const auto luxur = startWaitingScript(coordinator, QStringLiteral("Luxur"));
        const auto croflux = startWaitingScript(coordinator, QStringLiteral("croflux"));
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const QString resource = QStringLiteral("master-train:healing");
        QVERIFY(coordinator.workflowLeases()->acquire(
            resource, luxur, nowMs, 15000).acquired);
        const qint64 waitId = coordinator.workflowLeases()->waitForLease(
            resource, croflux, nowMs + 1, 15000, 30000);
        QSignalSpy completed(coordinator.workflowLeases(),
                             &GrayEngine::WorkflowLeaseRegistry::waitCompleted);

        coordinator.stopScript(QStringLiteral("croflux"));

        QCOMPARE(completed.count(), 1);
        GrayEngine::WorkflowLeaseWaitResult result;
        QVERIFY(coordinator.workflowLeases()->takeWaitResult(waitId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowLeaseWaitReason::OwnerEnded);
        QCOMPARE(coordinator.workflowLeases()->pendingWaitCount(), 0);
        QVERIFY(coordinator.workflowLeases()->validate(
            resource, 1, luxur, QDateTime::currentMSecsSinceEpoch()));
    }

    void waitTimeoutAndCancellationAreDistinctResults() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto blocker = identities.scriptOwner(
            identities.beginSession(QStringLiteral("Luxur")), 1,
            QStringLiteral("master-train"));
        const auto waiter = identities.scriptOwner(
            identities.beginSession(QStringLiteral("croflux")), 1,
            QStringLiteral("master-train"));
        const QString resource = QStringLiteral("master-train:healing");
        QVERIFY(leases.acquire(resource, blocker, 1000, 5000).acquired);
        const qint64 timed = leases.waitForLease(resource, waiter, 1001, 5000, 100);
        leases.evaluateWaits(1101);
        GrayEngine::WorkflowLeaseWaitResult timedResult;
        QVERIFY(leases.takeWaitResult(timed, &timedResult));
        QCOMPARE(timedResult.reason, GrayEngine::WorkflowLeaseWaitReason::TimedOut);
        QCOMPARE(timedResult.blockingOwner, blocker);

        const qint64 cancelled = leases.waitForLease(
            resource, waiter, 1200, 5000, 1000);
        QVERIFY(leases.cancelWait(cancelled));
        GrayEngine::WorkflowLeaseWaitResult cancelledResult;
        QVERIFY(leases.takeWaitResult(cancelled, &cancelledResult));
        QCOMPARE(cancelledResult.reason, GrayEngine::WorkflowLeaseWaitReason::Cancelled);
    }

    void coordinatorTimerWakesAWaiterAfterLeaseExpiry() {
        GrayEngine::RuntimeCoordinator coordinator;
        const auto luxur = startWaitingScript(coordinator, QStringLiteral("Luxur"));
        const auto croflux = startWaitingScript(coordinator, QStringLiteral("croflux"));
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const QString resource = QStringLiteral("master-train:healing");
        const auto held = coordinator.workflowLeases()->acquire(
            resource, luxur, nowMs, 100);
        QVERIFY(held.acquired);
        const qint64 waitId = coordinator.workflowLeases()->waitForLease(
            resource, croflux, nowMs + 1, 5000, 1000);
        QVERIFY(waitId > 0);
        QSignalSpy completed(coordinator.workflowLeases(),
                             &GrayEngine::WorkflowLeaseRegistry::waitCompleted);

        QTRY_VERIFY_WITH_TIMEOUT(completed.count() > 0, 1000);

        GrayEngine::WorkflowLeaseWaitResult result;
        QVERIFY(coordinator.workflowLeases()->takeWaitResult(waitId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowLeaseWaitReason::Acquired);
        QVERIFY(result.fencingToken > held.fencingToken);
        QCOMPARE(result.owner, croflux);
    }

    void pendingAndCompletedWaitStorageIsBounded() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto blocker = identities.scriptOwner(
            identities.beginSession(QStringLiteral("Luxur")), 1,
            QStringLiteral("master-train"));
        const auto waiter = identities.scriptOwner(
            identities.beginSession(QStringLiteral("croflux")), 1,
            QStringLiteral("master-train"));
        const QString blockedResource = QStringLiteral("master-train:blocked");
        QVERIFY(leases.acquire(blockedResource, blocker, 1000, 5000).acquired);

        for (int index = 0;
             index < GrayEngine::WorkflowLeaseRegistry::maximumPendingWaitCount();
             ++index) {
            QVERIFY(leases.waitForLease(
                blockedResource, waiter, 1001, 1000, 3000) > 0);
        }
        QString capacityError;
        QCOMPARE(leases.waitForLease(
            blockedResource, waiter, 1001, 1000, 3000, &capacityError), qint64(0));
        QVERIFY(capacityError.contains(QStringLiteral("capacity")));

        GrayEngine::WorkflowLeaseRegistry completed;
        qint64 firstId = 0;
        qint64 lastId = 0;
        for (int index = 0; index < 300; ++index) {
            const qint64 id = completed.waitForLease(
                QStringLiteral("master-train:immediate"), waiter,
                1000 + index, 5000, 1000);
            if (index == 0) firstId = id;
            lastId = id;
        }
        QCOMPARE(completed.completedWaitCount(),
                 GrayEngine::WorkflowLeaseRegistry::maximumCompletedWaitCount());
        GrayEngine::WorkflowLeaseWaitResult result;
        QVERIFY(!completed.takeWaitResult(firstId, &result));
        QVERIFY(completed.takeWaitResult(lastId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowLeaseWaitReason::Acquired);
    }
};

QTEST_GUILESS_MAIN(EngineWorkflowLifecycleTest)

#include "tst_engine_workflow_lifecycle.moc"
