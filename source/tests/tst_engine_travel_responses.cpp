#include <QtTest/QtTest>

#include <QFileInfo>

#include "travelresponsecatalog.h"

using namespace GrayEngine;

namespace {

QByteArray minimalCatalog(const QByteArray& mutation = QByteArray()) {
    QByteArray yaml = QByteArrayLiteral(
        "schema_version: 1\n"
        "timings:\n"
        "  ordinary_move_timeout_ms: 10000\n"
        "  ordinary_move_line_budget: 30\n"
        "  command_response_allowance_ms: 15000\n"
        "  ordinary_wait_undershoot_ms: 200\n"
        "  ordinary_wait_minimum_ms: 300\n"
        "  command_wait_undershoot_ms: 500\n"
        "  typeahead_retry_delay_ms: 1000\n"
        "  restart_recalculate_delay_ms: 5000\n"
        "  climb_retry_delay_ms: 1000\n"
        "  drag_retry_delay_ms: 1000\n"
        "  stand_settle_delay_ms: 200\n"
        "  stand_roundtime_settle_delay_ms: 500\n"
        "  first_connection_abandon_failures: 2\n"
        "responses:\n"
        "  - category: hard_failure\n"
        "    recovery: abandon_move\n"
        "    matchers:\n"
        "      - { kind: exact, text: \"You can't go in that direction.\" }\n"
        "      - { kind: prefix, text: \"You can't go there\" }\n"
        "  - category: darkness\n"
        "    recovery: needs_light\n"
        "    matchers:\n"
        "      - { kind: fragment, text: \"pitch dark\" }\n");
    yaml += mutation;
    return yaml;
}

} // namespace

class EngineTravelResponsesTest : public QObject {
    Q_OBJECT

private slots:
    void loadsAndMatchesByKindWithSpecificityOrder() {
        TravelResponseCatalog catalog;
        const TravelResponseLoadResult loaded = catalog.loadBytes(
            minimalCatalog(), QStringLiteral("fixture.yaml"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QCOMPARE(loaded.categoryCount, 2);
        QCOMPARE(loaded.matcherCount, 3);
        QCOMPARE(catalog.timings().ordinaryMoveTimeoutMs, qint64(10000));
        QCOMPARE(catalog.timings().ordinaryMoveLineBudget, 30);
        QCOMPARE(catalog.timings().firstConnectionAbandonFailures, 2);

        const TravelResponseMatch exact = catalog.match(
            QStringLiteral("You can't go in that direction."));
        QVERIFY(exact.matched);
        QCOMPARE(exact.category, TravelResponseCategory::HardFailure);
        QCOMPARE(exact.recovery, TravelResponseRecovery::AbandonMove);

        const TravelResponseMatch prefix = catalog.match(
            QStringLiteral("You can't go there right now."));
        QVERIFY(prefix.matched);
        QCOMPARE(prefix.category, TravelResponseCategory::HardFailure);

        const TravelResponseMatch fragment = catalog.match(
            QStringLiteral("It's pitch dark and you can't see a thing!"));
        QVERIFY(fragment.matched);
        QCOMPARE(fragment.category, TravelResponseCategory::Darkness);
        QCOMPARE(fragment.recovery, TravelResponseRecovery::NeedsLight);

        QVERIFY(!catalog.match(QStringLiteral("You walk north.")).matched);
        QVERIFY(!catalog.match(QString()).matched);
    }

    void exactMatchOutranksBroaderKindsOnTheSameLine() {
        // A line that both an exact matcher and a fragment matcher hit must
        // report the exact entry's category.
        const QByteArray overlapping = QByteArrayLiteral(
        "schema_version: 1\n"
        "timings:\n"
        "  ordinary_move_timeout_ms: 1\n"
        "  ordinary_move_line_budget: 1\n"
        "  command_response_allowance_ms: 1\n"
        "  ordinary_wait_undershoot_ms: 0\n"
        "  ordinary_wait_minimum_ms: 0\n"
        "  command_wait_undershoot_ms: 0\n"
        "  typeahead_retry_delay_ms: 0\n"
        "  restart_recalculate_delay_ms: 0\n"
        "  climb_retry_delay_ms: 0\n"
        "  drag_retry_delay_ms: 0\n"
        "  stand_settle_delay_ms: 0\n"
        "  stand_roundtime_settle_delay_ms: 0\n"
        "  first_connection_abandon_failures: 1\n"
        "responses:\n"
        "  - category: darkness\n"
        "    recovery: needs_light\n"
        "    matchers:\n"
        "      - { kind: fragment, text: \"dark\" }\n"
        "  - category: hard_failure\n"
        "    recovery: abandon_move\n"
        "    matchers:\n"
        "      - { kind: exact, text: \"It is dark here.\" }\n");
        TravelResponseCatalog catalog;
        QVERIFY(catalog.loadBytes(overlapping, QStringLiteral("overlap.yaml")).ok);
        const TravelResponseMatch match = catalog.match(
            QStringLiteral("It is dark here."));
        QVERIFY(match.matched);
        QCOMPARE(match.category, TravelResponseCategory::HardFailure);
    }

    void failsClosedOnUnknownVocabularyAndBadShapes() {
        TravelResponseCatalog catalog;

        QByteArray badCategory = minimalCatalog(QByteArrayLiteral(
            "  - category: teleport_mishap\n"
            "    recovery: retry\n"
            "    matchers:\n"
            "      - { kind: exact, text: \"x\" }\n"));
        TravelResponseLoadResult result = catalog.loadBytes(
            badCategory, QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostic.contains(QStringLiteral("teleport_mishap")));
        QVERIFY(!catalog.isLoaded());

        QByteArray badRecovery = minimalCatalog(QByteArrayLiteral(
            "  - category: engaged\n"
            "    recovery: teleport_away\n"
            "    matchers:\n"
            "      - { kind: exact, text: \"x\" }\n"));
        result = catalog.loadBytes(badRecovery, QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostic.contains(QStringLiteral("recovery")));

        QByteArray badKind = minimalCatalog(QByteArrayLiteral(
            "  - category: engaged\n"
            "    recovery: retreat_retry\n"
            "    matchers:\n"
            "      - { kind: regex, text: \"x.*\" }\n"));
        result = catalog.loadBytes(badKind, QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostic.contains(QStringLiteral("matcher kind")));

        QByteArray duplicate = minimalCatalog(QByteArrayLiteral(
            "  - category: darkness\n"
            "    recovery: needs_light\n"
            "    matchers:\n"
            "      - { kind: exact, text: \"x\" }\n"));
        result = catalog.loadBytes(duplicate, QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostic.contains(QStringLiteral("duplicate")));

        QByteArray emptyMatchers = minimalCatalog(QByteArrayLiteral(
            "  - category: engaged\n"
            "    recovery: retreat_retry\n"
            "    matchers: []\n"));
        result = catalog.loadBytes(emptyMatchers, QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);

        result = catalog.loadBytes(QByteArrayLiteral("schema_version: 2\n"),
                                   QStringLiteral("bad.yaml"));
        QVERIFY(!result.ok);
        QVERIFY(result.diagnostic.contains(QStringLiteral("schema")));

        result = catalog.loadFile(QStringLiteral("missing-file.yaml"));
        QVERIFY(!result.ok);
    }

    void loadsTheRealProjectCatalog() {
        // The shipped catalog is a required project artifact; keep it valid.
        const QString real = QFileInfo(QString::fromUtf8(__FILE__))
            .absoluteDir().filePath(
                QStringLiteral("../../../../data/travel-responses.yaml"));
        QVERIFY2(QFileInfo::exists(real), qPrintable(real));
        TravelResponseCatalog catalog;
        const TravelResponseLoadResult loaded = catalog.loadFile(real);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QVERIFY(loaded.categoryCount >= 20);
        QVERIFY(loaded.matcherCount >= 100);

        // Spot checks across the movement-notes evidence.
        QCOMPARE(catalog.match(QStringLiteral(
            "It's pitch dark and you can't see a thing!")).category,
            TravelResponseCategory::Darkness);
        QCOMPARE(catalog.match(QStringLiteral(
            "You need to retreat out of combat first!")).recovery,
            TravelResponseRecovery::RetreatRetry);
        QCOMPARE(catalog.match(QStringLiteral(
            "You retreat back to pole range.")).category,
            TravelResponseCategory::RetreatProgress);
        QCOMPARE(catalog.match(QStringLiteral(
            "You retreat from combat.")).category,
            TravelResponseCategory::RetreatComplete);
        // Regression (Alaint retreat storm, live 2026-08-28): the broad
        // retreat_progress prefix "You are already" must never shadow the
        // escape phrase — retreat_complete is evaluated first in the file.
        QCOMPARE(catalog.match(QStringLiteral(
            "You are already as far away as you can get!")).category,
            TravelResponseCategory::RetreatComplete);
        QCOMPARE(catalog.match(QStringLiteral(
            "You'll need empty hands to climb that.")).recovery,
            TravelResponseRecovery::EmptyHandsRetry);
        QCOMPARE(catalog.match(QStringLiteral(
            "The heavy oak door appears to be closed.")).recovery,
            TravelResponseRecovery::OpenRetry);
        QCOMPARE(catalog.match(QStringLiteral(
            "You're going to have to climb that.")).recovery,
            TravelResponseRecovery::UseClimb);
        QCOMPARE(catalog.match(QStringLiteral(
            "You are still stunned.")).category,
            TravelResponseCategory::StateWait);
        // The Channel Bank guards rotate (Croflux live 2026-09-25/26):
        // Ivy's "she says" went unrecognized, timed the step out and
        // closed the opening for the login.
        QCOMPARE(catalog.match(QStringLiteral(
            "The guard Saemus steps forward, shaking his head.  \"You "
            "can't go in there,\" he says.  \"Ferdahl's orders.\"")).category,
            TravelResponseCategory::GuardedEntrance);
        QCOMPARE(catalog.match(QStringLiteral(
            "The guard Ivy steps forward, shaking her head.  \"You can't "
            "go in there,\" she says.  \"Ferdahl's orders.\"")).category,
            TravelResponseCategory::GuardedEntrance);
        QVERIFY(!catalog.match(QStringLiteral(
            "Dehaka steps toward a narrow opening and is stopped by "
            "Saemus.")).matched);
    }
};

QTEST_APPLESS_MAIN(EngineTravelResponsesTest)

#include "tst_engine_travel_responses.moc"
