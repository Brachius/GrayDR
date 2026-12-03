#include <QtTest/QtTest>
#include <QSignalSpy>

#include "enginesession.h"
#include "commanddispatcher.h"
#include "luaengine.h"
#include "travelgraph.h"
#include "travelsession.h"

class EngineBoundaryTest : public QObject {
    Q_OBJECT

private slots:
    void serialResponsePublishesReceiptDrivenPresentationFences() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy started(
            &session, &GrayEngine::EngineSession::responsePresentationStarted);
        QSignalSpy journaled(
            &session,
            &GrayEngine::EngineSession::responsePresentationTextJournaled);
        QSignalSpy finished(
            &session, &GrayEngine::EngineSession::responsePresentationFinished);

        GrayEngine::ResponsePattern arm;
        arm.pattern = QStringLiteral("You put your egg");
        const QList<GrayEngine::ResponsePattern> arms{arm};
        GrayEngine::ResponseTransactionOptions options;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("stow #123"), arms, options);
        QVERIFY(transactionId > 0);
        QCOMPARE(started.count(), 1);
        const qint64 commandId = started.at(0).at(0).toLongLong();
        QVERIFY(commandId > 0);

        session.notifyText(QByteArray("an enemy attacks"), false);
        session.notifyText(QByteArray("You put your egg away."), false);
        QCOMPARE(journaled.count(), 2);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(0).toLongLong(), commandId);
        QCOMPARE(finished.at(0).at(1).toLongLong(),
                 journaled.at(1).at(0).toLongLong());
        QVERIFY(finished.at(0).at(2).toBool());
    }

    void exposesCommandsThroughTheSessionBoundary() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        QVERIFY(session.submitCommand("look"));
        QCOMPARE(commandSpy.count(), 0);
        session.notifyConnected();
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QString("look"));
    }

    void ownsStateAndResponseJournalWithoutAFrontend() {
        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;

        first.state()->setVital("health", "100");
        second.state()->setVital("health", "80");
        first.notifyText("A goblin arrives.<br/>", false);

        QCOMPARE(first.state()->vital("health"), QString("100"));
        QCOMPARE(second.state()->vital("health"), QString("80"));
        QCOMPARE(first.responseJournal()->size(), 1);
        QCOMPARE(second.responseJournal()->size(), 0);
    }

    void isolatesTransportLedgersAndSequencesPerCharacter() {
        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;

        QCOMPARE(first.notifyTransportConnected(1), qint64(1));
        QCOMPARE(second.notifyTransportConnected(1), qint64(1));
        QCOMPARE(first.recordInboundBytes(QByteArray("first"), 2), qint64(2));
        first.notifyText(QByteArray("normalized"), false);

        QCOMPARE(first.transportLedger()->size(), 2);
        QCOMPARE(second.transportLedger()->size(), 1);
        QCOMPARE(first.responseJournal()->eventsAfter(0).first().sequence, qint64(3));
        QCOMPARE(second.responseJournal()->size(), 0);
        QCOMPARE(second.transportLedger()->sequence(), qint64(1));
    }

    void bindsCommandResponsesToTheDispatchEvent() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions options;
        options.scope = GrayEngine::ResponseMatchScope::Buffer;
        QString error;

        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("look"), {{QStringLiteral("fresh result"), {}}}, options, &error,
            GrayEngine::CommandSource::Control);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyText("stale fresh result", false);
        QCOMPARE(finishedSpy.count(), 0);
        QCOMPARE(commandSpy.count(), 0);

        session.notifyConnected();
        QCOMPARE(commandSpy.count(), 1);
        session.notifyText("fresh result", false);
        QCOMPARE(finishedSpy.count(), 1);

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QVERIFY(result.dispatchSequence > result.submissionSequence);
        QCOMPARE(result.startSequence, result.dispatchSequence);
        QCOMPARE(result.commandText, QStringLiteral("look"));
        QCOMPARE(result.commandSource, static_cast<int>(GrayEngine::CommandSource::Control));
        QVERIFY(!result.input.contains(QStringLiteral("stale")));
    }

    // "...wait N seconds." discards the command server-side. Travel marks
    // its moves callerOwnsRebuff and re-sends them with its own step
    // bookkeeping; the engine must leave those alone. Both re-sending
    // executed the move twice (live 2026-08-26, Sang Munar: the duplicate
    // "go gate" walked the character back out of the gate it had just
    // entered; live 2026-09-15: two Segoltha strokes beached Alaint).
    void roundtimeRebuffLeavesMovementRetriesToTravel() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        GrayEngine::ResponseTransactionOptions moveOptions;
        moveOptions.completeOnRoom = true;
        moveOptions.callerOwnsRebuff = true;
        QString error;
        const qint64 stepId = session.submitCommandResponse(
            QStringLiteral("go gate"), {}, moveOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(stepId > 0, qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        // The travel session cancels the step transaction as the first act
        // of its own recovery; the engine handler runs after.
        QVERIFY(session.cancelResponseTransaction(stepId));
        session.notifyText(QByteArray("...wait 1 seconds."), false);
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
    }

    void roundtimeRebuffSkipsPipelinedBurstMovements() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        // Burst moves are pipelined so they never hold the response lane;
        // the lane guard alone would let the engine resend the newest move
        // while travel rewinds the burst cursor for the oldest.
        GrayEngine::ResponseTransactionOptions burstOptions;
        burstOptions.completeOnRoom = true;
        burstOptions.allowPipelinedDispatch = true;
        burstOptions.callerOwnsRebuff = true;
        QString error;
        QVERIFY(session.submitCommandResponse(
            QStringLiteral("east"), {}, burstOptions, &error,
            GrayEngine::CommandSource::Script) > 0);
        QCOMPARE(commandSpy.count(), 1);

        session.notifyText(QByteArray("...wait 1 seconds."), false);
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
    }

    // Live 2026-09-14 (Ratti): a prompt wait (fput-style send) closed on an
    // unrelated prompt, the roundtime resend fired after the script had
    // moved on, and it collided with the script's next command. The wait
    // now stays open through the resend: no prompt closes it until the
    // resend has dispatched, and the resend passes the held lane.
    void roundtimeRebuffHoldsAPromptWaitThroughTheResend() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);

        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("bob"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyText(QByteArray("...wait 1 seconds."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        // An unrelated chunk while the roundtime runs must not close it.
        session.notifyText(QByteArray("An eel bares its fangs at you."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);

        // Roundtime over: the resend goes out although the lane is held.
        session.state()->setRoundtime(0);
        session.commandDispatcher()->dispatchReady();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("You bob suddenly."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    void roundtimeRebuffStillResendsPlainScriptCommands() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        QVERIFY(session.submitCommand(QStringLiteral("forage rock"),
                                      GrayEngine::CommandSource::Script));
        QCOMPARE(commandSpy.count(), 1);

        // The safety-net resend must survive for fire-and-forget script
        // commands: the rebuff publishes the wait as roundtime, so the
        // resend queues behind it instead of dispatching instantly.
        session.notifyText(QByteArray("...wait 1 seconds."), false);
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
    }

    // Live 2026-10-29 (Ratti): the game glued the rebuff onto the end of a
    // creature attack it was printing; "get my throwing club" was never
    // resent and the wait ran out its 15 s. Speech that merely quotes the
    // rebuff ends in a quote mark and must not count.
    void roundtimeRebuffAtTheEndOfAnotherLineResends() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        QVERIFY(session.submitCommand(QStringLiteral("get my throwing club"),
                                      GrayEngine::CommandSource::Script));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyText(QByteArray(
            "Matza says, \"...wait 1 seconds.\""), false);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);

        session.notifyText(QByteArray(
            "* With pathetic timing, a blue-dappled prereni kicks out its "
            "hooves at you.  You turn aside some of the hoof with a simple "
            "steel parry stick.  ...wait 1 seconds."), false);
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
        session.state()->setRoundtime(0);
        session.commandDispatcher()->dispatchReady();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(),
                 QStringLiteral("get my throwing club"));
    }

    // The same text sent again as a fresh line gets a fresh resend budget
    // (Tirax 2026-09-25: ten "infuse om 50" in a row; after the first two
    // rebuffs no later one was resent and each waited out a 15 s timeout).
    void roundtimeRebuffResendsARepeatedCommandEveryTime() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        for (int round = 1; round <= 4; ++round) {
            QVERIFY(session.submitCommand(QStringLiteral("infuse om 50"),
                                          GrayEngine::CommandSource::Script));
            QCOMPARE(commandSpy.count(), round * 2 - 1);
            session.notifyText(QByteArray("...wait 1 seconds."), false);
            session.notifyPrompt();
            QCOMPARE(session.commandRouter()->pendingCount(), 1);
            session.state()->setRoundtime(0);
            session.commandDispatcher()->dispatchReady();
            QCOMPARE(commandSpy.count(), round * 2);
            session.notifyText(QByteArray("You tap into the mana from fifty of the surrounding streams."), false);
            session.notifyPrompt();
        }
        // A resend that is rebuffed again still draws the SAME budget: two
        // resends per fresh line, never a third.
        QVERIFY(session.submitCommand(QStringLiteral("infuse om 50"),
                                      GrayEngine::CommandSource::Script));
        for (int rebuff = 1; rebuff <= 3; ++rebuff) {
            session.notifyText(QByteArray("...wait 1 seconds."), false);
            session.notifyPrompt();
            session.state()->setRoundtime(0);
            session.commandDispatcher()->dispatchReady();
        }
        QCOMPARE(commandSpy.count(), 9 + 2);
    }

    // A pattern wait (bput-style send) is held through the resend too:
    // the send layer is the ONE actor for a rebuff (user law 2026-09-15),
    // so no script arm ever matches "...wait" and re-sends on its own —
    // not even a catch-all arm, which must not close on the rebuff line.
    void roundtimeRebuffHoldsAPatternWaitThroughTheResend() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);

        GrayEngine::ResponsePattern any;
        any.pattern = QStringLiteral("^.+$");
        GrayEngine::ResponseTransactionOptions armed;
        armed.completeOnPrompt = false;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("get my rock"), {any}, armed, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyText(QByteArray("...wait 1 seconds."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyText(QByteArray("An eel bares its fangs at you."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);

        session.state()->setRoundtime(0);
        session.commandDispatcher()->dispatchReady();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("You pick up a rock."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.matchedText, QStringLiteral("You pick up a rock."));
    }

    // The typeahead throttle rejects the newest command with no roundtime;
    // the send layer re-sends it after a beat (Lich's bput slept one
    // second) — the crossing runner and bput no longer do.
    void typeaheadRebuffResendsAfterABeat() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);

        QVERIFY(session.submitCommand(QStringLiteral("forage rock"),
                                      GrayEngine::CommandSource::Script));
        QCOMPARE(commandSpy.count(), 1);
        session.notifyText(
            QByteArray("Sorry, you may only type ahead 2 commands."), false);
        QCOMPARE(commandSpy.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(commandSpy.count(), 2, 3000);
    }

    // ----- Blocker recovery (user decision 2026-09-18) -----------------
    // The send layer makes every scripted command LAND through the game's
    // own blockers (stun, web, posture, performing), the way it already
    // does through roundtime and typeahead. Replay of Draegoth 2026-09-18
    // 08:29:22: `cast` dispatched, the stun tag landed, "You are still
    // stunned." came back, nothing was resent, the cast timed out at 15 s
    // and master-train died FATAL. Now: the wait is held, the resend waits
    // at the stun gate, and the spell's own line answers it.
    void stunnedReplyHoldsTheCastAndResendsWhenTheStunClears() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);

        GrayEngine::ResponsePattern success;
        success.pattern = QStringLiteral("You gesture");
        GrayEngine::ResponseTransactionOptions armed;
        armed.completeOnPrompt = false;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("cast"), {success}, armed, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        session.notifyText(QByteArray("You are still stunned."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        // The resend is queued but the gate holds it while the stun is up.
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
        session.commandDispatcher()->dispatchReady();
        QCOMPARE(commandSpy.count(), 1);
        // Ambient traffic during the stun closes nothing.
        session.notifyText(QByteArray("A lengthy grass eel whips at you."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("cast"));
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("You gesture at a lengthy grass eel."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.matchedText, QStringLiteral("You gesture"));
        QCOMPARE(result.input, QStringLiteral("You gesture at a lengthy grass eel."));
    }

    void webbedReplyHoldsTheWaitUntilTheWebClears() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("retreat"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconWEBBED"), QStringLiteral("y"));
        session.notifyText(QByteArray("You can't do that while entangled in a web."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        QCOMPARE(commandSpy.count(), 1);
        session.notifyStatus(QStringLiteral("IconWEBBED"), QStringLiteral("n"));
        QCOMPARE(commandSpy.count(), 2);
        session.notifyText(QByteArray("You retreat from combat."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    // The gate itself: nothing scripted is SENT while the stun indicator
    // is up (Draegoth 06:54:59: `bob` went out ten times in 1.5 s, each
    // answered "You are still stunned."). The first status change wakes it.
    void stunGateHoldsScriptCommandsUntilTheIndicatorClears() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        QVERIFY(session.submitCommand(QStringLiteral("bob"),
                                      GrayEngine::CommandSource::Script));
        session.commandDispatcher()->dispatchReady();
        QCOMPARE(commandSpy.count(), 0);
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QStringLiteral("bob"));
    }

    void manualCommandsAreNeitherGatedNorRecovered() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        QVERIFY(session.submitCommand(QStringLiteral("look"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(commandSpy.count(), 1);
        session.notifyText(QByteArray("You are still stunned."), false);
        session.notifyPrompt();
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        QCOMPARE(commandSpy.count(), 1);
    }

    void postureReplyStandsThenResendsOnceStanding() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponsePattern roundtime;
        roundtime.pattern = QStringLiteral("Roundtime");
        GrayEngine::ResponseTransactionOptions armed;
        armed.completeOnPrompt = false;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("jab"), {roundtime}, armed, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("n"));
        session.notifyText(QByteArray("You must be standing to do that."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        // The engine's stand went out; the jab waits for the indicator.
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("stand"));
        QCOMPARE(session.commandRouter()->pendingCount(), 0);

        session.notifyText(QByteArray("You stand back up."), false);
        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("y"));
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 3);
        QCOMPARE(commandSpy.at(2).at(0).toString(), QStringLiteral("jab"));
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("You jab a steel nightstick at a lengthy grass eel."), false);
        session.notifyText(QByteArray("Roundtime: 3 sec."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
    }

    // `stand` cost a roundtime and left the character down: overburdened
    // (user: the only thing that gives a roundtime on stand, and it's rng).
    // Kneel first, stand once more; a second failure is the end.
    void overburdenedStandKneelsAndStandsOnceMore() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("get my rock"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("n"));
        session.notifyText(QByteArray("You should stand up first."), false);
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("stand"));

        // The stand's answer: a roundtime, still down.
        session.state()->setRoundtime(300);
        session.notifyText(QByteArray("You are overburdened and cannot stand."), false);
        session.notifyText(QByteArray("Roundtime: 1 sec."), false);
        session.notifyPrompt();
        QTRY_COMPARE_WITH_TIMEOUT(commandSpy.count(), 4, 3000);
        QCOMPARE(commandSpy.at(2).at(0).toString(), QStringLiteral("kneel"));
        QCOMPARE(commandSpy.at(3).at(0).toString(), QStringLiteral("stand"));
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("You stand back up."), false);
        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("y"));
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 5);
        QCOMPARE(commandSpy.at(4).at(0).toString(), QStringLiteral("get my rock"));
        session.notifyText(QByteArray("You pick up a rock."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    void overburdenedTwiceEndsTheWaitAsBlocked() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("get my rock"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("n"));
        session.notifyText(QByteArray("You'll need to stand up first."), false);
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 2);
        session.state()->setRoundtime(300);
        session.notifyPrompt();
        QTRY_COMPARE_WITH_TIMEOUT(commandSpy.count(), 4, 3000);
        session.state()->setRoundtime(300);
        session.notifyPrompt();
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 3000);
        QCOMPARE(commandSpy.count(), 4);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Blocked);
        QVERIFY2(result.error.contains(QStringLiteral("overburdened")), qPrintable(result.error));
    }

    void standRefusalEndsTheWaitAsBlocked() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponsePattern any;
        any.pattern = QStringLiteral("^.+$");
        GrayEngine::ResponseTransactionOptions armed;
        armed.completeOnPrompt = false;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("jab"), {any}, armed, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconSTANDING"), QStringLiteral("n"));
        session.notifyText(QByteArray("You can't do that while lying down."), false);
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyText(QByteArray("You're unconscious."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Blocked);
        QCOMPARE(result.matchedText, QStringLiteral("You're unconscious."));
    }

    void performingReplyStopsPlayThenResends() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponsePattern success;
        success.pattern = QStringLiteral("You gesture");
        GrayEngine::ResponseTransactionOptions armed;
        armed.completeOnPrompt = false;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("cast"), {success}, armed, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyText(QByteArray("You should stop playing before you do that."), false);
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 3);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("stop play"));
        QCOMPARE(commandSpy.at(2).at(0).toString(), QStringLiteral("cast"));
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyText(QByteArray("You stop playing your song."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyText(QByteArray("You gesture."), false);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
    }

    void blockerWallEndsTheWaitAsBlocked() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        session.setBlockerRecoveryWallMs(250);
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("cast"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        session.notifyText(QByteArray("You are still stunned."), false);
        session.notifyPrompt();
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 3000);
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Blocked);
        QCOMPARE(result.matchedText, QStringLiteral("You are still stunned."));
    }

    void stoppingTheScriptCancelsThePendingResend() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("cast"), {}, promptOptions, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        session.notifyText(QByteArray("You are still stunned."), false);
        session.notifyPrompt();
        QCOMPARE(session.commandRouter()->pendingCount(), 1);
        QVERIFY(session.cancelResponseTransaction(transactionId));
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        session.notifyStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        QCOMPARE(commandSpy.count(), 1);
    }

    void rejectsTextReceivedBeforeDispatchButPublishedAfterward() {
        GrayEngine::EngineSession session;
        qint64 ingressSequence = 41;
        session.setIngressSequenceProvider(
            [&ingressSequence]() { return ingressSequence; });
        session.notifyConnected();

        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions options;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("bob"), {{QStringLiteral("Roundtime"), {}}},
            options, &error, GrayEngine::CommandSource::Control);
        QVERIFY2(transactionId > 0, qPrintable(error));

        // These bytes were already inside GrayDR when bob dispatched.  Their
        // parser publication is late, so journal order alone must not admit
        // them into bob's response window.
        session.notifyTextWithProvenance(
            QByteArray("Roundtime: 4 sec."), false, ingressSequence);
        QCOMPARE(finishedSpy.count(), 0);

        ++ingressSequence;
        session.notifyTextWithProvenance(
            QByteArray("Roundtime: 4 sec."), false, ingressSequence);
        QCOMPARE(finishedSpy.count(), 1);

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
    }

    void rejectsPromptReceivedBeforeDispatchButPublishedAfterward() {
        GrayEngine::EngineSession session;
        qint64 ingressSequence = 51;
        session.setIngressSequenceProvider(
            [&ingressSequence]() { return ingressSequence; });
        session.notifyConnected();

        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions options;
        options.completeOnPrompt = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("look"), {}, options, &error,
            GrayEngine::CommandSource::Control);
        QVERIFY2(transactionId > 0, qPrintable(error));

        session.notifyPromptWithProvenance(ingressSequence);
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyPromptWithProvenance(++ingressSequence);
        QCOMPARE(finishedSpy.count(), 1);

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    // Lich issue_command shape (2026-09-17): a prompt_after read ignores
    // every prompt until its start line has arrived. Live: the game's
    // periodic spell-window refresh carries a prompt 80 ms after TOUCH was
    // sent; the plain prompt-completed read closed empty and Alaint told
    // an injured Dehaka "done".
    void promptAfterIgnoresPromptsBeforeTheStartLine() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions options;
        options.scope = GrayEngine::ResponseMatchScope::Line;
        options.completeOnPrompt = true;
        options.promptAfterPattern = QStringLiteral("^Your body feels\\b");
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("health"), {}, options, &error,
            GrayEngine::CommandSource::Script);
        QVERIFY2(transactionId > 0, qPrintable(error));

        // The spell-window refresh: lines and a prompt, none of them ours.
        session.notifyText(QByteArray("Heal  (11 roisaen)\n"), true);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyText(QByteArray("Your body feels at full strength.\n"), true);
        session.notifyText(QByteArray("Your spirit feels full of life.\n"), true);
        session.notifyText(QByteArray("You have no significant injuries.\n"), true);
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
        QVERIFY(result.diagnosticLines.contains(
            QStringLiteral("You have no significant injuries.")));
    }

    void rejectsRoomReceivedBeforeDispatchButPublishedAfterward() {
        GrayEngine::EngineSession session;
        qint64 ingressSequence = 61;
        session.setIngressSequenceProvider(
            [&ingressSequence]() { return ingressSequence; });
        session.notifyConnected();

        QSignalSpy finishedSpy(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        GrayEngine::ResponseTransactionOptions options;
        options.completeOnRoom = true;
        QString error;
        const qint64 transactionId = session.submitCommandResponse(
            QStringLiteral("look"), {}, options, &error,
            GrayEngine::CommandSource::Control);
        QVERIFY2(transactionId > 0, qPrintable(error));

        session.notifyRoomWithProvenance(ingressSequence);
        session.notifyRoomPushCompletedWithProvenance(
            QStringLiteral("61"), ingressSequence);
        QCOMPARE(finishedSpy.count(), 0);

        session.notifyRoomWithProvenance(++ingressSequence);
        session.notifyRoomPushCompletedWithProvenance(
            QStringLiteral("62"), ingressSequence);
        QCOMPARE(finishedSpy.count(), 1);

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(session.takeResponseTransactionResult(transactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Room);
    }

    void holdsFollowupDispatchUntilTheWholeIngressBatchDrains() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finished(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);

        GrayEngine::ResponseTransactionOptions options;
        const qint64 targetId = session.submitCommandResponse(
            QStringLiteral("target STAMPEDE 30"),
            {{QStringLiteral("With meditative movements you"), {}}},
            options, nullptr, GrayEngine::CommandSource::Control);
        QVERIFY(targetId > 0);
        QCOMPARE(commands.count(), 1);

        QObject::connect(
            &session, &GrayEngine::EngineSession::responseTransactionFinished,
            &session, [&](qint64 transactionId) {
                if (transactionId != targetId)
                    return;
                GrayEngine::ResponseTransactionOptions followup;
                followup.completeOnPrompt = true;
                QVERIFY(session.submitCommandResponse(
                    QStringLiteral("perc"), {}, followup, nullptr,
                    GrayEngine::CommandSource::Control) > 0);
            });

        session.beginIngressBatch();
        session.notifyText(
            "With meditative movements you prepare your body for the "
            "Stampede spell.", false);
        // The match completes the transaction, but the script is not handed
        // the result until the whole socket batch has drained: the tags and
        // prompt behind the answer line must already be in SessionState.
        QCOMPARE(finished.count(), 0);
        QCOMPARE(commands.count(), 1);
        session.notifyText(
            "You begin to weave mana lines into a target pattern around "
            "a void-black umbral moth.", false);
        QCOMPARE(finished.count(), 0);
        QCOMPARE(commands.count(), 1);
        session.endIngressBatch();

        QCOMPARE(finished.count(), 1);
        QCOMPARE(commands.count(), 2);
        QCOMPARE(commands.at(1).at(0).toString(), QStringLiteral("perc"));
    }

    // Live 2026-09-12 (Draegoth, astrology): "prepare PG 19" matched on
    // "You raise your palms", the script's wait_prep read a zero countdown
    // because the packet's castTime/prompt were still queued behind the
    // answer line, and "cast" went out 25 ms later — hopeless backfire.
    void scriptSeesThePrepCountdownRecordedBehindItsAnswerLine() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QString error;
        QVERIFY2(session.run(
            "dr.command('prepare PG 19', {'You raise your palms'}); "
            "dr.wait_prep(); dr.send('cast')", &error), qPrintable(error));
        QCOMPARE(commands.count(), 1);
        QCOMPARE(commands.at(0).at(0).toString(),
                 QStringLiteral("prepare PG 19"));

        session.beginIngressBatch();
        session.notifyText(
            "You raise your palms skyward, chanting the equation of the "
            "Piercing Gaze spell.", false);
        // The castTime tag lands after the answer line in the same batch.
        session.state()->setCastRoundtime(600);
        session.notifyPrompt();
        QCOMPARE(commands.count(), 1);
        session.endIngressBatch();

        // Resumed only now, with the countdown visible: no cast yet.
        QCOMPARE(commands.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(commands.count(), 2, 3000);
        QCOMPARE(commands.at(1).at(0).toString(), QStringLiteral("cast"));
    }

    void pipelinesBoundedResponsesAndKeepsRoomOrdinalsDistinct() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finished(
            &session, &GrayEngine::EngineSession::responseTransactionFinished);
        QList<qint64> transactions;
        const QStringList route{
            QStringLiteral("southwest"), QStringLiteral("southwest"),
            QStringLiteral("south"), QStringLiteral("south")};

        for (int ordinal = 1; ordinal <= 4; ++ordinal) {
            GrayEngine::ResponseTransactionOptions options;
            options.completeOnRoom = true;
            options.allowPipelinedDispatch = true;
            options.completeOnRoomOrdinal = ordinal;
            transactions.append(session.submitCommandResponse(
                route.at(ordinal - 1), {}, options, nullptr,
                GrayEngine::CommandSource::Control));
            QVERIFY(transactions.last() > 0);
        }
        QCOMPARE(commands.count(), 4);
        for (int index = 0; index < route.size(); ++index)
            QCOMPARE(commands.at(index).at(0).toString(), route.at(index));
        QVERIFY(!session.commandRouter()->waitingForCompletion());

        // A real room push updates the room window several times.  Those
        // component updates must not consume multiple movement ordinals.
        for (int room = 1; room <= 4; ++room) {
            for (int component = 0; component < 5; ++component)
                session.notifyRoomWithProvenance(room);
            QCOMPARE(finished.count(), room - 1);
            session.notifyRoomPushCompletedWithProvenance(
                QString::number(room), room);
            QCOMPARE(finished.count(), room);
            GrayEngine::ResponseTransactionResult result;
            QVERIFY(session.takeResponseTransactionResult(
                transactions.at(room - 1), &result));
            QCOMPARE(result.reason, GrayEngine::ResponseReason::Room);
        }
    }

    void preservesMixedPipelineOrderWhenAnIngressBatchHoldsDispatch() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        const QStringList route{
            QStringLiteral("southwest"), QStringLiteral("southwest"),
            QStringLiteral("south"), QStringLiteral("south")};

        session.beginIngressBatch();
        for (int index = 0; index < route.size(); ++index) {
            GrayEngine::ResponseTransactionOptions options;
            options.completeOnRoom = true;
            options.allowPipelinedDispatch = true;
            options.completeOnRoomOrdinal = index + 1;
            QVERIFY(session.submitCommandResponse(
                route.at(index), {}, options, nullptr,
                GrayEngine::CommandSource::Control) > 0);
        }
        QCOMPARE(commands.count(), 0);
        const QList<GrayEngine::QueuedCommand> queued =
            session.commandRouter()->pendingCommands();
        QCOMPARE(queued.size(), route.size());
        for (int index = 0; index < route.size(); ++index) {
            QCOMPARE(queued.at(index).text, route.at(index));
            QCOMPARE(queued.at(index).priority,
                     GrayEngine::CommandPriority::Normal);
        }
        session.endIngressBatch();

        QCOMPARE(commands.count(), route.size());
        for (int index = 0; index < route.size(); ++index)
            QCOMPARE(commands.at(index).at(0).toString(), route.at(index));
    }

    void burstWalkingActuallyDispatchesThroughTheRealResponseLane() {
        GrayEngine::TravelGraph graph;
        for (qint64 id = 1; id <= 9; ++id) {
            GrayEngine::TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Road %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from < 9; ++from) {
            GrayEngine::TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action.kind = GrayEngine::TravelActionKind::Direction;
            edge.action.direction = GrayEngine::TravelDirection::North;
            edge.cost.ms = 200;
            edge.cost.provenance = GrayEngine::TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }

        GrayEngine::EngineSession engineSession;
        GrayEngine::TravelSession travelSession;
        travelSession.setGraph(&graph);
        travelSession.setCommandOwner(&engineSession);
        travelSession.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("4")}};
        });
        engineSession.setTravelSession(&travelSession);
        engineSession.state()->setRoomNumber(QStringLiteral("1"));
        travelSession.onRoomNumber(QStringLiteral("1"));
        engineSession.notifyConnected();
        QSignalSpy commands(&engineSession,
                            &GrayEngine::EngineSession::commandReady);
        QSignalSpy finished(
            &engineSession,
            &GrayEngine::EngineSession::responseTransactionFinished);
        connect(&engineSession,
                &GrayEngine::EngineSession::responseTransactionFinished,
                &travelSession,
                &GrayEngine::TravelSession::onTransactionFinished);

        QVERIFY(travelSession.startToRoom(9).started);
        QCOMPARE(commands.count(), 1); // dirty-start safety move is solo

        // The first room receipt opens typeahead=4: one processing command
        // plus four genuinely queued beyond it, all through EngineSession's
        // real router/dispatcher rather than FakeCommandOwner submissions.
        engineSession.state()->setRoomNumber(QStringLiteral("2"));
        for (int component = 0; component < 5; ++component)
            engineSession.notifyRoomWithProvenance(2);
        QCOMPARE(finished.count(), 0);
        travelSession.onRoomPushCompleted(QStringLiteral("2"));
        engineSession.notifyRoomPushCompletedWithProvenance(
            QStringLiteral("2"), 2);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(commands.count(), 6);
        for (int index = 1; index < commands.count(); ++index)
            QCOMPARE(commands.at(index).at(0).toString(),
                     QStringLiteral("north"));
        QVERIFY(!engineSession.commandRouter()->waitingForCompletion());

        // Each later push retires exactly one response transaction even
        // though the room window emits several state updates.  The rolling
        // window replenishes in FIFO order and reaches the destination.
        for (int room = 3; room <= 9; ++room) {
            engineSession.state()->setRoomNumber(QString::number(room));
            for (int component = 0; component < 5; ++component)
                engineSession.notifyRoomWithProvenance(room);
            QCOMPARE(finished.count(), room - 2);
            travelSession.onRoomPushCompleted(QString::number(room));
            engineSession.notifyRoomPushCompletedWithProvenance(
                QString::number(room), room);
            // Arrival cancels the final response transaction as soon as the
            // travel conductor confirms room 9, before the engine publishes
            // that same canonical push.  Every intermediate push still
            // retires exactly one transaction.
            QCOMPARE(finished.count(), qMin(room - 1, 7));
        }
        QCOMPARE(commands.count(), 8);
        QVERIFY(!travelSession.active());
    }

    void boundsForgottenCompletedResponseResults() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        GrayEngine::ResponseTransactionOptions options;
        options.completeOnPrompt = true;
        qint64 firstTransactionId = 0;
        qint64 lastTransactionId = 0;

        for (int index = 0; index < 300; ++index) {
            const qint64 transactionId = session.submitCommandResponse(
                QStringLiteral("look"), {}, options);
            QVERIFY(transactionId > 0);
            if (index == 0) firstTransactionId = transactionId;
            lastTransactionId = transactionId;
            session.notifyPrompt();
        }

        GrayEngine::ResponseTransactionResult result;
        QVERIFY(!session.takeResponseTransactionResult(firstTransactionId, &result));
        QVERIFY(session.takeResponseTransactionResult(lastTransactionId, &result));
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
    }

    void runsLuaThroughTheSessionBoundary() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run("dr.send('north')", &error), qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QString("north"));
    }

    void atomicallyProjectsCommandScopedSkillCatalogs() {
        GrayEngine::EngineSession session;
        QSignalSpy completed(
            &session, &GrayEngine::EngineSession::skillCatalogRefreshFinished);
        session.notifyConnected();

        QVERIFY(session.submitCommand(QStringLiteral("exp all 0"),
                                      GrayEngine::CommandSource::Control));
        session.notifyText(
            "Shield Usage: 123 45% very focused (21/34)  "
            "Light Edged: 98 7% clear (0/34)", false);
        QCOMPARE(session.state()->skillCount(), 0);
        QVERIFY(!session.state()->skillCollectionMetadata().complete);

        session.notifyPrompt();
        QCOMPARE(completed.count(), 1);
        QCOMPARE(completed.at(0).at(0).toBool(), true);
        QCOMPARE(completed.at(0).at(1).toInt(), 2);
        QCOMPARE(session.state()->skillCount(), 2);
        QVERIFY(session.state()->skillCollectionMetadata().complete);
        QCOMPARE(session.state()->skillCollectionMetadata().provenance,
                 QStringLiteral("exp-all-command"));
        bool found = false;
        QCOMPARE(session.state()->skillRecord(
                     QStringLiteral("shield usage"), &found).mindstate, 21);
        QVERIFY(found);

        QVERIFY(session.submitCommand(QStringLiteral("look")));
        session.notifyText("Appraisal: 555 12% engaged (23/34)", false);
        session.notifyPrompt();
        QCOMPARE(session.state()->skillCount(), 2);
        QCOMPARE(completed.count(), 1);

        QVERIFY(session.submitCommand(QStringLiteral("EXP ALL 0")));
        session.notifyText("malformed catalog response", false);
        session.notifyPrompt();
        QCOMPARE(completed.count(), 1);
        QCOMPARE(session.state()->skillCount(), 2);
        QVERIFY(session.state()->skillCollectionMetadata().complete);

        QVERIFY(session.submitCommand(QStringLiteral("exp all 0")));
        for (int index = 0; index <= GrayEngine::MaximumSkillRecords; ++index) {
            session.notifyText(QStringLiteral("Synthetic Skill %1: %2 1% clear (0/34)")
                                   .arg(index).arg(index).toUtf8(), false);
        }
        session.notifyPrompt();
        QCOMPARE(completed.count(), 2);
        QCOMPARE(completed.at(1).at(0).toBool(), false);
        QCOMPARE(completed.at(1).at(1).toInt(), 0);
        QCOMPARE(session.state()->skillCount(), 2);
        QVERIFY(session.state()->skillCollectionMetadata().complete);
    }

    void bootstrapsSkillsOncePerConnectionAndInvalidatesOnDisconnect() {
        GrayEngine::EngineSession session;
        const QString libraries = QFINDTESTDATA(
            "../deploy/common/scripts/lib");
        QVERIFY2(!libraries.isEmpty(), "shared Lua libraries are missing");
        session.luaEngine()->setLibraryDirectory(libraries);
        session.setAutomaticSkillBootstrap(true);
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandDispatched);
        QSignalSpy completed(
            &session, &GrayEngine::EngineSession::skillCatalogRefreshFinished);
        QSignalSpy scriptFinished(&session, &GrayEngine::EngineSession::scriptFinished);

        session.notifyConnected();
        QCOMPARE(commands.count(), 1);
        QCOMPARE(commands.at(0).at(2).toString(), QStringLiteral("info"));
        QCOMPARE(commands.at(0).at(4).toString(),
                 QStringLiteral("engine:char-info-bootstrap"));
        QString error;
        QVERIFY2(session.run(
            "local ok,s=dr.skills.ensure(); assert(ok and s.complete); "
            "local lock=dr.skills.get('Locksmithing'); "
            "assert(lock.capped and lock.mindstate==34)", &error),
            qPrintable(error));
        session.notifyText("Name: Test Guild: Commoner Circle: 1", false);
        session.notifyPrompt();
        QCOMPARE(commands.count(), 2);
        QCOMPARE(commands.at(1).at(2).toString(),
                 QStringLiteral("exp all 0"));
        session.notifyText(
            "Locksmithing: 1750 0% clear (0/34)  "
            "Athletics: 600 12% thoughtful (4/34)", false);
        session.notifyPrompt();
        QTRY_COMPARE_WITH_TIMEOUT(scriptFinished.count(), 1, 1000);
        QVERIFY(scriptFinished.at(0).at(0).toBool());
        QCOMPARE(completed.count(), 1);
        QVERIFY(completed.at(0).at(0).toBool());
        QVERIFY(session.state()->skillCollectionMetadata().complete);
        QCOMPARE(session.state()->skillRecord(
                     QStringLiteral("Locksmithing")).mindstate, 34);

        // The live ability snapshot runs after ranks and before the independent
        // modifier snapshot. Repeated connected notifications must not queue
        // any bootstrap again.
        QCOMPARE(commands.count(), 3);
        QCOMPARE(commands.at(2).at(2).toString(), QStringLiteral("ability"));
        QCOMPARE(commands.at(2).at(4).toString(),
                 QStringLiteral("engine:ability-bootstrap"));
        session.notifyText("You have no abilities.", false);
        session.notifyPrompt();
        QCOMPARE(commands.count(), 4);
        QCOMPARE(commands.at(3).at(2).toString(), QStringLiteral("exp mods"));
        QCOMPARE(commands.at(3).at(4).toString(),
                 QStringLiteral("engine:skill-modifiers"));
        session.notifyConnected();
        QCOMPARE(commands.count(), 4);

        session.notifyDisconnected();
        QCOMPARE(session.state()->skillCount(), 0);
        QVERIFY(!session.state()->skillCollectionMetadata().complete);
        QCOMPARE(session.state()->skillCollectionMetadata().provenance,
                 QStringLiteral("disconnected"));

        session.notifyConnected();
        QCOMPARE(commands.count(), 5);
        QCOMPARE(commands.at(4).at(4).toString(),
                 QStringLiteral("engine:char-info-bootstrap"));
    }
};

QTEST_MAIN(EngineBoundaryTest)
#include "tst_engine_boundary.moc"
