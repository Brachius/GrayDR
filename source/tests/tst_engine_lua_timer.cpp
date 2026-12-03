#include <QtTest>

#include <QElapsedTimer>
#include <QSignalSpy>

#include "commandrouter.h"
#include "luaengine.h"
#include "sessionstate.h"

namespace {
void completeSentCommand(GrayEngine::CommandRouter *router,
                         GrayEngine::LuaEngine *engine,
                         const QString &expected) {
    const auto command = router->takeNext();
    QCOMPARE(command.text, expected);
    engine->notifyCommandDispatched(command.owner);
    engine->notifyPrompt();
}
}

// Timing hardening (2026-08-30): the packaged test runner executes two
// suites in parallel, and under that CPU contention this suite's 500ms
// fire ceilings and short "has not fired yet" windows flaked twice in
// the full gate (passing solo every time). Ceilings are generous now and
// every negative check is guarded by real elapsed time, so each test
// still proves its property whenever the clock makes the property
// checkable, and never fails because the machine was busy.
class EngineLuaTimerTest : public QObject {
    Q_OBJECT

private slots:
    void zeroDelayCompletesWithoutYielding() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_ms(0); dr.send('zero')", &error), qPrintable(error));
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 1);
        completeSentCommand(&router, &engine, QStringLiteral("zero"));
        QVERIFY(!engine.isRunning());
    }

    void positiveDelayYieldsAndResumesFromTheEventLoop() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        QElapsedTimer elapsed;
        elapsed.start();

        QVERIFY2(engine.run("dr.wait_ms(40); dr.send('delayed')", &error),
                 qPrintable(error));
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);
        QTest::qWait(10);
        if (elapsed.elapsed() < 40) QCOMPARE(router.pendingCount(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 5000);
        QVERIFY(elapsed.elapsed() >= 25);
        completeSentCommand(&router, &engine, QStringLiteral("delayed"));
        QVERIFY(!engine.isRunning());
    }

    void protectedActivityCallCanYieldAndResume() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run(
            "local ok, why = pcall(function() "
            "dr.wait_ms(20); dr.send('activity-resumed') end); "
            "assert(ok, why)", &error), qPrintable(error));
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 5000);
        completeSentCommand(&router, &engine,
                            QStringLiteral("activity-resumed"));
        QVERIFY(!engine.isRunning());
    }

    void promptDoesNotWakeATimerWait() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY2(engine.run("dr.wait_ms(50); dr.send('timer-only')", &error),
                 qPrintable(error));
        engine.notifyPrompt();
        QTest::qWait(10);
        if (elapsed.elapsed() < 50) {
            QVERIFY(engine.isRunning());
            QCOMPARE(router.pendingCount(), 0);
        }

        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 5000);
        QCOMPARE(router.takeNext().text, QStringLiteral("timer-only"));
    }

    void sequentialWaitsReuseOneBoundedTimer() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY2(engine.run(
            "dr.wait_ms(15); dr.wait_ms(15); dr.wait_ms(0); dr.send('sequence')",
            &error), qPrintable(error));
        QTest::qWait(20);
        if (elapsed.elapsed() < 30) QCOMPARE(router.pendingCount(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 5000);
        QCOMPARE(router.takeNext().text, QStringLiteral("sequence"));
    }

    void stopCancelsTheWakeAndCannotResumeAReplacementScript() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_ms(60); dr.send('stale')", &error),
                 qPrintable(error));
        engine.stop();
        QVERIFY(!engine.isRunning());

        QVERIFY2(engine.run("dr.wait_ms(20); dr.send('fresh')", &error),
                 qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 5000);
        completeSentCommand(&router, &engine, QStringLiteral("fresh"));
        QTest::qWait(70);
        QCOMPARE(router.pendingCount(), 0);
        QVERIFY(!engine.isRunning());
    }

    void characterTimersRemainIndependent() {
        GrayEngine::CommandRouter firstRouter;
        GrayEngine::CommandRouter secondRouter;
        GrayEngine::SessionState firstState;
        GrayEngine::SessionState secondState;
        GrayEngine::LuaEngine first(&firstRouter, &firstState);
        GrayEngine::LuaEngine second(&secondRouter, &secondState);
        QString error;

        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY2(first.run("dr.wait_ms(20); dr.send('first')", &error), qPrintable(error));
        QVERIFY2(second.run("dr.wait_ms(80); dr.send('second')", &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(firstRouter.pendingCount(), 1, 5000);
        // The ordering proof (second has not fired when first does) is
        // only meaningful while the clock is still inside second's wait.
        if (elapsed.elapsed() < 80) QCOMPARE(secondRouter.pendingCount(), 0);
        QCOMPARE(firstRouter.takeNext().text, QStringLiteral("first"));

        QTRY_COMPARE_WITH_TIMEOUT(secondRouter.pendingCount(), 1, 5000);
        QCOMPARE(secondRouter.takeNext().text, QStringLiteral("second"));
    }

    void rejectsInvalidDurationsWithoutLeavingTimerState() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("dr.wait_ms(-1)", &error));
        QVERIFY(error.contains(QStringLiteral("between 0 and 3600000")));
        error.clear();
        QVERIFY(!engine.run("dr.wait_ms(3600001)", &error));
        QVERIFY(error.contains(QStringLiteral("between 0 and 3600000")));
        error.clear();
        QVERIFY(!engine.run("dr.wait_ms(1.5)", &error));
        QVERIFY(!error.isEmpty());
        error.clear();
        QVERIFY(!engine.run("dr.wait_ms('later')", &error));
        QVERIFY(!error.isEmpty());

        error.clear();
        QVERIFY2(engine.run("dr.wait_ms(0); dr.send('recovered')", &error),
                 qPrintable(error));
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QStringLiteral("recovered"));
    }
};

QTEST_MAIN(EngineLuaTimerTest)
#include "tst_engine_lua_timer.moc"
