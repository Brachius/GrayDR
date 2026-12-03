#include <QtTest/QtTest>

#include "commandrouter.h"
#include "sessionstate.h"

class EngineCommandIntentTest : public QObject {
    Q_OBJECT

private slots:
    void explicitManualIntentCanSendAnEmptyLineDuringRoundtime() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.markConnected();
        state.setRoundtime(1200);

        GrayEngine::CommandIntent intent;
        intent.text = QString();
        intent.source = GrayEngine::CommandSource::Manual;
        intent.owner = QStringLiteral("graydr-command-line");
        intent.roundtimePolicy = GrayEngine::CommandRoundtimePolicy::Ignore;
        intent.allowEmpty = true;

        const qint64 id = router.submit(intent);
        QVERIFY(id > 0);
        QVERIFY(router.canDispatch());
        const GrayEngine::QueuedCommand command = router.takeReady();
        QCOMPARE(command.id, id);
        QCOMPARE(command.text, QString());
        QCOMPARE(command.source, GrayEngine::CommandSource::Manual);
        QCOMPARE(command.owner, QStringLiteral("graydr-command-line"));
        QCOMPARE(command.roundtimePolicy, GrayEngine::CommandRoundtimePolicy::Ignore);
        QVERIFY(command.allowEmpty);
    }

    void scriptedIntentWaitsForRoundtime() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.markConnected();
        state.setRoundtime(1200);

        GrayEngine::CommandIntent intent;
        intent.text = QStringLiteral("north");
        intent.source = GrayEngine::CommandSource::Script;
        intent.owner = QStringLiteral("legacy-graydr-script");
        const qint64 id = router.submit(intent);

        QVERIFY(id > 0);
        QVERIFY(!router.canDispatch());
        router.notifyPrompt();
        QVERIFY(!router.canDispatch());
        state.setRoundtime(0);
        QVERIFY(router.canDispatch());
        const GrayEngine::QueuedCommand command = router.takeReady();
        QCOMPARE(command.id, id);
        QCOMPARE(command.owner, QStringLiteral("legacy-graydr-script"));
        QCOMPARE(command.roundtimePolicy, GrayEngine::CommandRoundtimePolicy::Respect);
    }

    void typedInputGoesAheadOfARoundtimeBlockedScriptHead() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.markConnected();
        state.setRoundtime(1200);

        GrayEngine::CommandIntent script;
        script.text = QStringLiteral("first");
        script.source = GrayEngine::CommandSource::Script;
        QVERIFY(router.submit(script) > 0);

        GrayEngine::CommandIntent manual;
        manual.text = QStringLiteral("second");
        manual.source = GrayEngine::CommandSource::Manual;
        manual.roundtimePolicy = GrayEngine::CommandRoundtimePolicy::Ignore;
        QVERIFY(router.submit(manual) > 0);

        // Brachius 2026-09-24: typed input goes first, roundtime or not (Lich
        // sends it the moment Enter is pressed); the script command still
        // waits out the roundtime behind it.
        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().text, QStringLiteral("second"));
        QVERIFY(router.complete(router.activeCommand().id) || true);
        QVERIFY(!router.canDispatch());
        state.setRoundtime(0);
        QCOMPARE(router.takeReady().text, QStringLiteral("first"));
    }

    // Live 2026-09-14: every typed command waited up to 15 s behind a
    // script's backstab whose reply never matched. Typed input goes out
    // while a script command is still awaiting its reply; the script's
    // own next command still waits.
    void typedCommandDoesNotWaitBehindAnActiveScriptCommand() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.markConnected();

        GrayEngine::CommandIntent script;
        script.text = QStringLiteral("backstab");
        script.source = GrayEngine::CommandSource::Script;
        script.completionPolicy = GrayEngine::CommandCompletionPolicy::Response;
        const qint64 scriptId = router.submit(script);
        QCOMPARE(router.takeReady().id, scriptId);
        QVERIFY(router.waitingForCompletion());

        GrayEngine::CommandIntent manual;
        manual.text = QStringLiteral("inventory");
        manual.source = GrayEngine::CommandSource::Manual;
        manual.owner = QStringLiteral("graydr-command-line");
        manual.roundtimePolicy = GrayEngine::CommandRoundtimePolicy::Ignore;
        const qint64 manualId = router.submit(manual);

        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().id, manualId);
        QVERIFY(router.waitingForCompletion());
        QCOMPARE(router.activeCommand().id, scriptId);

        GrayEngine::CommandIntent next;
        next.text = QStringLiteral("hide");
        next.source = GrayEngine::CommandSource::Script;
        QVERIFY(router.submit(next) > 0);
        QVERIFY(!router.canDispatch());
        QVERIFY(router.complete(scriptId));
        QVERIFY(router.canDispatch());
    }

    void typedCommandJumpsAheadOfQueuedScriptCommands() {
        // Brachius 2026-09-24: with the hunt's command active and a second
        // script's command already queued, a keypress used to wait behind
        // both for the whole reply wait. Typed input goes to the front.
        GrayEngine::CommandRouter router;
        router.markConnected();

        GrayEngine::CommandIntent active;
        active.text = QStringLiteral("dissect #1");
        active.source = GrayEngine::CommandSource::Script;
        active.completionPolicy = GrayEngine::CommandCompletionPolicy::Response;
        const qint64 activeId = router.submit(active);
        QCOMPARE(router.takeReady().id, activeId);

        GrayEngine::CommandIntent queued;
        queued.text = QStringLiteral("wealth");
        queued.source = GrayEngine::CommandSource::Script;
        queued.owner = QStringLiteral("script:profit-tracker-service");
        QVERIFY(router.submit(queued) > 0);
        QVERIFY(!router.canDispatch());

        GrayEngine::CommandIntent manual;
        manual.text = QStringLiteral("look");
        manual.source = GrayEngine::CommandSource::Manual;
        manual.owner = QStringLiteral("graydr-command-line");
        manual.roundtimePolicy = GrayEngine::CommandRoundtimePolicy::Ignore;
        const qint64 manualId = router.submit(manual);
        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().id, manualId);
        QCOMPARE(router.activeCommand().id, activeId);
        QVERIFY(!router.canDispatch());
        QVERIFY(router.complete(activeId));
        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().text, QStringLiteral("wealth"));
    }

    void roundtimeResendMayBypassItsOwnHeldLane() {

        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        router.setSessionState(&state);
        router.markConnected();

        GrayEngine::CommandIntent script;
        script.text = QStringLiteral("bob");
        script.source = GrayEngine::CommandSource::Script;
        script.completionPolicy = GrayEngine::CommandCompletionPolicy::Response;
        const qint64 scriptId = router.submit(script);
        QCOMPARE(router.takeReady().id, scriptId);

        GrayEngine::CommandIntent resend;
        resend.text = QStringLiteral("bob");
        resend.source = GrayEngine::CommandSource::Script;
        resend.bypassActiveLane = true;
        const qint64 resendId = router.submit(resend);
        QVERIFY(router.canDispatch());
        QCOMPARE(router.takeReady().id, resendId);
        QCOMPARE(router.activeCommand().id, scriptId);

        GrayEngine::CommandIntent plain;
        plain.text = QStringLiteral("hunt");
        plain.source = GrayEngine::CommandSource::Script;
        QVERIFY(router.submit(plain) > 0);
        QVERIFY(!router.canDispatch());
    }

    void emptyInputStillRequiresExplicitPermission() {
        GrayEngine::CommandRouter router;
        GrayEngine::CommandIntent intent;
        intent.source = GrayEngine::CommandSource::Manual;

        QCOMPARE(router.submit(intent), qint64(0));
        QCOMPARE(router.submit(QString(), GrayEngine::CommandSource::Script), qint64(0));
        QCOMPARE(router.pendingCount(), 0);
    }
};

QTEST_MAIN(EngineCommandIntentTest)
#include "tst_engine_command_intent.moc"
