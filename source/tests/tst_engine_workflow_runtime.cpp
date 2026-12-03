#include <QtTest/QtTest>

#include "characterruntime.h"
#include "enginesession.h"
#include "resourceleases.h"
#include "runtimecoordinator.h"
#include "workflowleases.h"
#include "workflowmessages.h"

class EngineWorkflowRuntimeTest : public QObject {
    Q_OBJECT

private slots:
    void coordinatorOwnsOneSharedRegistryAndIdentitySource() {
        GrayEngine::RuntimeCoordinator coordinator;

        QVERIFY(coordinator.workflowLeases() != nullptr);
        QCOMPARE(coordinator.workflowLeases(), coordinator.workflowLeases());
        QVERIFY(coordinator.workflowMessages() != nullptr);
        QCOMPARE(coordinator.workflowMessages(), coordinator.workflowMessages());
        QVERIFY(coordinator.workflowIdentitySource() != nullptr);
        QCOMPARE(coordinator.workflowIdentitySource(),
                 coordinator.workflowIdentitySource());
    }

    void characterRuntimesReceiveDistinctSessionGenerations() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* croflux = coordinator.addCharacter(
            QStringLiteral("croflux"));

        QVERIFY(luxur != nullptr);
        QVERIFY(croflux != nullptr);
        QVERIFY(luxur->workflowSessionIdentity().isValid());
        QVERIFY(croflux->workflowSessionIdentity().isValid());
        QVERIFY(luxur->workflowSessionIdentity().generation
                != croflux->workflowSessionIdentity().generation);
        QCOMPARE(luxur->workflowSessionIdentity().characterId,
                 QStringLiteral("Luxur"));
        QCOMPARE(croflux->workflowSessionIdentity().characterId,
                 QStringLiteral("croflux"));
    }

    void duplicateCharacterRegistrationKeepsItsOriginalGeneration() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* first = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        const qint64 generation = first->workflowSessionIdentity().generation;
        GrayEngine::CharacterRuntime* duplicate = coordinator.addCharacter(
            QStringLiteral("Luxur"));

        QCOMPARE(duplicate, first);
        QCOMPARE(duplicate->workflowSessionIdentity().generation, generation);
        QCOMPARE(coordinator.count(), 1);
    }

    void twoRuntimeOwnersContendThroughTheSharedWorkflowRegistry() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxurRuntime = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* crofluxRuntime = coordinator.addCharacter(
            QStringLiteral("croflux"));
        QString error;
        QVERIFY2(luxurRuntime->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        QVERIFY2(crofluxRuntime->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const auto luxur = coordinator.workflowOwner(
            QStringLiteral("Luxur"), luxurRuntime->session()->activeScriptId());
        const auto croflux = coordinator.workflowOwner(
            QStringLiteral("croflux"), crofluxRuntime->session()->activeScriptId());

        QVERIFY(luxur.isValid());
        QVERIFY(croflux.isValid());
        QVERIFY(luxur != croflux);
        const auto acquired = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), luxur, 1000, 5000);
        QVERIFY(acquired.acquired);
        const auto blocked = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), croflux, 1001, 5000);
        QVERIFY(!blocked.acquired);
        QCOMPARE(blocked.blockingOwner, luxur);
    }

    void localCommandResourceLeasesRemainIndependentPerCharacter() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* croflux = coordinator.addCharacter(
            QStringLiteral("croflux"));

        const auto first = luxur->session()->resourceLeases()->acquire(
            GrayEngine::CommandResource::Movement, QStringLiteral("script:1"),
            1000, 5000);
        const auto second = croflux->session()->resourceLeases()->acquire(
            GrayEngine::CommandResource::Movement, QStringLiteral("script:1"),
            1000, 5000);
        QVERIFY(first.acquired);
        QVERIFY(second.acquired);
    }

    void unknownCharacterCannotCreateAWorkflowOwner() {
        GrayEngine::RuntimeCoordinator coordinator;
        const auto owner = coordinator.workflowOwner(
            QStringLiteral("missing"), 1);
        QVERIFY(!owner.isValid());
    }

    void acceptedNoticeSurvivesTheSenderScriptEnding() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* jang = coordinator.addCharacter(
            QStringLiteral("Jang"));
        QString error;
        QVERIFY2(luxur->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        QVERIFY2(jang->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const qint64 luxurScriptId = luxur->session()->activeScriptId();
        const qint64 jangScriptId = jang->session()->activeScriptId();

        const auto sent = coordinator.sendWorkflowMessage(
            QStringLiteral("Luxur"), luxurScriptId, QStringLiteral("Jang"),
            QStringLiteral("handoff start"), 5000);
        QCOMPARE(sent.reason, GrayEngine::WorkflowMessageReason::Sent);
        coordinator.stopScript(QStringLiteral("Luxur"));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 1);

        GrayEngine::WorkflowMessage received;
        QVERIFY(coordinator.takeNextWorkflowMessage(
            QStringLiteral("Jang"), jangScriptId, &received));
        QCOMPARE(received.sourceOwner.characterId, QStringLiteral("Luxur"));
        QCOMPARE(received.text, QStringLiteral("handoff start"));
        coordinator.stopScript(QStringLiteral("Jang"));
    }

    void targetScriptEndingDropsItsMailboxBeforeReplacementStarts() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* luxur = coordinator.addCharacter(
            QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* jang = coordinator.addCharacter(
            QStringLiteral("Jang"));
        QString error;
        QVERIFY2(luxur->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        QVERIFY2(jang->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));

        QCOMPARE(coordinator.sendWorkflowMessage(
                     QStringLiteral("Luxur"), luxur->session()->activeScriptId(),
                     QStringLiteral("Jang"), QStringLiteral("handoff ready"),
                     5000).reason,
                 GrayEngine::WorkflowMessageReason::Sent);
        coordinator.stopScript(QStringLiteral("Jang"));
        QCOMPARE(coordinator.workflowMessages()->pendingCount(), 0);

        QVERIFY2(jang->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        GrayEngine::WorkflowMessage stale;
        QVERIFY(!coordinator.takeNextWorkflowMessage(
            QStringLiteral("Jang"), jang->session()->activeScriptId(), &stale));
        coordinator.stopScript(QStringLiteral("Luxur"));
        coordinator.stopScript(QStringLiteral("Jang"));
    }
};

QTEST_APPLESS_MAIN(EngineWorkflowRuntimeTest)

#include "tst_engine_workflow_runtime.moc"
