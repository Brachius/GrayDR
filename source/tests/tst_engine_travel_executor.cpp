#include <QtTest/QtTest>

#include "travelexecutor.h"

using namespace GrayEngine;

namespace {

// Must match travelpack/travelpackbuilder.cpp (bit 52: double-safe).
const qint64 kSyntheticKeyFlag = qint64(1) << 52;

TravelAction direction(TravelDirection value) {
    TravelAction action;
    action.kind = TravelActionKind::Direction;
    action.direction = value;
    return action;
}

TravelAction go(const QString& text) {
    TravelAction action;
    action.kind = TravelActionKind::Go;
    action.text = text;
    return action;
}

TravelAction wait(qint64 waitMs) {
    TravelAction action;
    action.kind = TravelActionKind::Wait;
    action.waitMs = waitMs;
    return action;
}

TravelAction compound(const QList<TravelAction>& steps) {
    TravelAction action;
    action.kind = TravelActionKind::Compound;
    action.steps = steps;
    return action;
}

TravelRouteStep step(qint64 from, qint64 to, const TravelAction& action,
                     qint64 costMs = 200) {
    TravelRouteStep value;
    value.fromRoomId = from;
    value.toRoomId = to;
    value.action = action;
    value.cost.ms = costMs;
    value.cost.provenance = TravelCostProvenance::Measured;
    return value;
}

// Dispatch whatever is pending and confirm arrival at the step target —
// the cooperative caller loop a healthy single step goes through.
void completeStep(TravelExecutor& executor, qint64 destination) {
    while (!executor.pendingCommand().isEmpty())
        executor.commandDispatched();
    executor.roomObserved(destination);
}

} // namespace

class EngineTravelExecutorTest : public QObject {
    Q_OBJECT

private slots:
    void formatsEveryExecutableActionAsAGameCommand() {
        QCOMPARE(travelCommandText(direction(TravelDirection::Northeast)),
                 QStringLiteral("northeast"));
        QCOMPARE(travelCommandText(go(QStringLiteral("wooden gate"))),
                 QStringLiteral("go wooden gate"));
        TravelAction climb;
        climb.kind = TravelActionKind::Climb;
        climb.text = QStringLiteral("rope");
        QCOMPARE(travelCommandText(climb), QStringLiteral("climb rope"));
        climb.text = QStringLiteral("climb"); // bare legacy "climb"
        QCOMPARE(travelCommandText(climb), QStringLiteral("climb"));
        TravelAction say;
        say.kind = TravelActionKind::Say;
        say.text = QStringLiteral("token");
        QCOMPARE(travelCommandText(say), QStringLiteral("say token"));
        TravelAction interact;
        interact.kind = TravelActionKind::Interact;
        interact.text = QStringLiteral("retreat");
        QCOMPARE(travelCommandText(interact), QStringLiteral("retreat"));
        // Non-command kinds have no single command form.
        QVERIFY(travelCommandText(wait(1000)).isEmpty());
        QVERIFY(travelCommandText(TravelAction()).isEmpty());
    }

    void walksAMultiStepRouteToVerifiedArrival() {
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North)),
            step(2, 3, go(QStringLiteral("door"))),
            step(3, 4, direction(TravelDirection::East))
        };
        QVERIFY(executor.begin(1, route));
        QVERIFY(executor.active());

        QCOMPARE(executor.pendingCommand(), QStringLiteral("north"));
        executor.commandDispatched();
        QVERIFY(executor.pendingCommand().isEmpty()); // awaiting arrival
        executor.roomObserved(2);
        QCOMPARE(executor.pendingCommand(), QStringLiteral("go door"));
        executor.commandDispatched();
        executor.roomObserved(3);
        QCOMPARE(executor.pendingCommand(), QStringLiteral("east"));
        executor.commandDispatched();
        executor.roomObserved(4);

        QVERIFY(!executor.active());
        const TravelExecutionResult result = executor.result();
        QVERIFY(result.ok);
        QCOMPARE(result.reason, TravelExecutionReason::Arrived);
        QCOMPARE(result.completedSteps, 3);
        QCOMPARE(result.verifiedArrivals, 3);
        QCOMPARE(result.unverifiedArrivals, 0);
        QCOMPARE(result.currentStepIndex, -1);
    }

    void refusesBrokenEmptyAndMismatchedRoutesBeforeSendingAnything() {
        TravelExecutor executor;
        QVERIFY(!executor.begin(1, {}));
        QCOMPARE(executor.result().reason, TravelExecutionReason::InvalidRoute);

        const QList<TravelRouteStep> broken = {
            step(1, 2, direction(TravelDirection::North)),
            step(9, 3, direction(TravelDirection::East))
        };
        QVERIFY(!executor.begin(1, broken));
        QCOMPARE(executor.result().reason, TravelExecutionReason::InvalidRoute);
        QCOMPARE(executor.result().currentStepIndex, 1);

        const QList<TravelRouteStep> fine = {
            step(1, 2, direction(TravelDirection::North))
        };
        QVERIFY(!executor.begin(7, fine));
        QCOMPARE(executor.result().reason, TravelExecutionReason::StartMismatch);
        QCOMPARE(executor.result().observedRoomId, qint64(7));
        QVERIFY(executor.pendingCommand().isEmpty());
    }

    void refusesQuarantinedActionsUpFrontWithoutExecutingEarlierSteps() {
        TravelAction unsupported;
        unsupported.kind = TravelActionKind::Unsupported;
        unsupported.text = QStringLiteral("residual:deadbeef");
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North)),
            step(2, 3, unsupported)
        };
        QVERIFY(!executor.begin(1, route));
        const TravelExecutionResult result = executor.result();
        QCOMPARE(result.reason, TravelExecutionReason::UnsupportedEdge);
        QCOMPARE(result.currentStepIndex, 1);
        QCOMPARE(result.completedSteps, 0);
        QVERIFY(executor.pendingCommand().isEmpty());
    }

    void compoundStepsDispatchInOrderAndIgnoreIntermediateRooms() {
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, 5, compound({direction(TravelDirection::North),
                                 go(QStringLiteral("door"))}))
        };
        QVERIFY(executor.begin(1, route));
        QCOMPARE(executor.pendingCommand(), QStringLiteral("north"));
        executor.commandDispatched();
        // The unmodeled room between compound commands is not a wrong turn.
        executor.roomObserved(777);
        QVERIFY(executor.active());
        QCOMPARE(executor.pendingCommand(), QStringLiteral("go door"));
        executor.commandDispatched();
        executor.roomObserved(5);
        QVERIFY(executor.result().ok);
        QCOMPARE(executor.result().verifiedArrivals, 1);
    }

    void waitsElapseCumulativelyAndGateFollowingCommands() {
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, 2, compound({wait(2000), wait(3000),
                                 go(QStringLiteral("gangplank"))}))
        };
        QVERIFY(executor.begin(1, route));
        QVERIFY(executor.pendingCommand().isEmpty()); // first wait pending
        executor.tick(2000);
        QVERIFY(executor.pendingCommand().isEmpty()); // second wait pending
        executor.tick(2999);
        QVERIFY(executor.pendingCommand().isEmpty());
        executor.tick(1);
        QCOMPARE(executor.pendingCommand(), QStringLiteral("go gangplank"));
        executor.commandDispatched();
        executor.roomObserved(2);
        QVERIFY(executor.result().ok);
        QCOMPARE(executor.result().reason, TravelExecutionReason::Arrived);
    }

    void standaloneWaitStepArrivesOnRoomChangeLikeAFerry() {
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, 2, wait(1000), 30000)
        };
        QVERIFY(executor.begin(1, route));
        QVERIFY(executor.pendingCommand().isEmpty());
        executor.tick(1000);
        QVERIFY(executor.active());
        executor.roomObserved(2);
        QVERIFY(executor.result().ok);
        QCOMPARE(executor.result().reason, TravelExecutionReason::Arrived);
    }

    void syntheticDestinationsAdvanceUnverifiedOnlyAfterFullDispatch() {
        const qint64 synthetic = kSyntheticKeyFlag | 0x1234;
        TravelExecutor executor;
        const QList<TravelRouteStep> route = {
            step(1, synthetic, compound({direction(TravelDirection::North),
                                         go(QStringLiteral("door"))})),
            step(synthetic, 9, direction(TravelDirection::East))
        };
        QVERIFY(executor.begin(1, route));
        executor.commandDispatched();
        // Mid-compound room change must not count as synthetic arrival.
        executor.roomObserved(555);
        QCOMPARE(executor.result().completedSteps, 0);
        executor.commandDispatched();
        executor.roomObserved(556); // any change now advances, unverified
        QVERIFY(executor.active());
        QCOMPARE(executor.result().completedSteps, 1);
        QCOMPARE(executor.result().unverifiedArrivals, 1);
        QCOMPARE(executor.pendingCommand(), QStringLiteral("east"));
        executor.commandDispatched();
        executor.roomObserved(9);
        QVERIFY(executor.result().ok);
        QCOMPARE(executor.result().verifiedArrivals, 1);
        QCOMPARE(executor.result().unverifiedArrivals, 1);
    }

    void distinguishesTimeoutWrongRoomFailureInterruptDisconnectCancel() {
        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North))
        };
        TravelExecutionOptions options;
        options.stepTimeoutMs = 5000;

        TravelExecutor timedOut;
        QVERIFY(timedOut.begin(1, route, options));
        timedOut.commandDispatched();
        timedOut.tick(5000);
        QVERIFY(timedOut.active()); // exactly at budget is still in budget
        timedOut.tick(1);
        QVERIFY(!timedOut.active());
        QCOMPARE(timedOut.result().reason, TravelExecutionReason::Timeout);

        TravelExecutor wrongRoom;
        QVERIFY(wrongRoom.begin(1, route, options));
        wrongRoom.commandDispatched();
        wrongRoom.roomObserved(1); // re-observing the source is not failure
        QVERIFY(wrongRoom.active());
        wrongRoom.roomObserved(-1, false); // unknown identity keeps waiting
        QVERIFY(wrongRoom.active());
        wrongRoom.roomObserved(42);
        QCOMPARE(wrongRoom.result().reason, TravelExecutionReason::WrongRoom);
        QCOMPARE(wrongRoom.result().observedRoomId, qint64(42));

        TravelExecutor failed;
        QVERIFY(failed.begin(1, route, options));
        failed.commandFailed(QStringLiteral("rejected"));
        QCOMPARE(failed.result().reason, TravelExecutionReason::CommandFailure);
        QCOMPARE(failed.result().diagnostic, QStringLiteral("rejected"));

        TravelExecutor stopped;
        QVERIFY(stopped.begin(1, route, options));
        stopped.interrupted();
        QCOMPARE(stopped.result().reason, TravelExecutionReason::Interrupted);

        TravelExecutor dropped;
        QVERIFY(dropped.begin(1, route, options));
        dropped.disconnected();
        QCOMPARE(dropped.result().reason, TravelExecutionReason::Disconnected);

        TravelExecutor cancelled;
        QVERIFY(cancelled.begin(1, route, options));
        cancelled.cancel();
        QCOMPARE(cancelled.result().reason, TravelExecutionReason::Cancelled);

        // Terminal outcomes are final: later events cannot resurrect a run.
        cancelled.roomObserved(2);
        cancelled.tick(100000);
        QCOMPARE(cancelled.result().reason, TravelExecutionReason::Cancelled);
        QVERIFY(cancelled.pendingCommand().isEmpty());
    }

    // Live 2026-09-15 (Matza, rock trolls): a 30s roundtime ran the 15s
    // step budget out before the move could even be sent, and the walk
    // re-planned from there. Lich waits the wall out BEFORE its clock
    // starts (move(): waitrt?; wait_while { stunned? }; then giveup_time).
    void roundtimeAndStunAreWaitedOutBeforeTheStepBudgetRuns() {
        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North))
        };
        TravelExecutionOptions options;
        options.stepTimeoutMs = 15000;

        // 30 seconds of roundtime: twice the budget, and the step survives.
        TravelExecutor roundtime;
        QVERIFY(roundtime.begin(1, route, options));
        roundtime.setRoundtimePending(true);
        for (int second = 0; second < 30; ++second)
            roundtime.tick(1000);
        QVERIFY2(roundtime.active(),
                 "a 30s roundtime must not spend the reply budget");
        // Roundtime over: the move goes out and now the budget runs.
        roundtime.setRoundtimePending(false);
        roundtime.commandDispatched();
        roundtime.tick(15000);
        QVERIFY(roundtime.active());
        roundtime.tick(1);
        QVERIFY(!roundtime.active());
        QCOMPARE(roundtime.result().reason, TravelExecutionReason::Timeout);

        // Stun has no duration, only an on/off flag; same treatment.
        TravelExecutor stunned;
        QVERIFY(stunned.begin(1, route, options));
        stunned.setStunPending(true);
        for (int second = 0; second < 40; ++second)
            stunned.tick(1000);
        QVERIFY(stunned.active());
        stunned.setStunPending(false);
        stunned.commandDispatched();
        completeStep(stunned, 2);
        QCOMPARE(stunned.result().reason, TravelExecutionReason::Arrived);

        // The wall wait is bounded: a stuck indicator fails loudly rather
        // than hanging the walk forever.
        TravelExecutor stuck;
        options.wallWaitTimeoutMs = 20000;
        QVERIFY(stuck.begin(1, route, options));
        stuck.setRoundtimePending(true);
        stuck.tick(20000);
        QVERIFY(stuck.active());
        stuck.tick(1);
        QVERIFY(!stuck.active());
        QCOMPARE(stuck.result().reason, TravelExecutionReason::Timeout);
    }

    // Lich re-arms its give-up clock on every recognised refusal (each
    // recovery branch calls put_dir again). A retry that is making
    // progress must not inherit the drained budget of the attempt before.
    void aRecoveryRetryReArmsTheStepBudget() {
        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North))
        };
        TravelExecutionOptions options;
        options.stepTimeoutMs = 15000;

        TravelExecutor executor;
        QVERIFY(executor.begin(1, route, options));
        executor.commandDispatched();
        executor.tick(14000);
        QVERIFY(executor.active());
        executor.stepRetried();
        // A fresh 15s, not the 1s that was left.
        executor.tick(14000);
        QVERIFY2(executor.active(), "a retry starts its own budget");
        completeStep(executor, 2);
        QCOMPARE(executor.result().reason, TravelExecutionReason::Arrived);
    }

    void oneAttemptIsTheDefaultThereIsNoHiddenRetry() {

        const QList<TravelRouteStep> route = {
            step(1, 2, direction(TravelDirection::North))
        };
        TravelExecutionOptions options;
        options.stepTimeoutMs = 1000;
        TravelExecutor executor;
        QVERIFY(executor.begin(1, route, options));
        executor.commandDispatched();
        executor.tick(1001);
        QCOMPARE(executor.result().reason, TravelExecutionReason::Timeout);
        // A fresh attempt is an explicit new begin() by the caller, and the
        // executor is reusable for it.
        QVERIFY(executor.begin(1, route, options));
        completeStep(executor, 2);
        QVERIFY(executor.result().ok);
    }

    void executesARouteProducedByTheRealPlanner() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 4; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        const auto addEdge = [&graph](qint64 from, qint64 to,
                                      TravelDirection heading) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = to;
            edge.action = direction(heading);
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        };
        addEdge(1, 2, TravelDirection::North);
        addEdge(2, 3, TravelDirection::East);
        addEdge(3, 4, TravelDirection::Down);

        const TravelRouteResult planned = graph.planRoute(1, 4);
        QVERIFY(planned.ok);
        TravelExecutor executor;
        QVERIFY(executor.begin(1, planned.steps));
        for (const TravelRouteStep& routeStep : planned.steps) {
            QCOMPARE(executor.pendingCommand(),
                     travelCommandText(routeStep.action));
            executor.commandDispatched();
            executor.roomObserved(routeStep.toRoomId);
        }
        QVERIFY(executor.result().ok);
        QCOMPARE(executor.result().completedSteps, 3);
    }
};

QTEST_APPLESS_MAIN(EngineTravelExecutorTest)

#include "tst_engine_travel_executor.moc"
