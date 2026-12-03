#include <QtTest/QtTest>

#include "crossingprocedures.h"

using GrayEngine::CrossingFare;
using GrayEngine::CrossingProcedure;
using GrayEngine::CrossingProcedureCatalog;
using GrayEngine::CrossingProcedureRunner;
using GrayEngine::CrossingRunStatus;

// Plain concatenated literals, not raw strings: qmake's moc scanner
// chokes on raw string literals and silently drops the moc rule, which
// links but leaves the test class without a vtable.

namespace {

// The shipped data/travel-crossings.yaml shapes, inlined so the unit
// tests are hermetic. Keep in sync with the data file's procedures.
// Gate texts are the user's live captures (2026-08-13 night, all three
// guarded Shard gates, citizen and non-citizen).
const char kCatalogYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: shard-gate\n"
    "    steps:\n"
    "      - send: \"go gate\"\n"
    "      - expect:\n"
    "          - { kind: prefix, text: \"You pass\", outcome: proceed }\n"
    "          - { kind: fragment, text: \"a wanted criminal\", outcome: unavailable, reason: wanted }\n"
    "          - { kind: fragment, text: \"KNOCK\", outcome: branch, branch: knock }\n"
    "          - { kind: fragment, text: \"errant shadow\", outcome: proceed }\n"
    "      - arrive: {}\n"
    "    branches:\n"
    "      knock:\n"
    "        steps:\n"
    "          - send: \"unhide\"\n"
    "          - send: \"knock gate\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"Sorry, you're not a citizen\", outcome: unavailable, reason: citizenship }\n"
    "              - { kind: fragment, text: \"opens the door just enough to let you slip through\", outcome: proceed }\n"
    "            on_room_change: proceed\n"
    "          - arrive: { timeout_ms: 30000 }\n"
    "  - name: shard-thief-guild\n"
    "    steps:\n"
    "      - send: \"knock\"\n"
    "      - expect:\n"
    "          - { kind: prefix, text: \"A moment later, a slit opens in the door at eye level\", outcome: branch, branch: password }\n"
    "          - { kind: prefix, text: \"You wait, but nothing happens\", outcome: proceed }\n"
    "      - send: \"go door\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"From behind the doorway you hear a faint chuckle\", outcome: branch, branch: second_password }\n"
    "        on_room_change: proceed\n"
    "      - arrive: { timeout_ms: 15000 }\n"
    "    branches:\n"
    "      password:\n"
    "        steps:\n"
    "          - send: \"say ${shard_thief_password}\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"You lean towards the doorway\", outcome: proceed }\n"
    "              - { kind: prefix, text: \"You say\", outcome: unavailable, reason: password }\n"
    "          - send: \"go door\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"From behind the doorway you hear a faint chuckle\", outcome: branch, branch: second_password }\n"
    "            on_room_change: proceed\n"
    "          - arrive: { timeout_ms: 15000 }\n"
    "      second_password:\n"
    "        steps:\n"
    "          - send: \"say ${shard_thief_password}\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"You lean towards the doorway\", outcome: proceed }\n"
    "              - { kind: prefix, text: \"You say\", outcome: unavailable, reason: password }\n"
    "          - send: \"go door\"\n"
    "          - arrive: { timeout_ms: 15000 }\n"
    "  - name: faldesu-ferry\n"
    "    maximum_restarts: 5\n"
    "    steps:\n"
    "      - send: \"go ferry\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"climb aboard\", outcome: branch, branch: ride }\n"
    "          - { kind: exact, text: \"Come back when you can afford the fare\", outcome: unavailable, reason: fare }\n"
    "          - { kind: fragment, text: \"stuck here until the next one arrives\", outcome: branch, branch: await }\n"
    "    branches:\n"
    "      await:\n"
    "        steps:\n"
    "          - wait_for:\n"
    "              any:\n"
    "                - { kind: fragment, text: \"pulls into the dock\" }\n"
    "              timeout_ms: 300000\n"
    "          - restart: true\n"
    "      ride:\n"
    "        steps:\n"
    "          - wait_for:\n"
    "              any:\n"
    "                - { kind: fragment, text: \"reaches the dock and its crew ties the ferry off\" }\n"
    "              timeout_ms: 300000\n"
    "          - arrive: { timeout_ms: 15000, fresh: true, auto_disembark: true, manual_exit: \"go dock\" }\n"
    "  - name: gondola-south\n"
    "    maximum_restarts: 5\n"
    "    steps:\n"
    "      - send: \"go gondola\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"There is no wooden gondola here\", outcome: branch, branch: await }\n"
    "        on_room_change: proceed\n"
    "      - send: \"south\"\n"
    "      - wait_for:\n"
    "          any:\n"
    "            - { kind: fragment, text: \"the gondola comes to a stop at its destination\" }\n"
    "          timeout_ms: 300000\n"
    "      - send: \"out\"\n"
    "      - arrive: { timeout_ms: 15000, fresh: true }\n"
    "    branches:\n"
    "      await:\n"
    "        steps:\n"
    "          - wait_for:\n"
    "              any:\n"
    "                - { kind: fragment, text: \"the door silently swings open\" }\n"
    "              timeout_ms: 300000\n"
    "          - restart: true\n"
    // kilam-entry's shape: enter (a room change consumed by the first
    // expect), then more sends, then an arrive that must wait for ITS OWN
    // room change (Matza 2026-09-22).
    "  - name: shop-ritual\n"
    "    steps:\n"
    "      - send: \"go shop\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"A bell jingles\", outcome: proceed }\n"
    "        on_room_change: proceed\n"
    "      - send: \"ask keeper\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"winks\", outcome: proceed }\n"
    "      - send: \"offer 1\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"thrown out\", outcome: proceed }\n"
    "        on_room_change: proceed\n"
    "      - arrive: { timeout_ms: 30000 }\n";

// A compact ice-road shape: the skates ritual with ${footwear}
// substitution, a wear expect that branches fast/careful (with the
// timeout falling to careful), and a traverse with the careful ritual.
const char kIceYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: ice\n"
    "    steps:\n"
    "      - send: \"remove my ${footwear}\"\n"
    "      - send: \"get my skates\"\n"
    "      - send: \"wear my skates\"\n"
    "      - expect:\n"
    "          - { kind: fragment, text: \"You put on\", outcome: branch, branch: fast }\n"
    "          - { kind: fragment, text: \"What were you referring to\", outcome: branch, branch: careful }\n"
    "        on_timeout: { outcome: branch, branch: careful }\n"
    "    branches:\n"
    "      fast:\n"
    "        steps:\n"
    "          - traverse:\n"
    "              moves: [north, east, north]\n"
    "              move_delay_ms: 100\n"
    "              move_timeout_ms: 5000\n"
    "              careful_move_delay_ms: 300\n"
    "              careful_commands: [\"collect rock\", \"kick pile\"]\n"
    "              careful_triggers:\n"
    "                - { kind: prefix, text: \"You had better slow down!\" }\n"
    "          - send: \"remove my skates\"\n"
    "          - arrive: { timeout_ms: 5000 }\n"
    "      careful:\n"
    "        steps:\n"
    "          - traverse:\n"
    "              moves: [north, east, north]\n"
    "              start_careful: true\n"
    "              move_timeout_ms: 5000\n"
    "              careful_move_delay_ms: 300\n"
    "              careful_commands: [\"collect rock\", \"kick pile\"]\n"
    "          - arrive: { timeout_ms: 5000 }\n";

const char kUnknownOutcomeYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: broken\n"
    "    steps:\n"
    "      - send: \"go gate\"\n"
    "      - expect:\n"
    "          - { kind: exact, text: \"x\", outcome: explode }\n";

const char kMissingBranchYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: broken\n"
    "    steps:\n"
    "      - send: \"go gate\"\n"
    "      - expect:\n"
    "          - { kind: exact, text: \"x\", outcome: branch, branch: nowhere }\n";

const char kUnboundedWaitYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: broken\n"
    "    steps:\n"
    "      - wait_for:\n"
    "          any:\n"
    "            - { kind: exact, text: \"x\" }\n";

// A wheel loop (the mausoleum coffin, 2026-10-06): look, and either the
// wanted picture shows or the rope is pulled and the look repeats.
const char kWheelYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: wheel\n"
    "    maximum_jumps: 4\n"
    "    steps:\n"
    "      - goto: look\n"
    "    branches:\n"
    "      look:\n"
    "        steps:\n"
    "          - send: \"look wooden wheel\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"longbow\", outcome: branch, branch: set }\n"
    "              - { kind: fragment, text: \"indicating the image of\", outcome: branch, branch: pull }\n"
    "      pull:\n"
    "        steps:\n"
    "          - send: \"pull rope\"\n"
    "          - expect:\n"
    "              - { kind: fragment, text: \"heave downward\", outcome: proceed }\n"
    "          - goto: look\n"
    "      set:\n"
    "        steps:\n"
    "          - send: \"north\"\n"
    "          - arrive: { timeout_ms: 10000 }\n";

const char kGotoMissingYaml[] =
    "schema_version: 1\n"
    "procedures:\n"
    "  - name: broken\n"
    "    steps:\n"
    "      - goto: nowhere\n";

} // namespace

class EngineCrossingProceduresTest : public QObject {
    Q_OBJECT

private:
    CrossingProcedureCatalog catalog_;

    void dispatchPending(CrossingProcedureRunner& runner,
                         const QString& expected) {
        QCOMPARE(runner.pendingCommand(), expected);
        runner.commandDispatched();
    }

private slots:
    void initTestCase() {
        const auto loaded = catalog_.loadBytes(QByteArray(kCatalogYaml),
                                               QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QCOMPARE(loaded.procedureCount, 5);
        QVERIFY(catalog_.contains(QStringLiteral("shard-gate")));
        QVERIFY(catalog_.contains(QStringLiteral("shard-thief-guild")));
        QVERIFY(catalog_.contains(QStringLiteral("faldesu-ferry")));
        QVERIFY(catalog_.contains(QStringLiteral("gondola-south")));
    }

    // Day case: walk through, confirmed by the room change. Exact live
    // sequence from the user's logs (East gate, Tirax).
    void openGatePassesStraightThrough() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-gate")), {});
        dispatchPending(runner, QStringLiteral("go gate"));
        runner.lineReceived(QStringLiteral(
            "You pass by the sharp gaze of the Sentinel guard who is "
            "guarding the city gate."));
        QVERIFY(runner.active());
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
        QVERIFY(runner.journal().join(QStringLiteral("\n"))
                    .contains(QStringLiteral("sent: go gate")));
    }

    // Closed gate, non-citizen — the user's live North/South/West gate
    // captures: anyone may knock; the Sentinel does the citizenship
    // check and refuses in text.
    void closedGateNonCitizenKnocksAndIsRefused() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-gate")), {});
        dispatchPending(runner, QStringLiteral("go gate"));
        runner.lineReceived(
            QStringLiteral("The gate is closed.  Try KNOCKing instead."));
        QVERIFY(runner.active());
        dispatchPending(runner, QStringLiteral("unhide"));
        dispatchPending(runner, QStringLiteral("knock gate"));
        runner.lineReceived(QStringLiteral(
            "You knock on the small reinforced steel door set into the "
            "city gate, and the Sentinel Esharis sizes you up through a "
            "reinforced metal slit in it."));
        QVERIFY(runner.active());
        runner.lineReceived(QStringLiteral(
            "The Sentinel Esharis eventually frowns.  \"Sorry, you're "
            "not a citizen.  I can't let you through.\""));
        QCOMPARE(runner.status(), CrossingRunStatus::Unavailable);
        QCOMPARE(runner.reason(), QStringLiteral("citizenship"));
        QVERIFY(runner.pendingCommand().isEmpty());
    }

    // Closed gate, citizen — the user's live capture (Jang): admission
    // line, then the room change.
    void closedGateCitizenKnocksAndEnters() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-gate")), {});
        dispatchPending(runner, QStringLiteral("go gate"));
        runner.lineReceived(
            QStringLiteral("The gate is closed.  Try KNOCKing instead."));
        QVERIFY(runner.active());
        dispatchPending(runner, QStringLiteral("unhide"));
        dispatchPending(runner, QStringLiteral("knock gate"));
        runner.lineReceived(QStringLiteral(
            "You knock on the small reinforced steel door set into the "
            "city gate, and the Sentinel Esharis sizes you up through a "
            "reinforced metal slit in it."));
        QVERIFY(runner.active());
        runner.lineReceived(QStringLiteral(
            "After a brief moment, she opens the door just enough to let "
            "you slip through."));
        QVERIFY(runner.active());
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
        const QString journal = runner.journal().join(QStringLiteral("\n"));
        QVERIFY(journal.contains(QStringLiteral("taking the 'knock' path")));
        QVERIFY(journal.contains(QStringLiteral("sent: knock gate")));
        QVERIFY(journal.contains(
            QStringLiteral("opens the door just enough")));
    }

    // Shard Thieves' Guild: bescort.lic enter_thief_guild's exact
    // exchange — knock, slit opens, say the password, go door, a
    // chuckle asks for it again, go door, in.
    void thiefGuildPasswordRitualEnters() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-thief-guild")),
                     {{QStringLiteral("shard_thief_password"),
                       QStringLiteral("swordfish")}});
        dispatchPending(runner, QStringLiteral("knock"));
        runner.lineReceived(QStringLiteral(
            "A moment later, a slit opens in the door at eye level."));
        QVERIFY(runner.active());
        dispatchPending(runner, QStringLiteral("say swordfish"));
        runner.lineReceived(QStringLiteral(
            "You lean towards the doorway and whisper, \"swordfish\"."));
        QVERIFY(runner.active());
        dispatchPending(runner, QStringLiteral("go door"));
        runner.lineReceived(QStringLiteral(
            "From behind the doorway you hear a faint chuckle."));
        QVERIFY(runner.active());
        dispatchPending(runner, QStringLiteral("say swordfish"));
        runner.lineReceived(QStringLiteral(
            "You lean towards the doorway and whisper, \"swordfish\"."));
        dispatchPending(runner, QStringLiteral("go door"));
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
    }

    void thiefGuildWrongPasswordIsRefused() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-thief-guild")),
                     {{QStringLiteral("shard_thief_password"),
                       QStringLiteral("wrong")}});
        dispatchPending(runner, QStringLiteral("knock"));
        runner.lineReceived(QStringLiteral(
            "A moment later, a slit opens in the door at eye level."));
        dispatchPending(runner, QStringLiteral("say wrong"));
        runner.lineReceived(QStringLiteral("You say, \"wrong\"."));
        QCOMPARE(runner.status(), CrossingRunStatus::Unavailable);
        QCOMPARE(runner.reason(), QStringLiteral("password"));
    }

    // The shipped data file must always load: a bad edit there would
    // silently disable EVERY crossing at launch (fail-closed catalog).
    void shippedCatalogLoads() {
        const QString path = QFINDTESTDATA("../../../../data/travel-crossings.yaml");
        if (path.isEmpty())
            QSKIP("project data/travel-crossings.yaml not beside this checkout");
        CrossingProcedureCatalog shipped;
        const auto loaded = shipped.loadFile(path);
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        QVERIFY(shipped.contains(QStringLiteral("shard-thief-guild")));
        QVERIFY(shipped.contains(QStringLiteral("shard-gate")));
        QVERIFY(shipped.contains(QStringLiteral("zaulfung-maze-in")));
        QVERIFY(shipped.contains(QStringLiteral("zaulfung-maze-out")));
        // The Segoltha ferry fare (user 2026-09-16): 35 kronars each way,
        // settled for the round trip by exchanging 1 silver Dokoras.
        QVERIFY(shipped.contains(QStringLiteral("segoltha-ferry")));
        const CrossingFare fare = shipped.procedure(QStringLiteral("segoltha-ferry")).fare;
        QVERIFY(fare.present());
        QCOMPARE(fare.currency, QStringLiteral("kronars"));
        QCOMPARE(fare.copper, 35);
        QVERIFY(fare.roundTrip);
        QCOMPARE(fare.exchangeSpend, QStringLiteral("1 silver dok"));
        QCOMPARE(fare.exchangeMinimumCopper, 100);
        QCOMPARE(fare.exchangeWithdraw, QStringLiteral("1 silver dok"));
        QVERIFY(!shipped.procedure(QStringLiteral("shard-gate")).fare.present());
    }

    // Zaulfung's swamp maze (2026-10-02): bescort's wander - untried exits
    // first, back through known rooms when a branch dead-ends, done when
    // the landmark shows among the objects; a refused move forgets the
    // map and looks again.
    void wanderWalksTheMazeUntilTheLandmarkShows() {
        CrossingProcedureCatalog maze;
        const char* yaml =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: maze\n"
            "    steps:\n"
            "      - send: \"go path\"\n"
            "      - wander:\n"
            "          until:\n"
            "            - { kind: fragment, text: \"sickly tree that looms\" }\n"
            "          reset:\n"
            "            - { kind: exact, text: \"You can't go there.\" }\n"
            "      - send: \"climb tree\"\n"
            "      - arrive: {}\n";
        const auto loaded = maze.loadBytes(QByteArray(yaml), QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));

        CrossingProcedureRunner runner;
        runner.begin(maze.procedure(QStringLiteral("maze")), {});
        dispatchPending(runner, QStringLiteral("go path"));
        QVERIFY(runner.pendingCommand().isEmpty());  // first room owed
        runner.lineReceived(QStringLiteral("[Zaulfung, Swamp]"));
        runner.lineReceived(QStringLiteral("Mud squelches underfoot."));
        runner.lineReceived(QStringLiteral("Obvious paths: north, east."));
        dispatchPending(runner, QStringLiteral("east"));
        runner.lineReceived(QStringLiteral(
            "Reeds choke the water.  You also see some broken reeds."));
        runner.lineReceived(QStringLiteral("Obvious paths: west."));
        dispatchPending(runner, QStringLiteral("west"));   // dead end
        runner.lineReceived(QStringLiteral("Obvious paths: north, east."));
        dispatchPending(runner, QStringLiteral("north"));  // the untried way
        runner.lineReceived(QStringLiteral(
            "Fog hangs low.  You also see a sickly tree that looms far "
            "above the swamp."));
        runner.lineReceived(QStringLiteral("Obvious paths: south."));
        dispatchPending(runner, QStringLiteral("climb tree"));
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);

        CrossingProcedureRunner shifted;
        shifted.begin(maze.procedure(QStringLiteral("maze")), {});
        dispatchPending(shifted, QStringLiteral("go path"));
        shifted.lineReceived(QStringLiteral("Obvious paths: north."));
        dispatchPending(shifted, QStringLiteral("north"));
        shifted.lineReceived(QStringLiteral("You can't go there."));
        dispatchPending(shifted, QStringLiteral("look"));
        shifted.lineReceived(QStringLiteral("Obvious paths: southwest."));
        dispatchPending(shifted, QStringLiteral("southwest"));
        shifted.advanceTime(CrossingProcedureRunner::defaultWanderMoveTimeoutMs());
        QCOMPARE(shifted.status(), CrossingRunStatus::TimedOut);
    }

    // A fare is optional data on a procedure; a malformed one refuses the
    // whole catalog rather than shipping a toll travel cannot settle.
    void fareIsParsedAndValidated() {
        CrossingProcedureCatalog priced;
        const char* yaml =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: toll-bridge\n"
            "    fare: { currency: Kronars, copper: 12, round_trip: false }\n"
            "    steps:\n"
            "      - send: \"go bridge\"\n"
            "      - arrive: {}\n";
        auto loaded = priced.loadBytes(QByteArray(yaml), QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        const CrossingFare fare = priced.procedure(QStringLiteral("toll-bridge")).fare;
        QVERIFY(fare.present());
        QCOMPARE(fare.currency, QStringLiteral("kronars"));
        QCOMPARE(fare.copper, 12);
        QVERIFY(!fare.roundTrip);
        QVERIFY(fare.exchangeSpend.isEmpty());

        CrossingProcedureCatalog broken;
        const char* noCurrency =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: toll-bridge\n"
            "    fare: { copper: 12 }\n"
            "    steps:\n"
            "      - send: \"go bridge\"\n"
            "      - arrive: {}\n";
        loaded = broken.loadBytes(QByteArray(noCurrency), QStringLiteral("inline"));
        QVERIFY(!loaded.ok);
        QVERIFY2(loaded.diagnostic.contains(QStringLiteral("fare")), qPrintable(loaded.diagnostic));

        CrossingProcedureCatalog noSpend;
        const char* badExchange =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: toll-bridge\n"
            "    fare: { currency: kronars, copper: 12, exchange: { minimum_copper: 100 } }\n"
            "    steps:\n"
            "      - send: \"go bridge\"\n"
            "      - arrive: {}\n";
        loaded = noSpend.loadBytes(QByteArray(badExchange), QStringLiteral("inline"));
        QVERIFY(!loaded.ok);
        QVERIFY2(loaded.diagnostic.contains(QStringLiteral("exchange")), qPrintable(loaded.diagnostic));
    }

    void wantedCriminalIsRefused() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-gate")), {});
        dispatchPending(runner, QStringLiteral("go gate"));
        runner.lineReceived(QStringLiteral(
            "The guard blocks your path.  \"We don't open for a wanted "
            "criminal.\""));
        QCOMPARE(runner.status(), CrossingRunStatus::Unavailable);
        QCOMPARE(runner.reason(), QStringLiteral("wanted"));
    }

    void unrecognizedReplyTimesOutInsteadOfHanging() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-gate")), {});
        dispatchPending(runner, QStringLiteral("go gate"));
        runner.lineReceived(QStringLiteral("Some brand new game message."));
        QVERIFY(runner.active());
        runner.advanceTime(CrossingProcedureRunner::defaultExpectAllowanceMs());
        QCOMPARE(runner.status(), CrossingRunStatus::TimedOut);
    }

    // The full ferry story: missed it, waited for the docking
    // announcement, boarded, rode, and used the manual exit when no
    // automatic disembark happened.
    void ferryWaitsBoardsRidesAndDisembarks() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("faldesu-ferry")), {});
        dispatchPending(runner, QStringLiteral("go ferry"));
        runner.lineReceived(QStringLiteral(
            "The ferry isn't docked, so you're stuck here until the next "
            "one arrives."));
        QVERIFY(runner.active());
        runner.advanceTime(100000);
        QVERIFY2(runner.active(), "waiting must survive a quiet stretch");
        runner.lineReceived(QStringLiteral(
            "The ferry \"Her Opulence\" pulls into the dock."));
        dispatchPending(runner, QStringLiteral("go ferry"));
        runner.lineReceived(QStringLiteral(
            "You hand him your lirums and climb aboard."));
        QVERIFY(runner.active());
        // Boarding is itself a room change (pier -> deck). Without
        // `fresh` on the arrive step this stale change satisfied the
        // arrival the moment the docking line came in, "go dock" was
        // never sent and the rider stayed aboard (Draegoth, Segoltha,
        // 2026-09-12).
        runner.roomChanged();
        QVERIFY(runner.active());
        runner.lineReceived(QStringLiteral(
            "The ferry \"Her Opulence\" reaches the dock and its crew "
            "ties the ferry off."));
        QVERIFY2(runner.active(),
                 "the boarding room change must not count as arrival");
        QVERIFY(runner.pendingCommand().isEmpty());
        runner.advanceTime(15000);
        dispatchPending(runner, QStringLiteral("go dock"));
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
        const QString journal = runner.journal().join(QStringLiteral("\n"));
        QVERIFY(journal.contains(QStringLiteral("starting over")));
        QVERIFY(journal.contains(
            QStringLiteral("no automatic arrival; using the manual exit")));
    }

    void ferryAutoDisembarkSkipsTheManualExit() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("faldesu-ferry")), {});
        dispatchPending(runner, QStringLiteral("go ferry"));
        runner.lineReceived(
            QStringLiteral("You hand him your lirums and climb aboard."));
        runner.roomChanged();  // boarding: pier -> deck
        runner.lineReceived(QStringLiteral(
            "The ferry \"Her Opulence\" reaches the dock and its crew "
            "ties the ferry off."));
        QVERIFY(runner.active());
        runner.roomChanged();  // the ride's own move: deck -> dock
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
    }

    // Gondola: the in-cab move ("south") changes rooms, then the ride is
    // awaited by text, then "out" is the arrival move. The cab move's
    // pending change satisfied the arrive the instant "out" was sent, so
    // the crossing "completed" inside the cab (live 2026-09-12). `fresh`
    // makes the arrive wait for the exit's own room change.
    void gondolaArrivesOnTheExitNotTheCabMove() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("gondola-south")), {});
        dispatchPending(runner, QStringLiteral("go gondola"));
        runner.roomChanged();  // platform -> cab north (expect proceeds)
        dispatchPending(runner, QStringLiteral("south"));
        runner.roomChanged();  // cab north -> cab south
        QVERIFY(runner.active());
        runner.lineReceived(QStringLiteral(
            "With a soft bump, the gondola comes to a stop at its destination."));
        dispatchPending(runner, QStringLiteral("out"));
        QVERIFY2(runner.active(),
                 "the cab move's room change must not count as arrival");
        QCOMPARE(runner.status(), CrossingRunStatus::InProgress);
        runner.roomChanged();  // cab south -> far platform
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
    }

    void fareRefusalIsReportedNotSolved() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("faldesu-ferry")), {});
        dispatchPending(runner, QStringLiteral("go ferry"));
        runner.lineReceived(
            QStringLiteral("Come back when you can afford the fare"));
        QCOMPARE(runner.status(), CrossingRunStatus::Unavailable);
        QCOMPARE(runner.reason(), QStringLiteral("fare"));
    }

    void endlessMissedFerriesGiveUpAtTheRestartBound() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("faldesu-ferry")), {});
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (!runner.active())
                break;
            dispatchPending(runner, QStringLiteral("go ferry"));
            runner.lineReceived(QStringLiteral(
                "The ferry isn't docked, so you're stuck here until the "
                "next one arrives."));
            if (!runner.active())
                break;
            runner.lineReceived(QStringLiteral(
                "The ferry \"Her Opulence\" pulls into the dock."));
        }
        QCOMPARE(runner.status(), CrossingRunStatus::Failed);
        QVERIFY(runner.reason().contains(QStringLiteral("gave up")));
    }

    CrossingProcedure iceProcedure() {
        CrossingProcedureCatalog ice;
        const auto loaded =
            ice.loadBytes(QByteArray(kIceYaml), QStringLiteral("inline"));
        if (!loaded.ok)
            qFatal("ice yaml rejected: %s", qPrintable(loaded.diagnostic));
        return ice.procedure(QStringLiteral("ice"));
    }

    // Skates on: substituted footwear removal, then the passage walks
    // one move at a time, each confirmed only by a room change, and the
    // final room change stays pending as the arrive evidence.
    void traverseCrossesFastWithSkates() {
        CrossingProcedureRunner runner;
        runner.begin(iceProcedure(),
                     {{QStringLiteral("footwear"), QStringLiteral("boots")}});
        dispatchPending(runner, QStringLiteral("remove my boots"));
        dispatchPending(runner, QStringLiteral("get my skates"));
        dispatchPending(runner, QStringLiteral("wear my skates"));
        runner.lineReceived(QStringLiteral("You put on some ice skates."));
        dispatchPending(runner, QStringLiteral("north"));
        QCOMPARE(runner.pendingCommand(), QString());  // room change owed
        runner.roomChanged();
        QCOMPARE(runner.pendingCommand(), QString());  // pacing pause
        runner.advanceTime(100);
        dispatchPending(runner, QStringLiteral("east"));
        runner.roomChanged();
        runner.advanceTime(100);
        dispatchPending(runner, QStringLiteral("north"));
        runner.roomChanged();
        dispatchPending(runner, QStringLiteral("remove my skates"));
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
        const QString journal = runner.journal().join(QStringLiteral("\n"));
        QVERIFY(journal.contains(QStringLiteral("passage complete")));
        QVERIFY(journal.contains(QStringLiteral("(fast)")));
    }

    // No footwear configured: the ${footwear} step is skipped, never
    // sent broken.
    void substitutionSkipsStepsWithoutTheFact() {
        CrossingProcedureRunner runner;
        runner.begin(iceProcedure(), {});
        QCOMPARE(runner.pendingCommand(), QStringLiteral("get my skates"));
        QVERIFY(runner.journal().join(QStringLiteral("\n"))
                    .contains(QStringLiteral("no footwear configured")));
    }

    // A slow-down warning mid-passage degrades the REST of the crossing
    // permanently: the ritual commands appear between moves.
    void warningDegradesTraverseToCareful() {
        CrossingProcedureRunner runner;
        runner.begin(iceProcedure(),
                     {{QStringLiteral("footwear"), QStringLiteral("boots")}});
        dispatchPending(runner, QStringLiteral("remove my boots"));
        dispatchPending(runner, QStringLiteral("get my skates"));
        dispatchPending(runner, QStringLiteral("wear my skates"));
        runner.lineReceived(QStringLiteral("You put on some ice skates."));
        dispatchPending(runner, QStringLiteral("north"));
        runner.lineReceived(QStringLiteral(
            "You had better slow down!  The ice is slick."));
        runner.roomChanged();
        dispatchPending(runner, QStringLiteral("collect rock"));
        dispatchPending(runner, QStringLiteral("kick pile"));
        QCOMPARE(runner.pendingCommand(), QString());  // careful pause
        runner.advanceTime(300);
        dispatchPending(runner, QStringLiteral("east"));
        runner.roomChanged();
        dispatchPending(runner, QStringLiteral("collect rock"));
        dispatchPending(runner, QStringLiteral("kick pile"));
        runner.advanceTime(300);
        dispatchPending(runner, QStringLiteral("north"));
        runner.roomChanged();
        dispatchPending(runner, QStringLiteral("remove my skates"));
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
        QVERIFY(runner.journal().join(QStringLiteral("\n"))
                    .contains(QStringLiteral("crawling")));
    }

    // No recognized wear reply: on_timeout takes the careful branch
    // instead of failing the run.
    void wearTimeoutFallsToTheCarefulBranch() {
        CrossingProcedureRunner runner;
        runner.begin(iceProcedure(),
                     {{QStringLiteral("footwear"), QStringLiteral("boots")}});
        dispatchPending(runner, QStringLiteral("remove my boots"));
        dispatchPending(runner, QStringLiteral("get my skates"));
        dispatchPending(runner, QStringLiteral("wear my skates"));
        runner.advanceTime(15000);
        QVERIFY(runner.active());
        const QString journal = runner.journal().join(QStringLiteral("\n"));
        QVERIFY(journal.contains(QStringLiteral("timeout path")));
        QVERIFY(journal.contains(QStringLiteral("careful pace")));
        dispatchPending(runner, QStringLiteral("north"));
        runner.roomChanged();
        dispatchPending(runner, QStringLiteral("collect rock"));
    }

    // kilam-entry (Matza 2026-09-22): the room change INTO the shop was
    // consumed by the first expect; four sends later the final arrive
    // completed on that stale change, before the real push, and the
    // executor judged the shop room "off-route" and benched the crossing.
    // A send makes an earlier room change stale; arrive waits for its own.
    void arriveWaitsForItsOwnRoomChangeAfterLaterSends() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shop-ritual")), {});
        dispatchPending(runner, QStringLiteral("go shop"));
        runner.roomChanged();  // into the shop
        dispatchPending(runner, QStringLiteral("ask keeper"));
        runner.lineReceived(QStringLiteral("The keeper winks."));
        dispatchPending(runner, QStringLiteral("offer 1"));
        runner.lineReceived(QStringLiteral("You are thrown out!"));
        QVERIFY(runner.active());
        QCOMPARE(runner.status(), CrossingRunStatus::InProgress);
        runner.roomChanged();  // the real push into the destination
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
    }

    // The neighbouring shape must keep working: the room change that
    // satisfies an expect right before an arrive still completes it.
    void arriveStillCompletesOnTheChangeItsExpectSaw() {
        CrossingProcedureRunner runner;
        runner.begin(catalog_.procedure(QStringLiteral("shard-thief-guild")), {});
        dispatchPending(runner, QStringLiteral("knock"));
        runner.lineReceived(QStringLiteral("You wait, but nothing happens."));
        dispatchPending(runner, QStringLiteral("go door"));
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);
    }

    // goto loops a branch until the game shows what is wanted, and the
    // procedure's maximum_jumps stops a wheel that never does.
    void gotoLoopsUntilTheWheelShowsThePicture() {
        CrossingProcedureCatalog wheel;
        const auto loaded = wheel.loadBytes(QByteArray(kWheelYaml), QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));
        CrossingProcedureRunner runner;
        runner.begin(wheel.procedure(QStringLiteral("wheel")), {});
        const QString mirror = QStringLiteral(
            "An iron claw points downward, indicating the image of a cracked mirror.");
        for (int turn = 0; turn < 2; ++turn) {
            dispatchPending(runner, QStringLiteral("look wooden wheel"));
            runner.lineReceived(mirror);
            dispatchPending(runner, QStringLiteral("pull rope"));
            runner.lineReceived(QStringLiteral(
                "You grasp onto the woven rope and heave downward with all your might!"));
        }
        dispatchPending(runner, QStringLiteral("look wooden wheel"));
        runner.lineReceived(QStringLiteral(
            "An iron claw points downward, indicating the image of a longbow."));
        dispatchPending(runner, QStringLiteral("north"));
        runner.roomChanged();
        QCOMPARE(runner.status(), CrossingRunStatus::Succeeded);

        // Four jumps allowed: look, pull-look, pull-look, pull-look, then the
        // fifth is one too many.
        CrossingProcedureRunner stuck;
        stuck.begin(wheel.procedure(QStringLiteral("wheel")), {});
        for (int turn = 0; turn < 6 && stuck.active(); ++turn) {
            dispatchPending(stuck, QStringLiteral("look wooden wheel"));
            stuck.lineReceived(mirror);
            if (!stuck.active()) break;
            dispatchPending(stuck, QStringLiteral("pull rope"));
            stuck.lineReceived(QStringLiteral(
                "You grasp onto the woven rope and heave downward with all your might!"));
        }
        QCOMPARE(stuck.status(), CrossingRunStatus::Failed);
        QVERIFY2(stuck.reason().contains(QStringLiteral("going round")), qPrintable(stuck.reason()));

        CrossingProcedureCatalog rejects;
        const auto missing = rejects.loadBytes(QByteArray(kGotoMissingYaml), QStringLiteral("inline"));
        QVERIFY(!missing.ok);
        QVERIFY(missing.diagnostic.contains(QStringLiteral("unknown branch")));

        // The shipped coffin crossing: every animal branch loops both wheels.
        const QString path = QFINDTESTDATA("../../../../data/travel-crossings.yaml");
        if (path.isEmpty()) QSKIP("project data/travel-crossings.yaml not beside this checkout");
        CrossingProcedureCatalog shipped;
        QVERIFY(shipped.loadFile(path).ok);
        QVERIFY(shipped.contains(QStringLiteral("mausoleum-coffin")));
        QVERIFY(shipped.contains(QStringLiteral("hierophant-armoire")));
        const CrossingProcedure coffin = shipped.procedure(QStringLiteral("mausoleum-coffin"));
        for (const QString& animal : {QStringLiteral("boar"), QStringLiteral("wren")}) {
            QVERIFY(coffin.branches.contains(animal));
            QVERIFY(coffin.branches.contains(animal + QStringLiteral("-dark-pull")));
            QVERIFY(coffin.branches.contains(animal + QStringLiteral("-light-set")));
        }
    }

    void malformedCatalogsAreRejectedWithDiagnostics() {
        CrossingProcedureCatalog rejects;
        const auto unknownOutcome = rejects.loadBytes(
            QByteArray(kUnknownOutcomeYaml), QStringLiteral("inline"));
        QVERIFY(!unknownOutcome.ok);
        QVERIFY(unknownOutcome.diagnostic.contains(
            QStringLiteral("unknown expect outcome")));

        const auto missingBranch = rejects.loadBytes(
            QByteArray(kMissingBranchYaml), QStringLiteral("inline"));
        QVERIFY(!missingBranch.ok);
        QVERIFY(missingBranch.diagnostic.contains(
            QStringLiteral("unknown branch")));

        const auto unboundedWait = rejects.loadBytes(
            QByteArray(kUnboundedWaitYaml), QStringLiteral("inline"));
        QVERIFY(!unboundedWait.ok);
        QVERIFY(unboundedWait.diagnostic.contains(
            QStringLiteral("timeout_ms")));
    }
};

QTEST_APPLESS_MAIN(EngineCrossingProceduresTest)

#include "tst_engine_crossing_procedures.moc"
