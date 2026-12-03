#include <QtTest>

#include "responsejournal.h"

class EngineResponseWatchTest : public QObject {
    Q_OBJECT

private slots:
    void catchesTextThatArrivedWhileTheCallerWasBusy() {
        GrayEngine::ResponseJournal journal(32);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern;
        pattern.pattern = QStringLiteral("^Your (?<item>.+) falls\\.$");

        QVERIFY(watches.add(QStringLiteral("drop"), {pattern}, journal, 1));
        journal.appendText(QString(), QStringLiteral("unrelated"), true, 2);
        journal.appendText(QString(), QStringLiteral("Your steel sword falls."), true, 3);

        bool found = false;
        const auto result = watches.poll(QStringLiteral("drop"), journal, 4, &found);
        QVERIFY(found);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.matchedText, QStringLiteral("Your steel sword falls."));
        QCOMPARE(result.namedCaptures.value(QStringLiteral("item")),
                 QStringLiteral("steel sword"));
    }

    void resetAdvancesOnlyTheSelectedWatch() {
        GrayEngine::ResponseJournal journal(32);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("ready"), {}};
        QVERIFY(watches.add(QStringLiteral("first"), {pattern}, journal, 1));
        QVERIFY(watches.add(QStringLiteral("second"), {pattern}, journal, 1));

        journal.appendText(QString(), QStringLiteral("ready"), true, 2);
        watches.evaluateAll(journal, 3);
        QCOMPARE(watches.poll(QStringLiteral("first"), journal, 3).reason,
                 GrayEngine::ResponseReason::Match);
        QCOMPARE(watches.poll(QStringLiteral("second"), journal, 3).reason,
                 GrayEngine::ResponseReason::Match);

        QVERIFY(watches.reset(QStringLiteral("first"), journal, 4));
        QCOMPARE(watches.poll(QStringLiteral("first"), journal, 4).reason,
                 GrayEngine::ResponseReason::Pending);
        QCOMPARE(watches.poll(QStringLiteral("second"), journal, 4).reason,
                 GrayEngine::ResponseReason::Match);

        journal.appendText(QString(), QStringLiteral("ready again"), true, 5);
        QCOMPARE(watches.poll(QStringLiteral("first"), journal, 6).reason,
                 GrayEngine::ResponseReason::Match);
    }

    void latestMatchReplacesEarlierCaptureUntilReset() {
        GrayEngine::ResponseJournal journal(32);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{
            QStringLiteral("picked up (?<item>.+)"), {}};
        QVERIFY(watches.add(QStringLiteral("pickup"), {pattern}, journal, 1));

        journal.appendText(QString(), QStringLiteral("picked up first item"), true, 2);
        journal.appendText(QString(), QStringLiteral("picked up second item"), true, 3);

        const auto result = watches.poll(QStringLiteral("pickup"), journal, 4);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QCOMPARE(result.namedCaptures.value(QStringLiteral("item")),
                 QStringLiteral("second item"));
    }

    void reportsRetentionLossInsteadOfSilentlyMissingAnEvent() {
        GrayEngine::ResponseJournal journal(2);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("wanted"), {}};
        QVERIFY(watches.add(QStringLiteral("loss"), {pattern}, journal, 1));

        journal.appendText(QString(), QStringLiteral("wanted"), true, 2);
        journal.appendPrompt(3);
        journal.appendText(QString(), QStringLiteral("later"), true, 4);

        const auto result = watches.poll(QStringLiteral("loss"), journal, 5);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::DataLoss);
        QVERIFY(result.diagnosticsTruncated);
    }

    void rejectsInvalidRegistrationsWithoutLeavingAWatch() {
        GrayEngine::ResponseJournal journal(8);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponseTransactionResult error;
        GrayEngine::ResponsePattern invalid{QStringLiteral("("), {}};

        QVERIFY(!watches.add(QStringLiteral("bad"), {invalid}, journal, 1, &error));
        QCOMPARE(error.reason, GrayEngine::ResponseReason::InvalidPattern);
        QVERIFY(!watches.contains(QStringLiteral("bad")));
        QCOMPARE(watches.size(), 0);
    }

    void replacementStartsAtTheCurrentJournalSequence() {
        GrayEngine::ResponseJournal journal(16);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("old"), {}};
        QVERIFY(watches.add(QStringLiteral("named"), {pattern}, journal, 1));
        journal.appendText(QString(), QStringLiteral("old"), true, 2);

        GrayEngine::ResponsePattern replacement{QStringLiteral("new"), {}};
        QVERIFY(watches.add(QStringLiteral("named"), {replacement}, journal, 3));
        QCOMPARE(watches.poll(QStringLiteral("named"), journal, 3).reason,
                 GrayEngine::ResponseReason::Pending);
        journal.appendText(QString(), QStringLiteral("new"), true, 4);
        QCOMPARE(watches.poll(QStringLiteral("named"), journal, 5).reason,
                 GrayEngine::ResponseReason::Match);
    }

    void enforcesPerOwnerCapacityWithoutBlockingReplacement() {
        GrayEngine::ResponseJournal journal(16);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("x"), {}};
        for (int index = 0; index < GrayEngine::ResponseWatchRegistry::MaximumEntries;
             ++index) {
            QVERIFY(watches.add(QStringLiteral("watch-%1").arg(index),
                                {pattern}, journal, index));
        }

        GrayEngine::ResponseTransactionResult error;
        QVERIFY(!watches.add(QStringLiteral("overflow"), {pattern}, journal, 300,
                             &error));
        QVERIFY(error.error.contains(QStringLiteral("at most 256")));
        QVERIFY(!watches.contains(QStringLiteral("overflow")));
        QVERIFY(watches.add(QStringLiteral("watch-0"), {pattern}, journal, 301));
        QCOMPARE(watches.size(), GrayEngine::ResponseWatchRegistry::MaximumEntries);
    }

    void enforcesAggregatePatternCapacityAndReclaimsReplacementCapacity() {
        GrayEngine::ResponseJournal journal(16);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("x"), {}};
        QList<GrayEngine::ResponsePattern> fullRegistration;
        for (int index = 0; index < 64; ++index) fullRegistration.append(pattern);
        for (int index = 0; index <
                GrayEngine::ResponseWatchRegistry::MaximumPatterns / 64; ++index) {
            QVERIFY(watches.add(QStringLiteral("bundle-%1").arg(index),
                                fullRegistration, journal, index));
        }

        GrayEngine::ResponseTransactionResult error;
        QVERIFY(!watches.add(QStringLiteral("overflow"), {pattern}, journal, 20,
                             &error));
        QVERIFY(error.error.contains(QStringLiteral("at most 512 active patterns")));
        QVERIFY(watches.add(QStringLiteral("bundle-0"), {pattern}, journal, 21));

        QList<GrayEngine::ResponsePattern> reclaimed;
        for (int index = 0; index < 63; ++index) reclaimed.append(pattern);
        QVERIFY(watches.add(QStringLiteral("reclaimed"), reclaimed, journal, 22));
    }

    void manualBooleanStateCanBeSeededAndRearmed() {
        GrayEngine::ResponseJournal journal(16);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("ready"), {}};
        QVERIFY(watches.add(QStringLiteral("manual"), {pattern}, journal, 1));

        QVERIFY(watches.set(QStringLiteral("manual"), true, journal));
        const auto seeded = watches.poll(QStringLiteral("manual"), journal, 2);
        QCOMPARE(seeded.reason, GrayEngine::ResponseReason::Set);
        QCOMPARE(seeded.startSequence, journal.sequence());
        QCOMPARE(seeded.endSequence, journal.sequence());

        QVERIFY(watches.set(QStringLiteral("manual"), false, journal));
        QCOMPARE(watches.poll(QStringLiteral("manual"), journal, 3).reason,
                 GrayEngine::ResponseReason::Pending);
        journal.appendText(QString(), QStringLiteral("ready"), true, 4);
        QCOMPARE(watches.poll(QStringLiteral("manual"), journal, 5).reason,
                 GrayEngine::ResponseReason::Match);
    }

    void removalAndOwnerTeardownReleaseAllState() {
        GrayEngine::ResponseJournal journal(8);
        GrayEngine::ResponseWatchRegistry watches;
        GrayEngine::ResponsePattern pattern{QStringLiteral("x"), {}};
        QVERIFY(watches.add(QStringLiteral("one"), {pattern}, journal, 1));
        QVERIFY(watches.add(QStringLiteral("two"), {pattern}, journal, 1));
        QCOMPARE(watches.size(), 2);
        QVERIFY(watches.remove(QStringLiteral("one")));
        QVERIFY(!watches.remove(QStringLiteral("missing")));
        QCOMPARE(watches.size(), 1);
        watches.clear();
        QCOMPARE(watches.size(), 0);
    }
};

QTEST_APPLESS_MAIN(EngineResponseWatchTest)

#include "tst_engine_response_watch.moc"
