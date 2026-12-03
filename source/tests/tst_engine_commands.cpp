#include <QtTest/QtTest>

#include "commandrouter.h"
#include "modulestatusregistry.h"
#include "typedinputrouter.h"

class EngineCommandTest : public QObject {
    Q_OBJECT

private slots:
    // Active Scripts row clock: a republish keeps the activation epoch
    // unless it asks for a restart (handoff "idle since last handoff",
    // user 2026-09-08).
    void moduleStatusRestartClockResetsTheRowClock() {
        GrayEngine::ModuleStatusRegistry registry;
        GrayEngine::ModuleStatusRecord record;
        record.ownerScriptId = 7;
        record.moduleId = QStringLiteral("handoff");
        record.state = QStringLiteral("idle");
        registry.publish(record, 1000);

        // A state change keeps the clock running (handoff reads "time
        // since the last handoff" across a timed-out attempt).
        record.state = QStringLiteral("waiting");
        registry.publish(record, 5000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(1000));
        QCOMPARE(registry.records().first().stateChangedAtMs, qint64(5000));

        // A detail-only update keeps it running; a label change restarts it
        // (user 2026-09-15: "Current activity: hunt" shows THIS activity's
        // run time, not when the reused row was born).
        record.detail = QStringLiteral("2 of 3");
        registry.publish(record, 6000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(1000));
        record.label = QStringLiteral("Current activity: hunt");
        registry.publish(record, 7000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(7000));
        record.label = QString();
        registry.publish(record, 8000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(8000));

        record.state = QStringLiteral("idle");
        record.restartClock = true;
        registry.publish(record, 9000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(9000));

        record.restartClock = false;
        registry.publish(record, 12000);
        QCOMPARE(registry.records().first().activatedAtMs, qint64(9000));
        QCOMPARE(registry.records().first().stateChangedAtMs, qint64(9000));
    }

    // Typed-input routing (accepted design 2026-08-13): alias, then
    // promoted bare command, then script prefix, else the game.
    void routesTypedInputThroughAliasPromotionAndPrefix() {
        GrayEngine::TypedInputRouter router;
        router.setPromotedCommands({QStringLiteral("go2")});
        QMap<QString, QString> aliases;
        aliases.insert(QStringLiteral("spot"), QStringLiteral("go2 2030"));
        aliases.insert(QStringLiteral("hello"), QStringLiteral("say hello"));
        aliases.insert(QStringLiteral("loop"), QStringLiteral("loop"));
        router.setAliases(aliases);

        // Ordinary game text passes through untouched.
        auto decision = router.route(QStringLiteral("  look  "));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::SendToGame);
        QCOMPARE(decision.gameText, QStringLiteral("look"));

        // Promoted bare command with arguments.
        decision = router.route(QStringLiteral("go2 bank"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        QCOMPARE(decision.scriptName, QStringLiteral("go2"));
        QCOMPARE(decision.scriptArguments, QStringList{QStringLiteral("bank")});

        // Prefix form with arguments.
        decision = router.route(QStringLiteral(".master-train resume now"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        QCOMPARE(decision.scriptName, QStringLiteral("master-train"));
        QCOMPARE(decision.scriptArguments,
                 (QStringList{QStringLiteral("resume"), QStringLiteral("now")}));

        // Double-quoted arguments keep their spaces as one argument, with
        // Lich's exact @vars tokenization (live-hit 2026-08-18: sew recipe
        // names). Unescaped quotes are stripped; \" unescapes.
        decision = router.route(
            QStringLiteral(".sew hold sewing 2 \"cloth pants\" burlap pants"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        QCOMPARE(decision.scriptName, QStringLiteral("sew"));
        QCOMPARE(decision.scriptArguments,
                 (QStringList{QStringLiteral("hold"), QStringLiteral("sewing"),
                              QStringLiteral("2"),
                              QStringLiteral("cloth pants"),
                              QStringLiteral("burlap"),
                              QStringLiteral("pants")}));
        decision = router.route(
            QStringLiteral(".sew glued\"mid word\"suffix \\\"escaped"));
        QCOMPARE(decision.scriptArguments,
                 (QStringList{QStringLiteral("gluedmid wordsuffix"),
                              QStringLiteral("\"escaped")}));

        // Lifecycle controls use .k/.ka/.kd; "stop" remains a valid script
        // argument and must not be consumed by the generic prefix router.
        decision = router.route(QStringLiteral(".performance stop"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        QCOMPARE(decision.scriptName, QStringLiteral("performance"));
        QCOMPARE(decision.scriptArguments, QStringList{QStringLiteral("stop")});

        // Bare alias expands and re-routes: to a promoted script...
        decision = router.route(QStringLiteral("spot"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        QCOMPARE(decision.scriptName, QStringLiteral("go2"));
        QCOMPARE(decision.scriptArguments, QStringList{QStringLiteral("2030")});

        // ...or to plain game text.
        decision = router.route(QStringLiteral("hello"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::SendToGame);
        QCOMPARE(decision.gameText, QStringLiteral("say hello"));

        // An alias is only the WHOLE line; with arguments it is not one.
        decision = router.route(QStringLiteral("spot extra"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::SendToGame);

        // A self-referential alias terminates at the game, never recurses.
        decision = router.route(QStringLiteral("loop"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::SendToGame);
        QCOMPARE(decision.gameText, QStringLiteral("loop"));

        // A malformed prefix name is reported, not sent to the game.
        decision = router.route(QStringLiteral(".bad!name"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::ScriptNotFound);

        // Reconfigured prefix takes effect; the old one becomes game text.
        router.setScriptPrefix(QStringLiteral(";"));
        decision = router.route(QStringLiteral(";go2 bank"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::RunScript);
        decision = router.route(QStringLiteral(".master-train"));
        QCOMPARE(decision.action, GrayEngine::TypedInputAction::SendToGame);
    }

    void preservesSubmissionOrderAndSource() {
        GrayEngine::CommandRouter router;

        const qint64 firstId = router.submit("look", GrayEngine::CommandSource::Manual);
        const qint64 secondId = router.submit("north", GrayEngine::CommandSource::Script);

        QVERIFY(firstId > 0);
        QCOMPARE(secondId, firstId + 1);

        QVERIFY(router.hasPending());
        QCOMPARE(router.pendingCount(), 2);

        const GrayEngine::QueuedCommand first = router.takeNext();
        QCOMPARE(first.id, firstId);
        QCOMPARE(first.text, QString("look"));
        QCOMPARE(first.source, GrayEngine::CommandSource::Manual);

        const GrayEngine::QueuedCommand second = router.takeNext();
        QCOMPARE(second.id, secondId);
        QCOMPARE(second.text, QString("north"));
        QCOMPARE(second.source, GrayEngine::CommandSource::Script);
        QVERIFY(!router.hasPending());
    }

    void ignoresEmptyCommandsAndClearsPendingWork() {
        GrayEngine::CommandRouter router;

        QCOMPARE(router.submit(QString(), GrayEngine::CommandSource::Script), qint64(0));
        QCOMPARE(router.pendingCount(), 0);

        router.submit("look", GrayEngine::CommandSource::Manual);
        router.submit("north", GrayEngine::CommandSource::Script);
        router.clear();

        QVERIFY(!router.hasPending());
        QCOMPARE(router.pendingCount(), 0);
    }

    void cancelsOnlyTheSelectedQueuedCommand() {
        GrayEngine::CommandRouter router;
        const qint64 firstId = router.submit("look", GrayEngine::CommandSource::Manual);
        const qint64 secondId = router.submit("north", GrayEngine::CommandSource::Script);

        QVERIFY(router.cancel(firstId));
        QVERIFY(!router.cancel(firstId));
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().id, secondId);
    }
};

QTEST_MAIN(EngineCommandTest)
#include "tst_engine_commands.moc"
