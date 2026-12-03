#include <QtTest/QtTest>

#include <QDateTime>

#include "commandrouter.h"
#include "enginesession.h"
#include "reconnectcontroller.h"
#include "resourceleases.h"
#include "scriptsupervisor.h"
#include "sessionstate.h"

#include <functional>

// Reconnect test scheduler: records every requested delay and lets the
// test fire the pending callback by hand (no wall clock).
struct FakeReconnectScheduler {
    QList<int> delays;
    std::function<void()> pending;
    void install(GrayEngine::ReconnectController* controller) {
        controller->setScheduler([this](int delayMs,
                                        std::function<void()> callback) {
            delays.append(delayMs);
            pending = std::move(callback);
        });
    }
    void fire() {
        std::function<void()> callback = std::move(pending);
        pending = nullptr;
        if (callback) callback();
    }
};

class EngineSupervisionTest : public QObject {
    Q_OBJECT

private slots:
    void ordersPrioritiesStably() {
        GrayEngine::CommandRouter router;

        GrayEngine::CommandIntent background;
        background.text = QStringLiteral("background-one");
        background.priority = GrayEngine::CommandPriority::Background;
        QVERIFY(router.submit(background) > 0);

        GrayEngine::CommandIntent urgent;
        urgent.text = QStringLiteral("urgent");
        urgent.priority = GrayEngine::CommandPriority::Urgent;
        QVERIFY(router.submit(urgent) > 0);

        background.text = QStringLiteral("background-two");
        QVERIFY(router.submit(background) > 0);

        router.markConnected();
        QCOMPARE(router.takeReady().text, QStringLiteral("urgent"));
        QCOMPARE(router.takeReady().text, QStringLiteral("background-one"));
        QCOMPARE(router.takeReady().text, QStringLiteral("background-two"));
    }

    void gatesTheLaneOnPromptOrResponseCompletion() {
        GrayEngine::CommandRouter router;
        router.markConnected();

        GrayEngine::CommandIntent promptCommand;
        promptCommand.text = QStringLiteral("look");
        promptCommand.completionPolicy = GrayEngine::CommandCompletionPolicy::Prompt;
        const qint64 promptId = router.submit(promptCommand);

        GrayEngine::CommandIntent following;
        following.text = QStringLiteral("north");
        // Typed input is exempt from the lane gate (2026-09-14); the
        // gate rule under test is for script commands.
        following.source = GrayEngine::CommandSource::Script;
        QVERIFY(router.submit(following) > 0);

        QCOMPARE(router.takeReady().id, promptId);
        QVERIFY(router.waitingForCompletion());
        QVERIFY(!router.canDispatch());
        router.notifyPrompt();
        QVERIFY(!router.waitingForCompletion());
        QCOMPARE(router.takeReady().text, QStringLiteral("north"));

        GrayEngine::CommandIntent responseCommand;
        responseCommand.text = QStringLiteral("get sword");
        responseCommand.completionPolicy = GrayEngine::CommandCompletionPolicy::Response;
        const qint64 responseId = router.submit(responseCommand);
        QCOMPARE(router.takeReady().id, responseId);
        router.notifyPrompt();
        QVERIFY(router.waitingForCompletion());
        QVERIFY(router.complete(responseId));
        QVERIFY(!router.waitingForCompletion());
    }

    void cancellationContextDropsOnlyOwnedWorkAndReleasesTheLane() {
        GrayEngine::CommandRouter router;
        router.markConnected();

        GrayEngine::CommandIntent active;
        active.text = QStringLiteral("prepare spell");
        active.owner = QStringLiteral("script-a");
        active.cancellationContext = QStringLiteral("script-a:1");
        active.completionPolicy = GrayEngine::CommandCompletionPolicy::Response;
        const qint64 activeId = router.submit(active);
        QCOMPARE(router.takeReady().id, activeId);

        GrayEngine::CommandIntent stale = active;
        stale.text = QStringLiteral("cast");
        QVERIFY(router.submit(stale) > 0);

        GrayEngine::CommandIntent survivor;
        survivor.text = QStringLiteral("look");
        survivor.source = GrayEngine::CommandSource::Manual;
        survivor.owner = QStringLiteral("graydr-command-line");
        QVERIFY(router.submit(survivor) > 0);

        QCOMPARE(router.cancelContext(QStringLiteral("script-a:1")), 2);
        QVERIFY(!router.waitingForCompletion());
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeReady().text, QStringLiteral("look"));
    }

    void validatesLeaseClaimsAndReportsContention() {
        GrayEngine::ResourceLeaseManager leases;
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const GrayEngine::LeaseAcquireResult first = leases.acquire(
            GrayEngine::CommandResource::Movement, QStringLiteral("script-a"),
            nowMs, 50000);
        QVERIFY(first.acquired);
        QVERIFY(first.token > 0);

        const GrayEngine::LeaseAcquireResult blocked = leases.acquire(
            GrayEngine::CommandResource::Movement, QStringLiteral("script-b"),
            nowMs + 1, 50000);
        QVERIFY(!blocked.acquired);
        QCOMPARE(blocked.blockingOwner, QStringLiteral("script-a"));

        GrayEngine::CommandRouter router;
        router.setLeaseManager(&leases);
        GrayEngine::CommandIntent movement;
        movement.text = QStringLiteral("north");
        movement.source = GrayEngine::CommandSource::Script;
        movement.owner = QStringLiteral("script-a");
        movement.commandClass = GrayEngine::CommandClass::Movement;
        QCOMPARE(router.submit(movement), qint64(0));
        QCOMPARE(router.lastRejection(), QStringLiteral("missing movement lease"));

        movement.leaseToken = first.token + 1;
        QCOMPARE(router.submit(movement), qint64(0));
        QCOMPARE(router.lastRejection(), QStringLiteral("invalid movement lease"));

        movement.leaseToken = first.token;
        QVERIFY(router.submit(movement) > 0);

        QCOMPARE(leases.releaseOwner(QStringLiteral("script-a")), 1);
        QVERIFY(!leases.validate(GrayEngine::CommandResource::Movement,
                                 first.token, QStringLiteral("script-a"), nowMs + 2));

        GrayEngine::ResourceLeaseManager expiryLeases;
        const GrayEngine::LeaseAcquireResult expiredOwner = expiryLeases.acquire(
            GrayEngine::CommandResource::Inventory, QStringLiteral("script-a"), 2000, 10);
        QVERIFY(expiredOwner.acquired);
        const GrayEngine::LeaseAcquireResult afterExpiry = expiryLeases.acquire(
            GrayEngine::CommandResource::Inventory, QStringLiteral("script-b"), 2011, 100);
        QVERIFY(afterExpiry.acquired);
    }

    void transfersALeaseOnlyAfterAcknowledgedHandoff() {
        GrayEngine::ResourceLeaseManager leases;
        const GrayEngine::LeaseAcquireResult original = leases.acquire(
            GrayEngine::CommandResource::Combat, QStringLiteral("script-a"), 1000, 1000);
        const qint64 handoffId = leases.requestHandoff(
            original.token, QStringLiteral("script-a"), QStringLiteral("script-b"),
            1100, 500);
        QVERIFY(handoffId > 0);
        QVERIFY(leases.validate(GrayEngine::CommandResource::Combat,
                                original.token, QStringLiteral("script-a"), 1100));
        QVERIFY(!leases.validate(GrayEngine::CommandResource::Combat,
                                 original.token, QStringLiteral("script-b"), 1100));

        const GrayEngine::LeaseAcquireResult wrongOwner = leases.acknowledgeHandoff(
            handoffId, QStringLiteral("script-c"), 1200, 1000);
        QVERIFY(!wrongOwner.acquired);

        const GrayEngine::LeaseAcquireResult transferred = leases.acknowledgeHandoff(
            handoffId, QStringLiteral("script-b"), 1200, 1000);
        QVERIFY(transferred.acquired);
        QVERIFY(transferred.token != original.token);
        QVERIFY(!leases.validate(GrayEngine::CommandResource::Combat,
                                 original.token, QStringLiteral("script-a"), 1200));
        QVERIFY(leases.validate(GrayEngine::CommandResource::Combat,
                                transferred.token, QStringLiteral("script-b"), 1200));
    }

    void keepsCharacterLanesIsolated() {
        GrayEngine::CommandRouter first;
        GrayEngine::CommandRouter second;
        first.markConnected();
        second.markConnected();

        GrayEngine::CommandIntent held;
        held.text = QStringLiteral("first-look");
        held.completionPolicy = GrayEngine::CommandCompletionPolicy::Prompt;
        first.submit(held);
        QCOMPARE(first.takeReady().text, QStringLiteral("first-look"));

        second.submit(QStringLiteral("second-look"), GrayEngine::CommandSource::Script);
        QVERIFY(!first.canDispatch());
        QVERIFY(second.canDispatch());
        QCOMPARE(second.takeReady().text, QStringLiteral("second-look"));
    }

    void engineSessionReleasesAResponseGateBeforeDispatchingTheNextCommand() {
        GrayEngine::EngineSession session;
        QSignalSpy dispatched(&session, &GrayEngine::EngineSession::commandDispatched);
        session.notifyConnected();

        GrayEngine::ResponseTransactionOptions options;
        options.timeoutMs = 0;
        options.dispatchTimeoutMs = 0;
        options.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("look"), {}, options, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        QCOMPARE(dispatched.count(), 1);
        QVERIFY(session.commandRouter()->waitingForCompletion());

        QVERIFY(session.submitCommand(QStringLiteral("north"),
                                      GrayEngine::CommandSource::Script));
        QCOMPARE(dispatched.count(), 1);
        session.notifyPrompt();
        QCOMPARE(dispatched.count(), 2);
        QVERIFY(!session.commandRouter()->waitingForCompletion());

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    void stoppingOrFailingLuaCannotDispatchItsQueuedCommandsLater() {
        GrayEngine::EngineSession stopped;
        QString error;
        QVERIFY2(stopped.run(QStringLiteral("dr.send('north'); dr.wait_prompt()"), &error),
                 qPrintable(error));
        QCOMPARE(stopped.commandRouter()->pendingCount(), 1);
        stopped.stopScript();
        QCOMPARE(stopped.commandRouter()->pendingCount(), 0);
        stopped.notifyConnected();
        QVERIFY(!stopped.commandRouter()->canDispatch());

        GrayEngine::EngineSession failed;
        QVERIFY(!failed.run(QStringLiteral("dr.send('south'); error('fixture failure')"),
                            &error));
        QCOMPARE(failed.commandRouter()->pendingCount(), 0);
        failed.notifyConnected();
        QVERIFY(!failed.commandRouter()->canDispatch());
    }

    void scriptCompletionReleasesEveryOwnedLease() {
        GrayEngine::EngineSession session;
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        QString error;
        QVERIFY2(session.run(QStringLiteral("dr.wait_prompt()"), &error), qPrintable(error));
        const qint64 scriptId = session.activeScriptId();
        QVERIFY(scriptId > 0);
        const QString owner = session.scriptSupervisor()->record(scriptId).owner;
        QVERIFY(session.resourceLeases()->acquire(
            GrayEngine::CommandResource::Hands, owner,
            nowMs, 50000).acquired);
        QCOMPARE(session.resourceLeases()->activeCount(nowMs), 1);

        session.notifyPrompt();
        QCOMPARE(session.resourceLeases()->activeCount(nowMs + 1), 0);
    }

    void supervisorOwnsPriorityCancellationAndLeaseCleanup() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::ResourceLeaseManager leases;
        router.setLeaseManager(&leases);
        GrayEngine::ScriptSupervisor supervisor(&router, &leases);
        router.markConnected();
        state.setRoundtime(1000);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

        const GrayEngine::ScriptRecord script = supervisor.start(
            QStringLiteral("trainer"), GrayEngine::CommandPriority::Foreground, nowMs);
        QVERIFY(script.id > 0);
        QCOMPARE(script.owner, QStringLiteral("script:1"));
        QCOMPARE(script.cancellationContext, QStringLiteral("script:1"));

        const GrayEngine::LeaseAcquireResult movement = supervisor.acquire(
            script.id, GrayEngine::CommandResource::Movement, nowMs, 5000);
        QVERIFY(movement.acquired);
        GrayEngine::CommandIntent command = supervisor.commandIntent(
            script.id, QStringLiteral("north"), GrayEngine::CommandClass::Movement,
            GrayEngine::CommandCompletionPolicy::Prompt, movement.token);
        QCOMPARE(command.priority, GrayEngine::CommandPriority::Foreground);
        QVERIFY(router.submit(command) > 0);
        QCOMPARE(router.pendingCount(), 1);

        QVERIFY(supervisor.stop(script.id, nowMs + 1));
        QCOMPARE(router.pendingCount(), 0);
        QCOMPARE(leases.activeCount(nowMs + 1), 0);
        QCOMPARE(supervisor.record(script.id).state,
                 GrayEngine::ScriptLifecycleState::Stopped);
    }

    void successfulFinishPreservesAcceptedGeneralCommands() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::ResourceLeaseManager leases;
        router.setLeaseManager(&leases);
        GrayEngine::ScriptSupervisor supervisor(&router, &leases);
        router.markConnected();
        state.setRoundtime(1000);

        const GrayEngine::ScriptRecord script = supervisor.start(
            QStringLiteral("one-shot"), GrayEngine::CommandPriority::Normal, 1000);
        const GrayEngine::CommandIntent command = supervisor.commandIntent(
            script.id, QStringLiteral("look"));
        QVERIFY(router.submit(command) > 0);
        QCOMPARE(router.pendingCount(), 1);

        QVERIFY(supervisor.finish(script.id, true, QString(), 1001));
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QStringLiteral("look"));
    }

    void failedFinishCancelsAcceptedCommands() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::ResourceLeaseManager leases;
        router.setLeaseManager(&leases);
        GrayEngine::ScriptSupervisor supervisor(&router, &leases);
        router.markConnected();
        state.setRoundtime(1000);

        const GrayEngine::ScriptRecord script = supervisor.start(
            QStringLiteral("broken"), GrayEngine::CommandPriority::Normal, 1000);
        QVERIFY(router.submit(supervisor.commandIntent(
            script.id, QStringLiteral("look"))) > 0);

        QVERIFY(supervisor.finish(script.id, false, QStringLiteral("boom"), 1001));
        QCOMPARE(router.pendingCount(), 0);
    }

    void completedScriptHistoryIsBounded() {
        GrayEngine::CommandRouter router;
        GrayEngine::ResourceLeaseManager leases;
        GrayEngine::ScriptSupervisor supervisor(&router, &leases);

        for (int index = 0; index < 300; ++index) {
            const GrayEngine::ScriptRecord script = supervisor.start(
                QStringLiteral("completed-%1").arg(index),
                GrayEngine::CommandPriority::Normal, 1000 + index * 2);
            QVERIFY(supervisor.finish(script.id, true, QString(), 1001 + index * 2));
        }

        QCOMPARE(supervisor.records().size(),
                 GrayEngine::ScriptSupervisor::completedHistoryLimit());
        QCOMPARE(supervisor.record(300).name, QStringLiteral("completed-299"));
        QCOMPARE(supervisor.record(1).state,
                 GrayEngine::ScriptLifecycleState::Unknown);
    }

    void supervisorHandoffRequiresTheTargetScriptToAcknowledge() {
        GrayEngine::CommandRouter router;
        GrayEngine::ResourceLeaseManager leases;
        GrayEngine::ScriptSupervisor supervisor(&router, &leases);
        const GrayEngine::ScriptRecord first = supervisor.start(
            QStringLiteral("combat"), GrayEngine::CommandPriority::Urgent, 1000);
        const GrayEngine::ScriptRecord second = supervisor.start(
            QStringLiteral("cleanup"), GrayEngine::CommandPriority::Normal, 1001);
        const GrayEngine::LeaseAcquireResult lease = supervisor.acquire(
            first.id, GrayEngine::CommandResource::Hands, 1010, 5000);
        const qint64 handoffId = supervisor.requestHandoff(
            first.id, lease.token, second.id, 1020, 1000);
        QVERIFY(handoffId > 0);

        const GrayEngine::LeaseAcquireResult transferred = supervisor.acknowledgeHandoff(
            second.id, handoffId, 1030, 5000);
        QVERIFY(transferred.acquired);
        QVERIFY(leases.validate(GrayEngine::CommandResource::Hands,
                                transferred.token, second.owner, 1030));
        QVERIFY(!leases.validate(GrayEngine::CommandResource::Hands,
                                 lease.token, first.owner, 1030));

        QVERIFY(supervisor.finish(second.id, true, QString(), 1040));
        QCOMPARE(leases.activeCount(1040), 0);
        QCOMPARE(supervisor.record(second.id).state,
                 GrayEngine::ScriptLifecycleState::Finished);
    }

    void luaAcquiresALeaseAndSubmitsAClassifiedPromptCommand() {
        GrayEngine::EngineSession session;
        QSignalSpy dispatched(&session, &GrayEngine::EngineSession::commandDispatched);
        session.notifyConnected();

        QString error;
        QVERIFY2(session.run(QStringLiteral(
            "local l=dr.acquire_lease('movement', 5000); "
            "assert(l.acquired and l.token > 0 and l.blocking_owner == ''); "
            "local id=dr.send('north', {class='movement', priority='foreground', "
            "  completion='prompt', lease_token=l.token}); "
            "assert(id > 0); dr.wait_prompt()"), &error), qPrintable(error));
        QCOMPARE(dispatched.count(), 1);
        QCOMPARE(dispatched.at(0).at(4).toString(), QStringLiteral("script:1"));
        QVERIFY(session.commandRouter()->waitingForCompletion());
        QVERIFY(session.activeScriptId() > 0);

        // The prompt that completes the final command is the finish
        // boundary (2026-09-13); no second prompt is needed.
        session.notifyPrompt();
        QVERIFY(!session.scriptRunning());
        QVERIFY(!session.commandRouter()->waitingForCompletion());
        QCOMPARE(session.resourceLeases()->activeCount(
                     QDateTime::currentMSecsSinceEpoch()), 0);
    }

    void luaRejectsAClassifiedCommandWithoutItsLease() {
        GrayEngine::EngineSession session;
        QSignalSpy dispatched(&session, &GrayEngine::EngineSession::commandDispatched);
        session.notifyConnected();

        QString error;
        QVERIFY(!session.run(QStringLiteral(
            "dr.send('north', {class='movement', completion='prompt'})"), &error));
        QVERIFY(error.contains(QStringLiteral("missing movement lease")));
        QCOMPARE(dispatched.count(), 0);
        QCOMPARE(session.activeScriptId(), qint64(0));
    }

    void luaCommandUsesTheSameLeaseBoundaryAsLuaSend() {
        GrayEngine::EngineSession rejected;
        rejected.notifyConnected();
        QSignalSpy rejectedDispatch(&rejected,
                                    &GrayEngine::EngineSession::commandDispatched);
        QString error;
        QVERIFY(!rejected.run(QStringLiteral(
            "dr.command('north', nil, {class='movement', timeout_ms=0, "
            "dispatch_timeout_ms=0})"), &error));
        QVERIFY(error.contains(QStringLiteral("missing movement lease")));
        QCOMPARE(rejectedDispatch.count(), 0);

        GrayEngine::EngineSession accepted;
        accepted.notifyConnected();
        QSignalSpy acceptedDispatch(&accepted,
                                    &GrayEngine::EngineSession::commandDispatched);
        QVERIFY2(accepted.run(QStringLiteral(
            "local l=dr.acquire_lease('movement', 5000); "
            "local r=dr.command('north', nil, {class='movement', "
            "  lease_token=l.token, timeout_ms=0, dispatch_timeout_ms=0}); "
            "assert(r.reason=='prompt' and r.command_owner=='script:1')"), &error),
            qPrintable(error));
        QCOMPARE(acceptedDispatch.count(), 1);
        accepted.notifyPrompt();
        QVERIFY(!accepted.scriptRunning());
        QCOMPARE(accepted.resourceLeases()->activeCount(
                     QDateTime::currentMSecsSinceEpoch()), 0);
    }

    // ---- Automatic reconnect policy (2026-09-12) ----------------------

    void reconnectStaysOffUnlessOptedIn() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        QSignalSpy scheduled(&controller,
                             &GrayEngine::ReconnectController::attemptScheduled);
        QSignalSpy suppressed(&controller,
                              &GrayEngine::ReconnectController::suppressed);
        controller.configure(false, 45, 5);
        controller.onDisconnected(false);
        QCOMPARE(scheduled.count(), 0);
        QCOMPARE(suppressed.count(), 1);
        QCOMPARE(suppressed.first().first().toString(),
                 QStringLiteral("auto_reconnect off"));
        QVERIFY(scheduler.delays.isEmpty());
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
    }

    void userQuitSuppressesReconnectButALaterCommandClearsIt() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        controller.configure(true, 45, 5);
        QSignalSpy scheduled(&controller,
                             &GrayEngine::ReconnectController::attemptScheduled);
        QSignalSpy suppressed(&controller,
                              &GrayEngine::ReconnectController::suppressed);

        // Typed quit -> the drop is the user's own.
        controller.noteUserQuit();
        controller.onDisconnected(true);
        QCOMPARE(scheduled.count(), 0);
        QCOMPARE(suppressed.count(), 1);
        QCOMPARE(suppressed.first().first().toString(),
                 QStringLiteral("user quit"));
        // The note is consumed by that drop.
        QVERIFY(!controller.userQuitNoted());

        // A quit the game refused, followed by ordinary play, must not
        // suppress a real drop later.
        controller.noteUserQuit();
        controller.noteUserCommand();
        controller.onDisconnected(true);
        QCOMPARE(scheduled.count(), 1);
        QCOMPARE(suppressed.count(), 1);

        // Shutdown never reconnects, even mid-wait.
        controller.noteShutdown();
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
        scheduler.fire();
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
        controller.onDisconnected(false);
        QCOMPARE(scheduled.count(), 1);
        QCOMPARE(suppressed.last().first().toString(), QStringLiteral("shutdown"));
    }

    void reconnectBacksOffPerAttemptAndGivesUpAtTheBound() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        controller.configure(true, 45, 3);
        QSignalSpy requested(&controller,
                             &GrayEngine::ReconnectController::reconnectRequested);
        QSignalSpy gaveUp(&controller, &GrayEngine::ReconnectController::gaveUp);
        QSignalSpy notes(&controller, &GrayEngine::ReconnectController::note);

        controller.onDisconnected(true);
        QCOMPARE(scheduler.delays, QList<int>() << 45000);
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Waiting);
        QCOMPARE(requested.count(), 0);

        scheduler.fire();
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.last().first().toInt(), 1);
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Connecting);

        // Login refused by the auth server: 2x grace before attempt 2.
        controller.onAttemptFailed(QStringLiteral("auth refused"));
        QCOMPARE(scheduler.delays, QList<int>() << 45000 << 90000);
        scheduler.fire();
        QCOMPARE(requested.count(), 2);

        // Socket connected but the game dropped it before the first
        // prompt (character still counted as logged in): same failure.
        controller.onDisconnected(false);
        QCOMPARE(scheduler.delays, QList<int>() << 45000 << 90000 << 135000);
        scheduler.fire();
        QCOMPARE(requested.count(), 3);

        controller.onAttemptFailed(QStringLiteral("still refused"));
        QCOMPARE(scheduler.delays.size(), 3);
        QCOMPARE(gaveUp.count(), 1);
        QVERIFY(gaveUp.first().first().toString().contains(
            QStringLiteral("Giving up after 3 attempts")));
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
        // A stale timer callback after giving up is inert.
        scheduler.fire();
        QCOMPARE(requested.count(), 3);
        // Every attempt and outcome produced a plain line.
        QVERIFY(notes.count() >= 7);
    }

    void recoveryRunsAfterFirstRoomAndMasterTrainRestartsOnlyOnSuccess() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        controller.configure(true, 45, 5);
        QSignalSpy recovery(&controller,
                            &GrayEngine::ReconnectController::recoveryRequested);
        QSignalSpy masterTrain(&controller,
                               &GrayEngine::ReconnectController::masterTrainRestartRequested);
        QSignalSpy completed(&controller,
                             &GrayEngine::ReconnectController::completed);

        // master-train was running at the drop.
        controller.onDisconnected(true);
        scheduler.fire();
        // Room before prompt (login stream order) must not start
        // recovery early; prompt then starts it.
        controller.onRoomObserved();
        QCOMPARE(recovery.count(), 0);
        controller.onConnected();
        QCOMPARE(recovery.count(), 1);
        QCOMPARE(masterTrain.count(), 0);
        // Recovery ok -> master-train restarts, after recovery.
        controller.onRecoveryFinished(true, QString());
        QCOMPARE(masterTrain.count(), 1);
        QCOMPARE(completed.count(), 1);
        QCOMPARE(completed.first().first().toBool(), true);
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);

        // Prompt first, room later: recovery waits for the room.
        controller.onDisconnected(true);
        scheduler.fire();
        controller.onConnected();
        QCOMPARE(recovery.count(), 1);
        controller.onRoomObserved();
        QCOMPARE(recovery.count(), 2);
        // Recovery failed -> master-train is NOT restarted; the error
        // is reported.
        controller.onRecoveryFinished(false, QStringLiteral("boom"));
        QCOMPARE(masterTrain.count(), 1);
        QCOMPARE(completed.count(), 2);
        QCOMPARE(completed.last().first().toBool(), false);
        QCOMPARE(completed.last().at(1).toString(), QStringLiteral("boom"));

        // master-train NOT running at the drop -> not even reconnected
        // (Brachius 2026-10-02: an idle character is kicked again, forever).
        QSignalSpy suppressed(&controller,
                              &GrayEngine::ReconnectController::suppressed);
        const int delaysBefore = scheduler.delays.size();
        controller.onDisconnected(false);
        QCOMPARE(scheduler.delays.size(), delaysBefore);
        QCOMPARE(suppressed.count(), 1);
        QCOMPARE(suppressed.first().first().toString(),
                 QStringLiteral("master-train not running"));
        QCOMPARE(masterTrain.count(), 1);

        // A drop DURING recovery still counts master-train as running: it
        // was only waiting for the recovery to restart it.
        controller.onDisconnected(true);
        scheduler.fire();
        controller.onConnected();
        controller.onRoomObserved();
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Recovering);
        controller.onDisconnected(false);
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Waiting);
    }

    void reconnectsStopAtTheHourlyLimit() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        qint64 now = 1000000;
        controller.setClock([&now]() { return now; });
        controller.configure(true, 45, 5, 2);
        QSignalSpy requested(&controller,
                             &GrayEngine::ReconnectController::reconnectRequested);
        QSignalSpy suppressed(&controller,
                              &GrayEngine::ReconnectController::suppressed);
        const auto reconnectOnce = [&]() {
            controller.onDisconnected(true);
            scheduler.fire();
            controller.onConnected();
            controller.onRoomObserved();
            controller.onRecoveryFinished(true, QString());
        };
        reconnectOnce();
        now += 10 * 60000;
        reconnectOnce();
        QCOMPARE(requested.count(), 2);
        // A third drop inside the same hour: limit reached, stays down.
        now += 10 * 60000;
        controller.onDisconnected(true);
        QCOMPARE(requested.count(), 2);
        QCOMPARE(suppressed.count(), 1);
        QCOMPARE(suppressed.first().first().toString(),
                 QStringLiteral("hourly reconnect limit"));
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
        // An hour after the first reconnect it has room again.
        now += 41 * 60000;
        controller.onDisconnected(true);
        scheduler.fire();
        QCOMPARE(requested.count(), 3);

        // 0 = no limit.
        GrayEngine::ReconnectController unlimited;
        FakeReconnectScheduler unlimitedScheduler;
        unlimitedScheduler.install(&unlimited);
        unlimited.setClock([&now]() { return now; });
        unlimited.configure(true, 45, 5, 0);
        QSignalSpy unlimitedRequested(&unlimited,
                                      &GrayEngine::ReconnectController::reconnectRequested);
        for (int round = 0; round < 6; ++round) {
            unlimited.onDisconnected(true);
            unlimitedScheduler.fire();
            unlimited.onConnected();
            unlimited.onRoomObserved();
            unlimited.onRecoveryFinished(true, QString());
        }
        QCOMPARE(unlimitedRequested.count(), 6);
    }

    void reconnectCancelsWhenTheCharacterIsConnectedElsewhere() {
        GrayEngine::ReconnectController controller;
        FakeReconnectScheduler scheduler;
        scheduler.install(&controller);
        controller.configure(true, 10, 5);
        QSignalSpy requested(&controller,
                             &GrayEngine::ReconnectController::reconnectRequested);
        QSignalSpy suppressed(&controller,
                              &GrayEngine::ReconnectController::suppressed);
        controller.onDisconnected(true);
        scheduler.fire();
        QCOMPARE(requested.count(), 1);
        controller.cancel(QStringLiteral("Luxur is already connected in another window"));
        QCOMPARE(suppressed.count(), 1);
        QCOMPARE(controller.phase(), GrayEngine::ReconnectController::Phase::Idle);
        // No further attempt is scheduled after a cancel.
        controller.onAttemptFailed(QStringLiteral("late failure"));
        QCOMPARE(scheduler.delays.size(), 1);
    }
};

QTEST_MAIN(EngineSupervisionTest)
#include "tst_engine_supervision.moc"
