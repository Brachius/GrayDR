#include <QtTest/QtTest>

#include <QDateTime>

#include "characterruntime.h"
#include "enginesession.h"
#include "runtimecoordinator.h"
#include "workflowleases.h"

class EngineWorkflowHandoffRuntimeTest : public QObject {
    Q_OBJECT

private:
    static GrayEngine::CharacterRuntime* startScript(
            GrayEngine::RuntimeCoordinator& coordinator,
            const QString& character) {
        GrayEngine::CharacterRuntime* runtime = coordinator.addCharacter(character);
        QString error;
        if (!runtime->session()->run(QStringLiteral("dr.wait_prompt()"), &error))
            return nullptr;
        return runtime;
    }

private slots:
    void activeCrossCharacterScriptsCanRequestDiscoverAndAcknowledge() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = startScript(
            coordinator, QStringLiteral("croflux"));
        GrayEngine::CharacterRuntime* intruder = startScript(
            coordinator, QStringLiteral("Braxa"));
        QVERIFY(source != nullptr);
        QVERIFY(target != nullptr);
        QVERIFY(intruder != nullptr);
        const qint64 sourceId = source->session()->activeScriptId();
        const qint64 targetId = target->session()->activeScriptId();
        const auto sourceOwner = coordinator.workflowOwner(
            QStringLiteral("Luxur"), sourceId);
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), sourceOwner,
            QDateTime::currentMSecsSinceEpoch(), 15000);
        QVERIFY(lease.acquired);

        const auto request = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), targetId, 5000);
        QCOMPARE(request.reason, GrayEngine::WorkflowHandoffReason::Requested);
        const QList<GrayEngine::WorkflowHandoff> pending =
            coordinator.pendingWorkflowHandoffs(
                QStringLiteral("croflux"), targetId);
        QCOMPARE(pending.size(), 1);
        QCOMPARE(pending.first().handoffId, request.handoffId);

        const auto wrong = coordinator.acknowledgeWorkflowHandoff(
            QStringLiteral("Braxa"), intruder->session()->activeScriptId(),
            request.handoffId, 15000);
        QCOMPARE(wrong.reason, GrayEngine::WorkflowHandoffReason::WrongOwner);
        const auto acknowledged = coordinator.acknowledgeWorkflowHandoff(
            QStringLiteral("croflux"), targetId, request.handoffId, 15000);
        QCOMPARE(acknowledged.reason,
                 GrayEngine::WorkflowHandoffReason::Acknowledged);
        QVERIFY(acknowledged.fencingToken > lease.fencingToken);

        GrayEngine::WorkflowHandoffResult sourceRead;
        GrayEngine::WorkflowHandoffResult targetRead;
        GrayEngine::WorkflowHandoffResult intruderRead;
        QVERIFY(coordinator.workflowHandoffResult(
            QStringLiteral("Luxur"), sourceId, request.handoffId, &sourceRead));
        QVERIFY(coordinator.workflowHandoffResult(
            QStringLiteral("croflux"), targetId, request.handoffId, &targetRead));
        QVERIFY(!coordinator.workflowHandoffResult(
            QStringLiteral("Braxa"), intruder->session()->activeScriptId(),
            request.handoffId, &intruderRead));
        QCOMPARE(sourceRead.fencingToken, targetRead.fencingToken);
        const auto completedWrongTarget = coordinator.acknowledgeWorkflowHandoff(
            QStringLiteral("Braxa"), intruder->session()->activeScriptId(),
            request.handoffId, 15000);
        QCOMPARE(completedWrongTarget.reason,
                 GrayEngine::WorkflowHandoffReason::WrongOwner);
    }

    void guessedOrTerminalScriptIdsCannotBeHandoffParties() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = coordinator.addCharacter(
            QStringLiteral("croflux"));
        const qint64 sourceId = source->session()->activeScriptId();
        const auto sourceOwner = coordinator.workflowOwner(
            QStringLiteral("Luxur"), sourceId);
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), sourceOwner,
            QDateTime::currentMSecsSinceEpoch(), 15000);

        const auto guessed = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), 1, 5000);
        QCOMPARE(guessed.reason,
                 GrayEngine::WorkflowHandoffReason::InvalidRequest);

        QString error;
        QVERIFY2(target->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const qint64 terminalId = target->session()->activeScriptId();
        coordinator.stopScript(QStringLiteral("croflux"));
        const auto terminal = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), terminalId, 5000);
        QCOMPARE(terminal.reason,
                 GrayEngine::WorkflowHandoffReason::InvalidRequest);
    }

    void sourceEndMakesTheRetainedRequestUnacknowledgeable() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = startScript(
            coordinator, QStringLiteral("croflux"));
        const qint64 sourceId = source->session()->activeScriptId();
        const qint64 targetId = target->session()->activeScriptId();
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"),
            coordinator.workflowOwner(QStringLiteral("Luxur"), sourceId),
            QDateTime::currentMSecsSinceEpoch(), 15000);
        const auto request = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), targetId, 5000);

        coordinator.stopScript(QStringLiteral("Luxur"));

        const auto result = coordinator.acknowledgeWorkflowHandoff(
            QStringLiteral("croflux"), targetId, request.handoffId, 15000);
        QCOMPARE(result.reason, GrayEngine::WorkflowHandoffReason::SourceEnded);
        QCOMPARE(coordinator.workflowLeases()->activeCount(
                     QDateTime::currentMSecsSinceEpoch()), 0);
    }

    void targetEndCancelsTheRequestButLeavesTheSourceLease() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = startScript(
            coordinator, QStringLiteral("croflux"));
        const qint64 sourceId = source->session()->activeScriptId();
        const qint64 targetId = target->session()->activeScriptId();
        const auto sourceOwner = coordinator.workflowOwner(
            QStringLiteral("Luxur"), sourceId);
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"), sourceOwner,
            QDateTime::currentMSecsSinceEpoch(), 15000);
        const auto request = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), targetId, 5000);

        coordinator.stopScript(QStringLiteral("croflux"));

        GrayEngine::WorkflowHandoffResult result;
        QVERIFY(coordinator.workflowLeases()->takeHandoffResult(
            request.handoffId, &result));
        QCOMPARE(result.reason, GrayEngine::WorkflowHandoffReason::TargetEnded);
        QVERIFY(coordinator.workflowLeases()->validate(
            QStringLiteral("master-train:healing"), lease.fencingToken,
            sourceOwner, QDateTime::currentMSecsSinceEpoch()));
    }

    void replacementTargetScriptCannotAcknowledgeAnOlderTargetsRequest() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = startScript(
            coordinator, QStringLiteral("croflux"));
        const qint64 sourceId = source->session()->activeScriptId();
        const qint64 oldTargetId = target->session()->activeScriptId();
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"),
            coordinator.workflowOwner(QStringLiteral("Luxur"), sourceId),
            QDateTime::currentMSecsSinceEpoch(), 15000);
        const auto request = coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), oldTargetId, 5000);
        coordinator.stopScript(QStringLiteral("croflux"));
        QString error;
        QVERIFY2(target->session()->run(QStringLiteral("dr.wait_prompt()"), &error),
                 qPrintable(error));
        const qint64 replacementId = target->session()->activeScriptId();
        QVERIFY(replacementId != oldTargetId);

        const auto replacement = coordinator.acknowledgeWorkflowHandoff(
            QStringLiteral("croflux"), replacementId,
            request.handoffId, 15000);
        QCOMPARE(replacement.reason,
                 GrayEngine::WorkflowHandoffReason::WrongOwner);
        GrayEngine::WorkflowHandoffResult retained;
        QVERIFY(coordinator.workflowHandoffResult(
            QStringLiteral("Luxur"), sourceId, request.handoffId, &retained));
        QCOMPARE(retained.reason,
                 GrayEngine::WorkflowHandoffReason::TargetEnded);
    }

    void onlyTheActiveTargetCanDiscoverItsPendingRequests() {
        GrayEngine::RuntimeCoordinator coordinator;
        GrayEngine::CharacterRuntime* source = startScript(
            coordinator, QStringLiteral("Luxur"));
        GrayEngine::CharacterRuntime* target = startScript(
            coordinator, QStringLiteral("croflux"));
        const qint64 sourceId = source->session()->activeScriptId();
        const qint64 targetId = target->session()->activeScriptId();
        const auto lease = coordinator.workflowLeases()->acquire(
            QStringLiteral("master-train:healing"),
            coordinator.workflowOwner(QStringLiteral("Luxur"), sourceId),
            QDateTime::currentMSecsSinceEpoch(), 15000);
        coordinator.requestWorkflowHandoff(
            QStringLiteral("Luxur"), sourceId, lease.fencingToken,
            QStringLiteral("croflux"), targetId, 5000);

        QVERIFY(coordinator.pendingWorkflowHandoffs(
            QStringLiteral("croflux"), targetId + 1).isEmpty());
        QVERIFY(coordinator.pendingWorkflowHandoffs(
            QStringLiteral("missing"), 1).isEmpty());
        QCOMPARE(coordinator.pendingWorkflowHandoffs(
            QStringLiteral("croflux"), targetId).size(), 1);
    }
};

QTEST_GUILESS_MAIN(EngineWorkflowHandoffRuntimeTest)

#include "tst_engine_workflow_handoff_runtime.moc"
