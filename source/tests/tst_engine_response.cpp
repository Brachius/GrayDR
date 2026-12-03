#include <QtTest>

#include "../engine/responsejournal.h"

class EngineResponseTest : public QObject {
    Q_OBJECT

private slots:
    void normalizesRenderedTextWithoutConfusingVisibleEntitiesForTags() {
        QCOMPARE(GrayEngine::ResponseJournal::normalizeRenderedText(
                     QStringLiteral("<span class=\"bold\">A &lt; B</span><br/>C &amp; D")),
                 QStringLiteral("A < B\nC & D"));
        // The GUI escapes apostrophes as &apos;; script text must get
        // them back or "isn't"/"don't" patterns never match (live
        // repair-dropoff failure 2026-08-16).
        QCOMPARE(GrayEngine::ResponseJournal::normalizeRenderedText(
                     QStringLiteral(
                         "Ylono shrugs and says, &quot;I will not repair "
                         "something that isn&apos;t broken.&quot;")),
                 QStringLiteral("Ylono shrugs and says, \"I will not "
                                "repair something that isn't broken.\""));
        // Full entity coverage: numeric decimal and hex forms, and
        // unknown named entities stay visible instead of vanishing.
        QCOMPARE(GrayEngine::ResponseJournal::normalizeRenderedText(
                     QStringLiteral("A&#39;B &#x41; e&apos;er &amp;&lt;"
                                    " &unknown; &nbsp;done")),
                 QStringLiteral("A'B A e'er &< &unknown;  done"));
    }

    void restoresLineBoundariesInRenderedTextBetween() {
        // The parser strips the newline from each delivered line; the
        // journal must restore it or a multi-line listing (inv list
        // full) collapses into one unparseable run (live gear-detect
        // finding 2026-08-15). Partial chunks stay joined.
        GrayEngine::ResponseJournal journal;
        const qint64 before = journal.sequence();
        journal.appendText(QStringLiteral("first line"),
                           QStringLiteral("first line"), true, 1);
        journal.appendText(QStringLiteral("second "),
                           QStringLiteral("second "), false, 2);
        journal.appendText(QStringLiteral("half"),
                           QStringLiteral("half"), true, 3);
        QCOMPARE(journal.renderedTextBetween(before, journal.sequence()),
                 QStringLiteral("first line\nsecond half\n"));
    }

    void excludesStaleTextAndMatchesSplitBufferedInput() {
        GrayEngine::ResponseJournal journal;
        journal.appendRenderedText(QStringLiteral("stale success"), true, 1);
        GrayEngine::ResponseTransactionOptions options;
        options.scope = GrayEngine::ResponseMatchScope::Buffer;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(), {{QStringLiteral("You get (?<item>.+)\\."), {}}}, options);
        transaction.activate(10);

        journal.appendText(QStringLiteral("You ge"), QStringLiteral("You ge"), false, 11);
        QCOMPARE(transaction.evaluate(journal, 11).reason, GrayEngine::ResponseReason::Pending);
        journal.appendText(QStringLiteral("t a sword."), QStringLiteral("t a sword."), true, 12);
        const auto result = transaction.evaluate(journal, 12);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.namedCaptures.value(QStringLiteral("item")), QStringLiteral("a sword"));
        QVERIFY(!result.input.contains(QStringLiteral("stale")));
    }

    void usesArrivalThenPatternOrderForLineMatches() {
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(),
            {{QStringLiteral("You .*"), {}}, {QStringLiteral("You get"), {}}});
        transaction.activate(0);
        journal.appendText(QString(), QStringLiteral("noise\nYou get a sword"), true, 1);

        const auto result = transaction.evaluate(journal, 1);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.patternIndex, 0);
        QCOMPARE(result.input, QStringLiteral("You get a sword"));
    }

    void answerClockWaitsOutAGameFreeze() {
        // Alaint, 2026-10-01 11:58: "put my suede pouch in my haversack"
        // left at 19.2 s, the game sent nothing until 34.8 s, and the answer
        // came at 34.9 s - after the old 15 s clock had already failed the
        // wait. The clock now starts at the game's first traffic after a
        // one-second grace.
        GrayEngine::ResponseTransactionOptions options;
        options.timeoutMs = 15000;
        options.timeoutStartsOnGameActivity = true;
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(), {{QStringLiteral("You put"), {}}}, options);
        transaction.activate(19200);

        // Traffic inside the grace was already on its way: no clock.
        journal.appendPrompt(19300);
        QCOMPARE(transaction.evaluate(journal, 19300).reason,
                 GrayEngine::ResponseReason::Pending);
        // The freeze: silence well past 15 s does not time out.
        QCOMPARE(transaction.evaluate(journal, 34220).reason,
                 GrayEngine::ResponseReason::Pending);
        // The game speaks again (the Appraisal skill line), then answers.
        journal.appendPrompt(34838);
        QCOMPARE(transaction.evaluate(journal, 34838).reason,
                 GrayEngine::ResponseReason::Pending);
        journal.appendText(QString(),
            QStringLiteral("You put your pouch in your haversack."), true, 34914);
        QCOMPARE(transaction.evaluate(journal, 34914).reason,
                 GrayEngine::ResponseReason::Match);

        // Once the game is talking, a wrong answer still times out 15 s
        // after that first traffic.
        GrayEngine::ResponseTransaction unanswered(
            journal.sequence(), {{QStringLiteral("You put"), {}}}, options);
        unanswered.activate(100000);
        journal.appendPrompt(102000);
        QCOMPARE(unanswered.evaluate(journal, 116999).reason,
                 GrayEngine::ResponseReason::Pending);
        QCOMPARE(unanswered.evaluate(journal, 117000).reason,
                 GrayEngine::ResponseReason::Timeout);

        // Without the option (travel) the clock starts at the send.
        GrayEngine::ResponseTransactionOptions plain;
        plain.timeoutMs = 15000;
        GrayEngine::ResponseTransaction travel(
            journal.sequence(), {{QStringLiteral("You put"), {}}}, plain);
        travel.activate(200000);
        QCOMPARE(travel.evaluate(journal, 215000).reason,
                 GrayEngine::ResponseReason::Timeout);
    }

    void returnsNamedOptionalCapturesAndExplicitRegexOptions() {
        GrayEngine::NativeRegexOptions regexOptions;
        regexOptions.caseInsensitive = true;
        regexOptions.dotAll = true;
        GrayEngine::ResponseTransactionOptions options;
        options.scope = GrayEngine::ResponseMatchScope::Buffer;
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(),
            {{QStringLiteral("^start.(?<word>[a-z]+)(?<missing>Z)?$"), regexOptions}}, options);
        transaction.activate(0);
        journal.appendText(QString(), QStringLiteral("START\nvalue"), true, 1);

        const auto result = transaction.evaluate(journal, 1);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.namedCaptures.value(QStringLiteral("word")), QStringLiteral("value"));
        QVERIFY(!result.namedCaptures.contains(QStringLiteral("missing")));
        QCOMPARE(result.captureMatched.size(), 3);
        QVERIFY(!result.captureMatched.at(2));
    }

    void distinguishesRuntimeRegexLimitsFromInvalidPatterns() {
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(), {{QStringLiteral("^(a+)+$"), {}}});
        transaction.activate(0);
        journal.appendText(
            QString(), QString(256, QLatin1Char('a')) + QLatin1Char('!'), true, 1);

        const auto result = transaction.evaluate(journal, 1);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::RegexError);
        QCOMPARE(result.regexFailure, GrayEngine::NativeMatchFailure::MatchLimit);
        QVERIFY(result.error.contains(QStringLiteral("match limit")));
    }

    // Live 2026-09-14: a prompt wait closed on an unrelated prompt, the
    // roundtime resend fired after the script moved on, and it collided
    // with the next command. Held for the resend, the wait ignores every
    // prompt until the resend dispatches and completes only on its answer.
    void holdsAPromptWaitOpenThroughARoundtimeResend() {
        GrayEngine::ResponseTransactionOptions options;
        options.completeOnPrompt = true;
        GrayEngine::ResponseJournal journal;
        GrayEngine::CommandResponseTransaction wait(1, 7, journal.sequence(), 0, {}, options);
        journal.appendCommandDispatched(7, QStringLiteral("bob"), 1, 10, QStringLiteral("script:4"), 100);
        QCOMPARE(wait.evaluate(journal, 10).reason, GrayEngine::ResponseReason::Pending);

        journal.appendRenderedText(QStringLiteral("...wait 3 seconds."), true, 11, 101);
        QVERIFY(wait.holdForResend());
        journal.appendPrompt(12, 102);
        QCOMPARE(wait.evaluate(journal, 12).reason, GrayEngine::ResponseReason::Pending);
        journal.appendRenderedText(QStringLiteral("An eel bares its fangs at you."), true, 13, 103);
        journal.appendPrompt(14, 104);
        QCOMPARE(wait.evaluate(journal, 14).reason, GrayEngine::ResponseReason::Pending);

        journal.appendCommandDispatched(8, QStringLiteral("bob"), 1, 20, QStringLiteral("script:4"), 110);
        journal.appendRenderedText(QStringLiteral("You bob suddenly."), true, 21, 111);
        journal.appendPrompt(22, 112);
        const GrayEngine::ResponseTransactionResult result = wait.evaluate(journal, 22);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Prompt);
        QCOMPARE(result.commandId, qint64(7));
    }

    void reportsPromptDisconnectAndTimeoutDistinctly() {
        GrayEngine::ResponseTransactionOptions promptOptions;
        promptOptions.completeOnPrompt = true;
        GrayEngine::ResponseJournal promptJournal;
        GrayEngine::ResponseTransaction prompt(
            promptJournal.sequence(), {{QStringLiteral("never"), {}}}, promptOptions);
        prompt.activate(0);
        promptJournal.appendPrompt(1);
        QCOMPARE(prompt.evaluate(promptJournal, 1).reason, GrayEngine::ResponseReason::Prompt);

        GrayEngine::ResponseJournal disconnectJournal;
        GrayEngine::ResponseTransaction disconnected(
            disconnectJournal.sequence(), {{QStringLiteral("never"), {}}});
        disconnected.activate(0);
        disconnectJournal.appendDisconnected(2);
        QCOMPARE(disconnected.evaluate(disconnectJournal, 2).reason,
                 GrayEngine::ResponseReason::Disconnected);

        GrayEngine::ResponseTransactionOptions timeoutOptions;
        timeoutOptions.timeoutMs = 50;
        GrayEngine::ResponseJournal timeoutJournal;
        GrayEngine::ResponseTransaction timeout(
            timeoutJournal.sequence(), {{QStringLiteral("never"), {}}}, timeoutOptions);
        timeout.activate(100);
        QCOMPARE(timeout.evaluate(timeoutJournal, 149).reason, GrayEngine::ResponseReason::Pending);
        QCOMPARE(timeout.evaluate(timeoutJournal, 150).reason, GrayEngine::ResponseReason::Timeout);
    }

    void boundsJournalBufferAndDiagnostics() {
        GrayEngine::ResponseJournal journal(8);
        const qint64 start = journal.sequence();
        GrayEngine::ResponseTransactionOptions options;
        options.maximumDiagnosticLines = 2;
        options.maximumBufferCharacters = 8;
        options.scope = GrayEngine::ResponseMatchScope::Buffer;
        GrayEngine::ResponseTransaction transaction(
            start, {{QStringLiteral("never"), {}}}, options);
        transaction.activate(0);
        journal.appendText(QString(), QStringLiteral("first"), true, 1);
        journal.appendText(QString(), QStringLiteral("second"), true, 2);
        journal.appendText(QString(), QStringLiteral("third"), true, 3);

        const auto result = transaction.evaluate(journal, 3);
        QCOMPARE(journal.size(), 3);
        QCOMPARE(result.diagnosticLines, QStringList({QStringLiteral("second"), QStringLiteral("third")}));
        QVERIFY(result.diagnosticsTruncated);
    }

    void keepsCharacterJournalsIsolated() {
        GrayEngine::ResponseJournal luxur;
        GrayEngine::ResponseJournal croflux;
        GrayEngine::ResponseTransaction luxurWait(
            luxur.sequence(), {{QStringLiteral("ready"), {}}});
        GrayEngine::ResponseTransaction crofluxWait(
            croflux.sequence(), {{QStringLiteral("ready"), {}}});
        luxurWait.activate(0);
        crofluxWait.activate(0);
        luxur.appendText(QString(), QStringLiteral("ready"), true, 1);

        QCOMPARE(luxurWait.evaluate(luxur, 1).reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(crofluxWait.evaluate(croflux, 1).reason, GrayEngine::ResponseReason::Pending);
    }

    void startsCommandResponsesAtActualDispatch() {
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransactionOptions options;
        options.scope = GrayEngine::ResponseMatchScope::Buffer;
        GrayEngine::CommandResponseTransaction transaction(
            7, 42, journal.sequence(), 10,
            {{QStringLiteral("response ready"), {}}}, options);

        journal.appendText(QStringLiteral("stale response ready"),
                           QStringLiteral("stale response ready"), true, 11);
        QCOMPARE(transaction.evaluate(journal, 11).reason,
                 GrayEngine::ResponseReason::Pending);

        const qint64 dispatchSequence = journal.appendCommandDispatched(
            42, QStringLiteral("look"), 0, 12, QStringLiteral("manual-command-line"));
        QCOMPARE(transaction.evaluate(journal, 12).reason,
                 GrayEngine::ResponseReason::Pending);
        journal.appendText(QStringLiteral("response "), QStringLiteral("response "), false, 13);
        journal.appendText(QStringLiteral("ready"), QStringLiteral("ready"), true, 14);

        const auto result = transaction.evaluate(journal, 14);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.transactionId, qint64(7));
        QCOMPARE(result.commandId, qint64(42));
        QCOMPARE(result.commandOwner, QStringLiteral("manual-command-line"));
        QCOMPARE(result.dispatchSequence, dispatchSequence);
        QCOMPARE(result.startSequence, dispatchSequence);
        QVERIFY(!result.input.contains(QStringLiteral("stale")));
    }

    void keepsCompetingCommandCursorsIndependent() {
        GrayEngine::ResponseJournal journal;
        GrayEngine::CommandResponseTransaction first(
            1, 101, journal.sequence(), 0, {{QStringLiteral("first result"), {}}});
        GrayEngine::CommandResponseTransaction second(
            2, 102, journal.sequence(), 0, {{QStringLiteral("second result"), {}}});

        journal.appendCommandDispatched(101, QStringLiteral("first"), 0, 1);
        journal.appendText(QString(), QStringLiteral("first result"), true, 2);
        QCOMPARE(first.evaluate(journal, 2).reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(second.evaluate(journal, 2).reason, GrayEngine::ResponseReason::Pending);

        journal.appendCommandDispatched(102, QStringLiteral("second"), 0, 3);
        journal.appendText(QString(), QStringLiteral("second result"), true, 4);
        const auto secondResult = second.evaluate(journal, 4);
        QCOMPARE(secondResult.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(secondResult.input, QStringLiteral("second result"));
    }

    void reportsRoomDisconnectAndDispatchTimeoutForCommands() {
        GrayEngine::ResponseJournal roomJournal;
        GrayEngine::ResponseTransactionOptions roomOptions;
        roomOptions.completeOnRoom = true;
        GrayEngine::CommandResponseTransaction room(
            1, 10, roomJournal.sequence(), 0, {}, roomOptions);
        roomJournal.appendCommandDispatched(10, QStringLiteral("north"), 0, 1);
        QCOMPARE(room.evaluate(roomJournal, 1).reason, GrayEngine::ResponseReason::Pending);
        roomJournal.appendRoom(2);
        QCOMPARE(room.evaluate(roomJournal, 2).reason, GrayEngine::ResponseReason::Room);

        GrayEngine::ResponseJournal disconnectJournal;
        GrayEngine::CommandResponseTransaction disconnected(
            2, 20, disconnectJournal.sequence(), 0, {}, {});
        disconnectJournal.appendDisconnected(3);
        QCOMPARE(disconnected.evaluate(disconnectJournal, 3).reason,
                 GrayEngine::ResponseReason::Disconnected);
        QCOMPARE(disconnected.result().dispatchSequence, qint64(0));

        GrayEngine::ResponseJournal timeoutJournal;
        GrayEngine::ResponseTransactionOptions timeoutOptions;
        timeoutOptions.dispatchTimeoutMs = 50;
        GrayEngine::CommandResponseTransaction timeout(
            3, 30, timeoutJournal.sequence(), 100, {}, timeoutOptions);
        QCOMPARE(timeout.evaluate(timeoutJournal, 149).reason,
                 GrayEngine::ResponseReason::Pending);
        QCOMPARE(timeout.evaluate(timeoutJournal, 150).reason,
                 GrayEngine::ResponseReason::Timeout);
        QVERIFY(timeout.result().error.contains(QStringLiteral("command dispatch")));
    }

    void failsExplicitlyWhenRequiredJournalEventsWereEvicted() {
        GrayEngine::ResponseJournal passiveJournal(2);
        GrayEngine::ResponseTransaction passive(
            passiveJournal.sequence(), {{QStringLiteral("target"), {}}});
        passive.activate(0);
        passiveJournal.appendText(QString(), QStringLiteral("one"), true, 1);
        passiveJournal.appendText(QString(), QStringLiteral("target"), true, 2);
        passiveJournal.appendText(QString(), QStringLiteral("three"), true, 3);
        const auto passiveResult = passive.evaluate(passiveJournal, 3);
        QCOMPARE(passiveResult.reason, GrayEngine::ResponseReason::DataLoss);
        QVERIFY(passiveResult.diagnosticsTruncated);
        QVERIFY(passiveResult.error.contains(QStringLiteral("evicted")));

        GrayEngine::ResponseJournal commandJournal(2);
        GrayEngine::CommandResponseTransaction command(
            1, 77, commandJournal.sequence(), 0, {{QStringLiteral("target"), {}}});
        commandJournal.appendCommandDispatched(77, QStringLiteral("look"), 0, 1);
        commandJournal.appendText(QString(), QStringLiteral("target"), true, 2);
        commandJournal.appendText(QString(), QStringLiteral("three"), true, 3);
        const auto commandResult = command.evaluate(commandJournal, 3);
        QCOMPARE(commandResult.reason, GrayEngine::ResponseReason::DataLoss);
        QCOMPARE(commandResult.dispatchSequence, qint64(0));
        QVERIFY(commandResult.error.contains(QStringLiteral("dispatch")));

        GrayEngine::ResponseJournal safeGapJournal(2);
        GrayEngine::CommandResponseTransaction safeGap(
            2, 88, safeGapJournal.sequence(), 0, {{QStringLiteral("target"), {}}});
        safeGapJournal.appendText(QString(), QStringLiteral("irrelevant before dispatch"), true, 1);
        safeGapJournal.appendCommandDispatched(88, QStringLiteral("look"), 0, 2);
        safeGapJournal.appendText(QString(), QStringLiteral("target"), true, 3);
        QCOMPARE(safeGap.evaluate(safeGapJournal, 3).reason,
                 GrayEngine::ResponseReason::Match);
    }

    void reportsInvalidPatternsWithoutConsumingEvents() {
        GrayEngine::ResponseJournal journal;
        GrayEngine::ResponseTransaction transaction(
            journal.sequence(), {{QStringLiteral("("), {}}});
        QCOMPARE(transaction.result().reason, GrayEngine::ResponseReason::InvalidPattern);
        QVERIFY(transaction.result().error.contains(QStringLiteral("invalid regular expression")));
    }

    void allowsZeroLengthDirectMatchesWithoutAProgressLoop() {
        GrayEngine::NativeMatcher matcher;
        const auto result = matcher.match(QStringLiteral("(?=ready)"), QStringLiteral("ready"));
        QVERIFY(result.valid);
        QVERIFY(result.matched);
        QCOMPARE(result.length, 0);
    }
};

QTEST_MAIN(EngineResponseTest)
#include "tst_engine_response.moc"
