#include <QtTest/QtTest>

#include "workflowleases.h"

class EngineWorkflowLeasesTest : public QObject {
    Q_OBJECT

private:
    static GrayEngine::WorkflowOwnerIdentity owner(
            GrayEngine::WorkflowIdentitySource& identities,
            const QString& character, qint64 scriptId,
            const QString& scriptName = QStringLiteral("master-train")) {
        return identities.scriptOwner(
            identities.beginSession(character), scriptId, scriptName);
    }

private slots:
    void identityIsUniqueAcrossCharactersAndSessionGenerations() {
        GrayEngine::WorkflowIdentitySource identities;
        const GrayEngine::WorkflowSessionIdentity luxurSession =
            identities.beginSession(QStringLiteral("Luxur"));
        const GrayEngine::WorkflowSessionIdentity crofluxSession =
            identities.beginSession(QStringLiteral("croflux"));
        const GrayEngine::WorkflowSessionIdentity restartedLuxur =
            identities.beginSession(QStringLiteral("Luxur"));

        const GrayEngine::WorkflowOwnerIdentity luxur = identities.scriptOwner(
            luxurSession, 1, QStringLiteral("master-train"));
        const GrayEngine::WorkflowOwnerIdentity croflux = identities.scriptOwner(
            crofluxSession, 1, QStringLiteral("master-train"));
        const GrayEngine::WorkflowOwnerIdentity luxurAfterRestart = identities.scriptOwner(
            restartedLuxur, 1, QStringLiteral("master-train"));

        QVERIFY(luxur.isValid());
        QVERIFY(croflux.isValid());
        QVERIFY(luxurAfterRestart.isValid());
        QVERIFY(luxur != croflux);
        QVERIFY(luxur != luxurAfterRestart);
        QVERIFY(croflux != luxurAfterRestart);
        QVERIFY(luxur.key() != croflux.key());
        QVERIFY(luxur.key() != luxurAfterRestart.key());
        QCOMPARE(luxur.characterId, QStringLiteral("Luxur"));
        QCOMPARE(luxur.scriptId, qint64(1));
        QCOMPARE(luxur.scriptName, QStringLiteral("master-train"));
    }

    void contentionReportsTheExactBlockingOwnerAndExpiry() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const auto croflux = owner(identities, QStringLiteral("croflux"), 1);

        const auto acquired = leases.acquire(
            QStringLiteral("master-train:healing-handoff"), luxur, 1000, 5000);
        QVERIFY(acquired.acquired);
        QVERIFY(acquired.fencingToken > 0);
        QCOMPARE(acquired.expiresAtMs, qint64(6000));

        const auto blocked = leases.acquire(
            QStringLiteral("master-train:healing-handoff"), croflux, 1100, 5000);
        QVERIFY(!blocked.acquired);
        QCOMPARE(blocked.reason, GrayEngine::WorkflowLeaseReason::Busy);
        QCOMPARE(blocked.blockingOwner, luxur);
        QCOMPARE(blocked.expiresAtMs, qint64(6000));
    }

    void expiryIssuesANewerFenceAndRejectsTheStaleOwner() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const auto croflux = owner(identities, QStringLiteral("croflux"), 1);
        const QString resource = QStringLiteral("master-train:healing-handoff");

        const auto first = leases.acquire(resource, luxur, 1000, 1000);
        QVERIFY(leases.validate(resource, first.fencingToken, luxur, 1999));

        const auto replacement = leases.acquire(resource, croflux, 2000, 5000);
        QVERIFY(replacement.acquired);
        QVERIFY(replacement.fencingToken > first.fencingToken);
        QVERIFY(!leases.validate(resource, first.fencingToken, luxur, 2000));
        QVERIFY(!leases.renew(first.fencingToken, luxur, 2000, 1000));
        QVERIFY(!leases.release(first.fencingToken, luxur));
        QVERIFY(leases.validate(resource, replacement.fencingToken, croflux, 2000));
    }

    void differentWorkflowNamesRemainIndependent() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const auto croflux = owner(identities, QStringLiteral("croflux"), 1);

        QVERIFY(leases.acquire(QStringLiteral("master-train:healing"),
                               luxur, 1000, 5000).acquired);
        QVERIFY(leases.acquire(QStringLiteral("master-train:banking"),
                               croflux, 1000, 5000).acquired);
        QCOMPARE(leases.activeCount(1000), 2);
    }

    void sameOwnerAcquireRenewsWithoutChangingTheFence() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const QString resource = QStringLiteral("master-train:healing");

        const auto first = leases.acquire(resource, luxur, 1000, 1000);
        const auto renewed = leases.acquire(resource, luxur, 1500, 5000);
        QVERIFY(renewed.acquired);
        QCOMPARE(renewed.reason, GrayEngine::WorkflowLeaseReason::Renewed);
        QCOMPARE(renewed.fencingToken, first.fencingToken);
        QCOMPARE(renewed.expiresAtMs, qint64(6500));
    }

    void renewAndReleaseAreOwnerBound() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const auto croflux = owner(identities, QStringLiteral("croflux"), 1);
        const QString resource = QStringLiteral("master-train:healing");
        const auto acquired = leases.acquire(resource, luxur, 1000, 1000);

        QVERIFY(!leases.renew(acquired.fencingToken, croflux, 1100, 5000));
        QVERIFY(!leases.release(acquired.fencingToken, croflux));
        QVERIFY(leases.renew(acquired.fencingToken, luxur, 1100, 5000));
        QVERIFY(leases.release(acquired.fencingToken, luxur));
        QCOMPARE(leases.activeCount(1101), 0);
    }

    void invalidRequestsAreRejected() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);
        const QString tooLong(
            GrayEngine::WorkflowLeaseRegistry::maximumResourceNameLength() + 1,
            QLatin1Char('x'));

        QCOMPARE(leases.acquire(QString(), luxur, 1000, 5000).reason,
                 GrayEngine::WorkflowLeaseReason::InvalidRequest);
        QCOMPARE(leases.acquire(QStringLiteral("bad resource"), luxur, 1000, 5000).reason,
                 GrayEngine::WorkflowLeaseReason::InvalidRequest);
        QCOMPARE(leases.acquire(tooLong, luxur, 1000, 5000).reason,
                 GrayEngine::WorkflowLeaseReason::InvalidRequest);
        QCOMPARE(leases.acquire(QStringLiteral("valid"), luxur, 1000, 0).reason,
                 GrayEngine::WorkflowLeaseReason::InvalidRequest);
        QCOMPARE(leases.activeCount(1000), 0);
    }

    void activeRegistryCapacityIsBounded() {
        GrayEngine::WorkflowIdentitySource identities;
        GrayEngine::WorkflowLeaseRegistry leases;
        const auto luxur = owner(identities, QStringLiteral("Luxur"), 1);

        for (int index = 0;
             index < GrayEngine::WorkflowLeaseRegistry::maximumActiveLeaseCount();
             ++index) {
            QVERIFY(leases.acquire(QStringLiteral("workflow:%1").arg(index),
                                   luxur, 1000, 5000).acquired);
        }
        const auto overflow = leases.acquire(
            QStringLiteral("workflow:overflow"), luxur, 1000, 5000);
        QVERIFY(!overflow.acquired);
        QCOMPARE(overflow.reason, GrayEngine::WorkflowLeaseReason::Capacity);
    }
};

QTEST_APPLESS_MAIN(EngineWorkflowLeasesTest)

#include "tst_engine_workflow_leases.moc"
