#include <QtTest>

#include "../engine/responsejournal.h"

class EngineResponseHistoryTest : public QObject {
    Q_OBJECT

private slots:
    void retainedTextBytesTracksStoredStringsAndEviction() {
        GrayEngine::ResponseJournal journal(4);
        QCOMPARE(journal.retainedTextBytes(), qint64(0));
        journal.appendText(QStringLiteral("abcd"), QStringLiteral("abcd"),
                           true, 1);
        // Two 4-unit UTF-16 strings = 16 bytes.
        QCOMPARE(journal.retainedTextBytes(), qint64(16));
        for (int index = 0; index < 10; ++index) {
            journal.appendText(QStringLiteral("abcd"),
                               QStringLiteral("abcd"), true, 2 + index);
        }
        // The event cap bounds retention: never more than 4 events'
        // worth of bytes, however many were appended.
        QCOMPARE(journal.size(), 4);
        QCOMPARE(journal.retainedTextBytes(), qint64(4 * 16));
    }

    void reconstructsNormalizedNonemptyLinesAcrossChunks() {
        GrayEngine::ResponseJournal journal(16);
        journal.appendText(QString(), QStringLiteral("Alpha "), false, 1);
        journal.appendText(QString(), QStringLiteral("Beta\n\nGamma"), true, 2);

        const auto result = journal.queryTextHistory({});
        QCOMPARE(result.reason, GrayEngine::ResponseHistoryReason::Complete);
        QCOMPARE(result.lines, QStringList({QStringLiteral("Alpha Beta"),
                                            QStringLiteral("Gamma")}));
        QCOMPARE(result.availableLineCount, 2);
        QCOMPARE(result.scannedLineCount, 2);
        QCOMPARE(result.startSequence, qint64(1));
        QCOMPARE(result.endSequence, qint64(2));
        QVERIFY(!result.retentionTruncated);
    }

    void limitsNewestLinesBeforeApplyingOrderedFilters() {
        GrayEngine::ResponseJournal journal(16);
        journal.appendText(QString(), QStringLiteral("OLD MATCH"), true, 1);
        journal.appendText(QString(), QStringLiteral("middle"), true, 2);
        journal.appendText(QString(), QStringLiteral("new match"), true, 3);

        GrayEngine::NativeRegexOptions regex;
        regex.caseInsensitive = true;
        GrayEngine::ResponseHistoryOptions options;
        options.maximumLines = 2;
        options.patterns = {{QStringLiteral("match"), regex}};
        const auto result = journal.queryTextHistory(options);

        QCOMPARE(result.reason, GrayEngine::ResponseHistoryReason::Complete);
        QCOMPARE(result.lines, QStringList({QStringLiteral("new match")}));
        QCOMPARE(result.availableLineCount, 3);
        QCOMPARE(result.scannedLineCount, 2);
        QCOMPARE(result.startSequence, qint64(2));
        QCOMPARE(result.endSequence, qint64(3));
        QVERIFY(!result.retentionTruncated);
    }

    void reportsOnlyRetentionLossThatAffectsTheRequestedWindow() {
        GrayEngine::ResponseJournal journal(3);
        for (int index = 1; index <= 5; ++index) {
            journal.appendText(QString(), QStringLiteral("line %1").arg(index), true, index);
        }

        GrayEngine::ResponseHistoryOptions recent;
        recent.maximumLines = 2;
        const auto complete = journal.queryTextHistory(recent);
        QCOMPARE(complete.reason, GrayEngine::ResponseHistoryReason::Complete);
        QCOMPARE(complete.lines, QStringList({QStringLiteral("line 4"),
                                              QStringLiteral("line 5")}));
        QVERIFY(!complete.retentionTruncated);

        GrayEngine::ResponseHistoryOptions wider;
        wider.maximumLines = 4;
        const auto truncated = journal.queryTextHistory(wider);
        QCOMPARE(truncated.reason, GrayEngine::ResponseHistoryReason::DataLoss);
        QCOMPARE(truncated.lines, QStringList({QStringLiteral("line 3"),
                                               QStringLiteral("line 4"),
                                               QStringLiteral("line 5")}));
        QVERIFY(truncated.retentionTruncated);
        QCOMPARE(truncated.discardedTextThroughSequence, qint64(2));
    }

    void defaultRetentionCoversTheMeasuredFourHundredLineCorpusWindow() {
        GrayEngine::ResponseJournal journal;
        for (int index = 1; index <= 400; ++index) {
            journal.appendText(QString(), QStringLiteral("line %1").arg(index), true, index);
            journal.appendPrompt(index);
        }

        GrayEngine::ResponseHistoryOptions options;
        options.maximumLines = 400;
        const auto result = journal.queryTextHistory(options);
        QCOMPARE(result.reason, GrayEngine::ResponseHistoryReason::Complete);
        QCOMPARE(result.lines.size(), 400);
        QCOMPARE(result.lines.first(), QStringLiteral("line 1"));
        QCOMPARE(result.lines.last(), QStringLiteral("line 400"));
        QVERIFY(!result.retentionTruncated);
    }

    void dropsAnEvictedPartialLineInsteadOfInventingHistory() {
        GrayEngine::ResponseJournal journal(4);
        journal.appendText(QString(), QStringLiteral("lost prefix "), false, 1);
        journal.appendText(QString(), QStringLiteral("orphan tail"), true, 2);
        journal.appendText(QString(), QStringLiteral("whole line 1"), true, 3);
        journal.appendText(QString(), QStringLiteral("whole line 2"), true, 4);
        journal.appendText(QString(), QStringLiteral("whole line 3"), true, 5);

        const auto result = journal.queryTextHistory({});
        QCOMPARE(result.reason, GrayEngine::ResponseHistoryReason::DataLoss);
        QCOMPARE(result.lines, QStringList({QStringLiteral("whole line 1"),
                                            QStringLiteral("whole line 2"),
                                            QStringLiteral("whole line 3")}));
        QVERIFY(result.retentionTruncated);

        GrayEngine::ResponseHistoryOptions recent;
        recent.maximumLines = 2;
        const auto complete = journal.queryTextHistory(recent);
        QCOMPARE(complete.reason, GrayEngine::ResponseHistoryReason::Complete);
        QCOMPARE(complete.lines, QStringList({QStringLiteral("whole line 2"),
                                              QStringLiteral("whole line 3")}));
        QVERIFY(!complete.retentionTruncated);
    }

    void distinguishesInvalidPatternsFromRuntimeRegexLimits() {
        GrayEngine::ResponseJournal journal(16);
        journal.appendText(QString(), QStringLiteral("match me"), true, 1);
        journal.appendText(QString(), QString(256, QLatin1Char('a')) + QLatin1Char('!'),
                           true, 2);

        GrayEngine::ResponseHistoryOptions invalid;
        invalid.patterns = {{QStringLiteral("("), {}}};
        const auto invalidResult = journal.queryTextHistory(invalid);
        QCOMPARE(invalidResult.reason, GrayEngine::ResponseHistoryReason::InvalidPattern);
        QCOMPARE(invalidResult.patternIndex, 0);

        GrayEngine::ResponseHistoryOptions limited;
        limited.patterns = {{QStringLiteral("^(?:match me|(a+)+)$"), {}}};
        const auto limitedResult = journal.queryTextHistory(limited);
        QCOMPARE(limitedResult.reason, GrayEngine::ResponseHistoryReason::RegexError);
        QCOMPARE(limitedResult.regexFailure,
                 GrayEngine::NativeMatchFailure::MatchLimit);
        QVERIFY(limitedResult.lines.isEmpty());
    }

    void rejectsRequestsOutsideTheExplicitBounds() {
        GrayEngine::ResponseJournal journal(16);
        GrayEngine::ResponseHistoryOptions tooManyLines;
        tooManyLines.maximumLines = 1025;
        QCOMPARE(journal.queryTextHistory(tooManyLines).reason,
                 GrayEngine::ResponseHistoryReason::InvalidRequest);

        GrayEngine::ResponseHistoryOptions tooManyPatterns;
        for (int index = 0; index < 65; ++index) {
            tooManyPatterns.patterns.append({QString::number(index), {}});
        }
        QCOMPARE(journal.queryTextHistory(tooManyPatterns).reason,
                 GrayEngine::ResponseHistoryReason::InvalidRequest);
    }
};

QTEST_APPLESS_MAIN(EngineResponseHistoryTest)

#include "tst_engine_response_history.moc"
