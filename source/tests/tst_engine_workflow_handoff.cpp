#include <QtTest/QtTest>

#include <QSignalSpy>

#include "workflowleases.h"

class EngineWorkflowHandoffTest : public QObject {
    Q_OBJECT

private:
    struct Owners {
        GrayEngine::WorkflowOwnerIdentity source;
        GrayEngine::WorkflowOwnerIdentity target;
        GrayEngine::WorkflowOwnerIdentity intruder;
    };

    static Owners owners(GrayEngine::WorkflowIdentitySource& identities) {
        Owners result;
        result.source = identities.scriptOwner(
            identities.beginSession(QStringLiteral("Luxur")), 1,
            QStringLiteral("master-train"));
        result.target = identities.scriptOwner(
            identities.beginSession(QStringLiteral("croflux")), 1,
            QStringLiteral("master-train"));
        result.intruder = identities.scriptOwner(
            identities.beginSession(QStringLiteral("Braxa")), 1,
            QStringLiteral("master-train"));
        return result;
    }

private slots:
    void sourceRetainsAuthorityUntilTheIntendedTargetAcknowledges() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const QString resource = QStringLiteral("master-train:healing");
        const auto original = leases.acquire(resource, scripts.source, 1000, 5000);
        QVERIFY(original.acquired);
        QSignalSpy requested(&leases,
                             &GrayEngine::WorkflowLeaseRegistry::handoffRequested);
        QSignalSpy completed(&leases,
                             &GrayEngine::WorkflowLeaseRegistry::handoffCompleted);

        const auto request = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1100, 500);
        QCOMPARE(request.reason, GrayEngine::WorkflowHandoffReason::Requested);
        QVERIFY(request.handoffId > 0);
        QCOMPARE(requested.count(), 1);
        QVERIFY(leases.validate(resource, original.fencingToken, scripts.source, 1100));
        QVERIFY(!leases.validate(resource, original.fencingToken, scripts.target, 1100));

        const auto wrongTarget = leases.acknowledgeHandoff(
            request.handoffId, scripts.intruder, 1200, 5000);
        QCOMPARE(wrongTarget.reason, GrayEngine::WorkflowHandoffReason::WrongOwner);
        QCOMPARE(leases.pendingHandoffCount(), 1);
        QCOMPARE(completed.count(), 0);

        const auto acknowledged = leases.acknowledgeHandoff(
            request.handoffId, scripts.target, 1200, 5000);
        QCOMPARE(acknowledged.reason,
                 GrayEngine::WorkflowHandoffReason::Acknowledged);
        QVERIFY(acknowledged.fencingToken > original.fencingToken);
        QCOMPARE(completed.count(), 1);
        QVERIFY(!leases.validate(resource, original.fencingToken, scripts.source, 1200));
        QVERIFY(leases.validate(resource, acknowledged.fencingToken,
                                scripts.target, 1200));

        GrayEngine::WorkflowHandoffResult firstRead;
        GrayEngine::WorkflowHandoffResult secondRead;
        QVERIFY(leases.completedHandoffResult(request.handoffId, &firstRead));
        QVERIFY(leases.completedHandoffResult(request.handoffId, &secondRead));
        QCOMPARE(firstRead.fencingToken, secondRead.fencingToken);
        const auto completedWrongTarget = leases.acknowledgeHandoff(
            request.handoffId, scripts.intruder, 1201, 5000);
        QCOMPARE(completedWrongTarget.reason,
                 GrayEngine::WorkflowHandoffReason::WrongOwner);
        GrayEngine::WorkflowHandoffResult retained;
        QVERIFY(leases.takeHandoffResult(request.handoffId, &retained));
        QCOMPARE(retained.reason, GrayEngine::WorkflowHandoffReason::Acknowledged);
        QCOMPARE(retained.fencingToken, acknowledged.fencingToken);
    }

    void staleTokenAndWrongSourceCannotCreateAuthority() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto original = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 100);
        const auto replacement = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.target, 1101, 5000);
        QVERIFY(replacement.acquired);

        const auto stale = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.intruder, 1102, 500);
        QCOMPARE(stale.reason, GrayEngine::WorkflowHandoffReason::StaleLease);
        const auto wrongSource = leases.requestHandoff(
            replacement.fencingToken, scripts.source, scripts.intruder, 1102, 500);
        QCOMPARE(wrongSource.reason, GrayEngine::WorkflowHandoffReason::WrongOwner);
        QCOMPARE(leases.pendingHandoffCount(), 0);
    }

    void requestExpiryLeavesTheSourceLeaseIntact() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const QString resource = QStringLiteral("master-train:healing");
        const auto original = leases.acquire(resource, scripts.source, 1000, 5000);
        const auto request = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1100, 100);

        QCOMPARE(leases.pendingHandoffsForTarget(scripts.target, 1201).size(), 0);
        QVERIFY(leases.validate(resource, original.fencingToken, scripts.source, 1201));
        GrayEngine::WorkflowHandoffResult result;
        QVERIFY(leases.takeHandoffResult(request.handoffId, &result));
        QCOMPARE(result.reason,
                 GrayEngine::WorkflowHandoffReason::RequestExpired);
    }

    void leaseExpiryInvalidatesItsLongerHandoffRequest() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto original = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 100);
        const auto request = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1050, 1000);

        QCOMPARE(leases.pendingHandoffsForTarget(scripts.target, 1101).size(), 0);
        GrayEngine::WorkflowHandoffResult result;
        QVERIFY(leases.takeHandoffResult(request.handoffId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowHandoffReason::LeaseEnded);
        QCOMPARE(leases.activeCount(1101), 0);
    }

    void sourceAndTargetLifecycleEndsHaveDifferentResults() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const QString resource = QStringLiteral("master-train:healing");
        const auto original = leases.acquire(resource, scripts.source, 1000, 5000);
        const auto first = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1100, 500);

        QCOMPARE(leases.releaseOwner(scripts.target, 1150), 0);
        GrayEngine::WorkflowHandoffResult targetEnded;
        QVERIFY(leases.takeHandoffResult(first.handoffId, &targetEnded));
        QCOMPARE(targetEnded.reason, GrayEngine::WorkflowHandoffReason::TargetEnded);
        QVERIFY(leases.validate(resource, original.fencingToken, scripts.source, 1150));

        const auto second = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1200, 500);
        QCOMPARE(leases.releaseOwner(scripts.source, 1250), 1);
        GrayEngine::WorkflowHandoffResult sourceEnded;
        QVERIFY(leases.takeHandoffResult(second.handoffId, &sourceEnded));
        QCOMPARE(sourceEnded.reason, GrayEngine::WorkflowHandoffReason::SourceEnded);
        QCOMPARE(leases.activeCount(1250), 0);
    }

    void onlyTheSourceCanCancelAPendingHandoff() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto original = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 5000);
        const auto request = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1100, 500);

        const auto wrong = leases.cancelHandoff(
            request.handoffId, scripts.target, 1150);
        QCOMPARE(wrong.reason, GrayEngine::WorkflowHandoffReason::WrongOwner);
        QCOMPARE(leases.pendingHandoffCount(), 1);
        const auto cancelled = leases.cancelHandoff(
            request.handoffId, scripts.source, 1150);
        QCOMPARE(cancelled.reason, GrayEngine::WorkflowHandoffReason::Cancelled);
        QCOMPARE(leases.pendingHandoffCount(), 0);
    }

    void leaseEndSignalObservesTheLeaseAlreadyRemoved() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto original = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 5000);
        const auto request = leases.requestHandoff(
            original.fencingToken, scripts.source, scripts.target, 1100, 500);
        int activeAtCompletion = -1;
        GrayEngine::WorkflowHandoffReason reasonAtCompletion =
            GrayEngine::WorkflowHandoffReason::InvalidRequest;
        connect(&leases, &GrayEngine::WorkflowLeaseRegistry::handoffCompleted,
                &leases, [&](qint64 handoffId) {
            if (handoffId != request.handoffId) return;
            GrayEngine::WorkflowHandoffResult result;
            QVERIFY(leases.completedHandoffResult(handoffId, &result));
            reasonAtCompletion = result.reason;
            activeAtCompletion = leases.activeCount(1150);
        });

        QVERIFY(leases.release(
            original.fencingToken, scripts.source, 1150));

        QCOMPARE(reasonAtCompletion, GrayEngine::WorkflowHandoffReason::LeaseEnded);
        QCOMPARE(activeAtCompletion, 0);
    }

    void pendingRequestsAreDiscoverableByTargetInOrder() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto firstLease = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 5000);
        const auto secondLease = leases.acquire(
            QStringLiteral("master-train:banking"), scripts.intruder, 1000, 5000);
        const auto first = leases.requestHandoff(
            firstLease.fencingToken, scripts.source, scripts.target, 1100, 500);
        const auto second = leases.requestHandoff(
            secondLease.fencingToken, scripts.intruder, scripts.target, 1101, 500);

        const QList<GrayEngine::WorkflowHandoff> pending =
            leases.pendingHandoffsForTarget(scripts.target, 1102);
        QCOMPARE(pending.size(), 2);
        QCOMPARE(pending.at(0).handoffId, first.handoffId);
        QCOMPARE(pending.at(1).handoffId, second.handoffId);
    }

    void duplicateAndExcessPendingRequestsAreRejected() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const GrayEngine::WorkflowSessionIdentity session =
            identities.beginSession(QStringLiteral("Luxur"));
        const GrayEngine::WorkflowSessionIdentity targetSession =
            identities.beginSession(QStringLiteral("croflux"));

        for (int index = 0;
             index < GrayEngine::WorkflowLeaseRegistry::maximumPendingHandoffCount();
             ++index) {
            const auto source = identities.scriptOwner(
                session, index + 1, QStringLiteral("source"));
            const auto target = identities.scriptOwner(
                targetSession, index + 1, QStringLiteral("target"));
            const auto lease = leases.acquire(
                QStringLiteral("workflow:%1").arg(index), source, 1000, 5000);
            QVERIFY(lease.acquired);
            const auto request = leases.requestHandoff(
                lease.fencingToken, source, target, 1001, 5000);
            QCOMPARE(request.reason, GrayEngine::WorkflowHandoffReason::Requested);
            if (index == 0) {
                const auto duplicate = leases.requestHandoff(
                    lease.fencingToken, source, target, 1002, 5000);
                QCOMPARE(duplicate.reason,
                         GrayEngine::WorkflowHandoffReason::AlreadyPending);
            }
        }

        const auto extraSource = identities.scriptOwner(
            session, 10000, QStringLiteral("source"));
        const auto extraTarget = identities.scriptOwner(
            targetSession, 10000, QStringLiteral("target"));
        const auto extraLease = leases.acquire(
            QStringLiteral("workflow:extra"), extraSource, 1000, 5000);
        QVERIFY(extraLease.acquired);
        const auto excess = leases.requestHandoff(
            extraLease.fencingToken, extraSource, extraTarget, 1001, 5000);
        QCOMPARE(excess.reason, GrayEngine::WorkflowHandoffReason::Capacity);
    }

    void completedHandoffStorageIsBounded() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const Owners scripts = owners(identities);
        const auto original = leases.acquire(
            QStringLiteral("master-train:healing"), scripts.source, 1000, 5000);
        qint64 firstId = 0;
        qint64 lastId = 0;
        for (int index = 0; index < 300; ++index) {
            const auto request = leases.requestHandoff(
                original.fencingToken, scripts.source, scripts.target,
                1100 + index, 500);
            if (index == 0) firstId = request.handoffId;
            lastId = request.handoffId;
            QCOMPARE(leases.cancelHandoff(
                         request.handoffId, scripts.source, 1100 + index).reason,
                     GrayEngine::WorkflowHandoffReason::Cancelled);
        }

        QCOMPARE(leases.completedHandoffCount(),
                 GrayEngine::WorkflowLeaseRegistry::maximumCompletedHandoffCount());
        GrayEngine::WorkflowHandoffResult result;
        QVERIFY(!leases.takeHandoffResult(firstId, &result));
        QVERIFY(leases.takeHandoffResult(lastId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowHandoffReason::Cancelled);
    }
};

QTEST_APPLESS_MAIN(EngineWorkflowHandoffTest)

#include "tst_engine_workflow_handoff.moc"
