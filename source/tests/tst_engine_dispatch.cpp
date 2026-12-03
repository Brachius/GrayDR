#include <QtTest/QtTest>

#include "commanddispatcher.h"
#include "commandrouter.h"
#include "sessionstate.h"

class EngineDispatchTest : public QObject {
    Q_OBJECT

private slots:
    void emitsOnlyReadyCommands() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::CommandDispatcher dispatcher(&router);
        QSignalSpy ready(&dispatcher, SIGNAL(commandReady(QString, int)));
        QSignalSpy dispatched(
            &dispatcher, SIGNAL(commandDispatched(qint64, QString, int, QString)));

        GrayEngine::CommandIntent intent;
        intent.text = QStringLiteral("look");
        intent.source = GrayEngine::CommandSource::Script;
        intent.owner = QStringLiteral("training-script");
        const qint64 commandId = router.submit(intent);
        QVERIFY(!dispatcher.dispatchOne());
        QCOMPARE(ready.count(), 0);

        router.markConnected();
        QVERIFY(dispatcher.dispatchOne());
        QCOMPARE(ready.count(), 1);
        QCOMPARE(dispatched.count(), 1);
        QCOMPARE(dispatched.at(0).at(0).toLongLong(), commandId);
        QCOMPARE(dispatched.at(0).at(1).toString(), QString("look"));
        QCOMPARE(dispatched.at(0).at(3).toString(), QStringLiteral("training-script"));
        QCOMPARE(ready.at(0).at(0).toString(), QString("look"));
        QCOMPARE(router.pendingCount(), 0);
    }

    void holdsCommandsDuringRoundtime() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::CommandDispatcher dispatcher(&router);
        QSignalSpy ready(&dispatcher, SIGNAL(commandReady(QString, int)));

        router.markConnected();
        state.setRoundtime(80);
        router.submit("north", GrayEngine::CommandSource::Script);

        QVERIFY(!dispatcher.dispatchOne());
        QCOMPARE(ready.count(), 0);

        router.notifyPrompt();
        QVERIFY(!dispatcher.dispatchOne());
        QCOMPARE(ready.count(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 1500);
    }

    void laterRoundtimeUpdateExtendsTheAutomaticGate() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        GrayEngine::CommandDispatcher dispatcher(&router);
        QSignalSpy ready(&dispatcher, SIGNAL(commandReady(QString, int)));

        router.markConnected();
        state.setRoundtime(80);
        router.submit("search", GrayEngine::CommandSource::Script);
        QVERIFY(!dispatcher.dispatchOne());
        QTest::qWait(40);
        state.setRoundtime(180);

        QTest::qWait(80);
        QCOMPARE(ready.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 1500);
    }
};

QTEST_MAIN(EngineDispatchTest)
#include "tst_engine_dispatch.moc"
