#include <QtTest>

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTimer>

#include "../engine/cooperativetasks.h"
#include "../engine/enginesession.h"
#include "../engine/luaengine.h"
#include "../engine/resourceleases.h"
#include "../engine/scriptsupervisor.h"

using namespace GrayEngine;

class EngineLuaPreemptionTest : public QObject {
    Q_OBJECT

private slots:
    void infiniteLoopFailsWithinBound();
    void ordinaryWaitYieldsAndRearmsTheGuard();
    void finiteComputationCompletesNormally();
    void runawayFailureCleansCommandsLeasesAndTasks();
    void secondCharacterProgressesAfterBoundedRunawaySlice();
};

void EngineLuaPreemptionTest::infiniteLoopFailsWithinBound() {
    EngineSession session;
    QSignalSpy finished(&session, &EngineSession::scriptFinished);
    QElapsedTimer elapsed;
    QString error;
    elapsed.start();
    QVERIFY(!session.run(QStringLiteral("while true do end"), &error));
    QVERIFY2(elapsed.elapsed() < 1500, qPrintable(QString::number(elapsed.elapsed())));
    QVERIFY(error.contains(QStringLiteral("lua execution slice exceeded 250 ms")));
    QVERIFY(!session.scriptRunning());
    QCOMPARE(finished.count(), 1);
    QCOMPARE(session.scriptSupervisor()->records().last().state,
             ScriptLifecycleState::Failed);
}

void EngineLuaPreemptionTest::ordinaryWaitYieldsAndRearmsTheGuard() {
    EngineSession session;
    QString error;
    QVERIFY2(session.run(QStringLiteral(
        "local total=0; for i=1,100000 do total=total+i end; "
        "dr.wait_prompt(); for i=1,100000 do total=total+i end; "
        "dr.wait_prompt(); assert(total>0)"), &error), qPrintable(error));
    QVERIFY(session.scriptRunning());
    session.notifyPrompt();
    QVERIFY(session.scriptRunning());
    session.notifyPrompt();
    QVERIFY(!session.scriptRunning());
    QCOMPARE(session.scriptSupervisor()->records().last().state,
             ScriptLifecycleState::Finished);
}

void EngineLuaPreemptionTest::finiteComputationCompletesNormally() {
    EngineSession session;
    QElapsedTimer elapsed;
    QString error;
    elapsed.start();
    QVERIFY2(session.run(QStringLiteral(
        "local total=0; for i=1,1000000 do total=total+i end; assert(total>0)"),
        &error), qPrintable(error));
    QVERIFY(!session.scriptRunning());
    QVERIFY2(elapsed.elapsed() < session.luaEngine()->maximumExecutionSliceMs(),
             qPrintable(QString::number(elapsed.elapsed())));
}

void EngineLuaPreemptionTest::runawayFailureCleansCommandsLeasesAndTasks() {
    EngineSession session;
    QString error;
    QVERIFY(!session.run(QStringLiteral(
        "local lease=dr.acquire_lease('movement',10000); "
        "assert(lease.acquired); "
        "dr.task.begin('runaway',{after_interrupt='resume'}); "
        "dr.send('north',{class='movement',lease_token=lease.token,completion='prompt'}); "
        "while true do end"), &error));
    QVERIFY(error.contains(QStringLiteral("without yielding")));
    QCOMPARE(session.commandRouter()->pendingCount(), 0);
    QCOMPARE(session.resourceLeases()->activeCount(
                 QDateTime::currentMSecsSinceEpoch()), 0);
    QCOMPARE(session.cooperativeTasks()->record(1).state,
             CooperativeTaskState::Cancelled);
    const ScriptRecord script = session.scriptSupervisor()->records().last();
    QCOMPARE(script.state, ScriptLifecycleState::Failed);
    QVERIFY(script.error.contains(QStringLiteral("without yielding")));
}

void EngineLuaPreemptionTest::secondCharacterProgressesAfterBoundedRunawaySlice() {
    EngineSession runaway;
    EngineSession healthy;
    bool eventLoopTurnObserved = false;
    QTimer::singleShot(0, &healthy, [&eventLoopTurnObserved]() {
        eventLoopTurnObserved = true;
    });

    QElapsedTimer elapsed;
    QString error;
    elapsed.start();
    QVERIFY(!runaway.run(QStringLiteral("while true do end"), &error));
    QCoreApplication::processEvents();
    QVERIFY2(elapsed.elapsed() < 1500, qPrintable(QString::number(elapsed.elapsed())));
    QVERIFY(eventLoopTurnObserved);

    error.clear();
    QVERIFY2(healthy.run(QStringLiteral("dr.wait_prompt()"), &error),
             qPrintable(error));
    QVERIFY(healthy.scriptRunning());
    healthy.notifyPrompt();
    QVERIFY(!healthy.scriptRunning());
}

QTEST_MAIN(EngineLuaPreemptionTest)
#include "tst_engine_lua_preemption.moc"
