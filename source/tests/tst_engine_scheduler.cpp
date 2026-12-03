#include <QtTest/QtTest>

#include "commandrouter.h"
#include "sessionstate.h"

class EngineSchedulerTest : public QObject {
    Q_OBJECT

private slots:
    void waitsForConnectionAndRoundtime() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.submit("look", GrayEngine::CommandSource::Script);

        QVERIFY(!router.canDispatch());
        QVERIFY(router.takeReady().text.isEmpty());
        QCOMPARE(router.pendingCount(), 1);

        router.markConnected();
        QVERIFY(router.canDispatch());
        const GrayEngine::QueuedCommand command = router.takeReady();
        QCOMPARE(command.text, QString("look"));

        router.submit("north", GrayEngine::CommandSource::Script);
        state.setRoundtime(1200);
        QVERIFY(!router.canDispatch());
        QVERIFY(router.takeReady().text.isEmpty());

        router.notifyPrompt();
        QVERIFY(!router.canDispatch());
        state.setRoundtime(0);
        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().text, QString("north"));
    }

    void disconnectDropsStaleCommands() {
        GrayEngine::CommandRouter router;
        router.markConnected();
        router.submit("look", GrayEngine::CommandSource::Script);
        router.markDisconnected();

        QVERIFY(!router.canDispatch());
        QCOMPARE(router.pendingCount(), 0);
    }
};

QTEST_MAIN(EngineSchedulerTest)
#include "tst_engine_scheduler.moc"
