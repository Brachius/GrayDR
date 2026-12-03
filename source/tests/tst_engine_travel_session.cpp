#include <QtTest/QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "crossingprocedures.h"
#include "sessionstate.h"
#include "traveldebug.h"
#include "travelsession.h"

using namespace GrayEngine;

namespace {

// Stand-in for one character's engine thread. The journal is keyed on the
// calling thread, so the lines have to be written from the thread itself;
// run() logs directly and needs no event loop or QApplication.
class JournalWriterThread final : public QThread {
public:
    QStringList messages;

protected:
    void run() override {
        for (const QString& message : messages)
            GrayEngine::TravelDebug::log("session", message);
    }
};

// Scripted stand-in for EngineSession's response-transaction surface: it
// records submissions and lets the test settle each transaction with a
// chosen reason, exactly like the lich-compat fake-native pattern.
class FakeCommandOwner final : public CommandResponseOwner {
public:
    struct Submission {
        qint64 id = 0;
        QString text;
        ResponseTransactionOptions options;
    };

    qint64 submitCommandResponse(QString text, QList<ResponsePattern>,
                                 ResponseTransactionOptions options,
                                 QString* error,
                                 CommandSource) override {
        if (refuseSubmissions) {
            if (error != nullptr)
                *error = QStringLiteral("dispatch refused");
            return 0;
        }
        Submission submission;
        submission.id = ++nextId;
        submission.text = text;
        submission.options = options;
        submissions.append(submission);
        if (holdNewSubmissions)
            undispatched.insert(submission.id);
        return submission.id;
    }

    bool responseTransactionDispatched(qint64 transactionId) override {
        return !undispatched.contains(transactionId);
    }

    qint64 submitCommandResponseIntent(CommandIntent, QList<ResponsePattern>,
                                       ResponseTransactionOptions,
                                       QString*) override {
        return 0;
    }

    bool takeResponseTransactionResult(qint64 transactionId,
                                       ResponseTransactionResult* result) override {
        if (!settled.contains(transactionId))
            return false;
        *result = settled.take(transactionId);
        return true;
    }

    bool cancelResponseTransaction(qint64 transactionId) override {
        cancelled.append(transactionId);
        return true;
    }

    void settle(TravelSession& session, qint64 transactionId,
                ResponseReason reason,
                const QString& error = QString()) {
        ResponseTransactionResult result;
        result.transactionId = transactionId;
        result.reason = reason;
        result.error = error;
        settled.insert(transactionId, result);
        session.onTransactionFinished(transactionId);
    }

    bool refuseSubmissions = false;
    // New submissions stay queued (not yet sent to the game) until the
    // test removes them from `undispatched`.
    bool holdNewSubmissions = false;
    QSet<qint64> undispatched;
    qint64 nextId = 0;
    QList<Submission> submissions;
    QHash<qint64, ResponseTransactionResult> settled;
    QList<qint64> cancelled;
};

TravelAction direction(TravelDirection value) {
    TravelAction action;
    action.kind = TravelActionKind::Direction;
    action.direction = value;
    return action;
}

// Rooms 1-4 in a line plus a tagged pair and an unreachable island.
void buildGraph(TravelGraph* graph) {
    for (qint64 id = 1; id <= 6; ++id) {
        TravelRoom room;
        room.roomId = id;
        if (id == 4)
            room.tags = QStringList{QStringLiteral("bank")};
        if (id == 5 || id == 6)
            room.tags = QStringList{QStringLiteral("gate")};
        QVERIFY(graph->addRoom(room).accepted);
    }
    const auto addEdge = [graph](qint64 from, qint64 to,
                                 TravelDirection heading) {
        TravelEdge edge;
        edge.fromRoomId = from;
        edge.toRoomId = to;
        edge.action = direction(heading);
        edge.cost.ms = 200;
        edge.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph->addEdge(edge).accepted);
    };
    addEdge(1, 2, TravelDirection::North);
    addEdge(2, 3, TravelDirection::East);
    addEdge(3, 4, TravelDirection::Up);
}

// Alaint's Arthelun lava tube edge 56005 -> 56001 (live 2026-09-30):
// "go tube;west;southwest;go tube", every room inside pitch dark.
void buildLavaTube(TravelGraph* graph) {
    for (qint64 id = 1; id <= 2; ++id) {
        TravelRoom room;
        room.roomId = id;
        QVERIFY(graph->addRoom(room).accepted);
    }
    TravelAction tube;
    tube.kind = TravelActionKind::Go;
    tube.text = QStringLiteral("tube");
    TravelEdge edge;
    edge.fromRoomId = 1;
    edge.toRoomId = 2;
    edge.action.kind = TravelActionKind::Compound;
    edge.action.steps = {tube, direction(TravelDirection::West),
                         direction(TravelDirection::Southwest), tube};
    edge.cost.ms = 1000;
    edge.cost.provenance = TravelCostProvenance::Measured;
    QVERIFY(graph->addEdge(edge).accepted);
}

TravelResponseMatch classifyDarkAndRefusal(const QString& line) {
    TravelResponseMatch match;
    if (line.contains(QStringLiteral("pitch dark"))) {
        match.matched = true;
        match.category = TravelResponseCategory::Darkness;
        match.recovery = TravelResponseRecovery::NeedsLight;
        match.matchedText = QStringLiteral("pitch dark");
    } else if (line == QStringLiteral("What were you referring to?")) {
        match.matched = true;
        match.category = TravelResponseCategory::HardFailure;
        match.recovery = TravelResponseRecovery::AbandonMove;
        match.matchedText = line;
    }
    return match;
}

} // namespace

class EngineTravelSessionTest : public QObject {
    Q_OBJECT

private slots:
    // ".automap" (Brachius 2026-10-10): the recorder keeps every command sent
    // between two completed room pushes, counts the darkness answers on
    // the way, and writes one line per move; travel need not be active.
    void automapRecordsMovesCommandsAndDarkSteps() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString path = temporary.filePath(QStringLiteral("map-automap.jsonl"));
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(&classifyDarkAndRefusal);
        session.setCharacterName(QStringLiteral("Tirax"));

        QVERIFY(session.automap(QStringLiteral("status")).contains(QStringLiteral("off")));
        // No file configured: start refuses and records nothing.
        QVERIFY(session.automap(QStringLiteral("start")).contains(QStringLiteral("cannot record")));
        QVERIFY(!session.recording());

        session.setMapAutomapPath(path);
        session.onRoomPushCompleted(QStringLiteral("1"));
        QVERIFY(session.automap(QString()).contains(QStringLiteral("recording from room 1")));
        QVERIFY(session.recording());
        QVERIFY(session.automap(QStringLiteral("start")).contains(QStringLiteral("already")));

        // A plain move: one command, one push.
        session.onCommandDispatched(QStringLiteral("north"), 0);
        session.onRoomPushCompleted(QStringLiteral("2"));
        // A searched entrance: two commands before the push.
        session.onCommandDispatched(QStringLiteral("search"), 0);
        session.onCommandDispatched(QStringLiteral("go hidden entrance"), 0);
        session.onRoomPushCompleted(QStringLiteral("3"));
        // Into the dark, then a light: the darkness answer is counted and
        // the lantern command stays in the list for the editor to judge.
        session.onCommandDispatched(QStringLiteral("east"), 0);
        session.onGameLine(QStringLiteral("It's pitch dark and you can't see a thing!"));
        session.onCommandDispatched(QStringLiteral("light my lantern"), 0);
        session.onRoomPushCompleted(QStringLiteral("4"));
        // The same room pushed again (someone walked in) is not a move;
        // a script's ".automap status" is not a command.
        session.onRoomPushCompleted(QStringLiteral("4"));
        session.onCommandDispatched(QStringLiteral(".automap status"), 1);
        QVERIFY(session.automap(QStringLiteral("status")).contains(QStringLiteral("3 move(s)")));
        QVERIFY(session.automap(QStringLiteral("stop")).contains(QStringLiteral("3 move(s) recorded, 1 through the dark")));
        QVERIFY(!session.recording());
        session.onCommandDispatched(QStringLiteral("west"), 0);
        session.onRoomPushCompleted(QStringLiteral("5"));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QList<QJsonObject> records;
        while (!file.atEnd()) {
            const QByteArray line = file.readLine().trimmed();
            if (!line.isEmpty()) records << QJsonDocument::fromJson(line).object();
        }
        QCOMPARE(records.size(), 5);   // start, 3 moves, stop
        QCOMPARE(records.at(0).value(QStringLiteral("kind")).toString(), QStringLiteral("start"));
        QCOMPARE(records.at(0).value(QStringLiteral("character")).toString(), QStringLiteral("Tirax"));
        const QJsonObject first = records.at(1);
        QCOMPARE(first.value(QStringLiteral("kind")).toString(), QStringLiteral("move"));
        QCOMPARE(static_cast<qint64>(first.value(QStringLiteral("from")).toDouble()), qint64(1));
        QCOMPARE(static_cast<qint64>(first.value(QStringLiteral("to")).toDouble()), qint64(2));
        QCOMPARE(first.value(QStringLiteral("commands")).toArray().size(), 1);
        QCOMPARE(first.value(QStringLiteral("dark_steps")).toInt(), 0);
        const QJsonObject second = records.at(2);
        QCOMPARE(second.value(QStringLiteral("commands")).toArray().size(), 2);
        QCOMPARE(second.value(QStringLiteral("commands")).toArray().at(1).toString(),
                 QStringLiteral("go hidden entrance"));
        const QJsonObject third = records.at(3);
        QCOMPARE(static_cast<qint64>(third.value(QStringLiteral("to")).toDouble()), qint64(4));
        QCOMPARE(third.value(QStringLiteral("dark_steps")).toInt(), 1);
        QCOMPARE(third.value(QStringLiteral("commands")).toArray().size(), 2);
        QCOMPARE(records.at(4).value(QStringLiteral("kind")).toString(), QStringLiteral("stop"));
        QCOMPARE(records.at(4).value(QStringLiteral("moves")).toInt(), 3);
        QCOMPARE(records.at(4).value(QStringLiteral("dark_rooms")).toInt(), 1);
    }

    void walksARouteThroughTransactionsAndRoomFeeds() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        QSignalSpy finished(&session, &TravelSession::travelFinished);

        session.onRoomNumber(QStringLiteral("1"));
        const TravelStartResult started = session.startToTag(QStringLiteral("bank"));
        QVERIFY2(started.started, qPrintable(started.diagnostic));
        QCOMPARE(started.reason, TravelStartReason::Started);
        QCOMPARE(started.route.steps.size(), 3);
        QVERIFY(session.active());

        // First command submitted immediately, room-bound, no patterns.
        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.at(0).text, QStringLiteral("north"));
        QVERIFY(owner.submissions.at(0).options.completeOnRoom);

        owner.settle(session, 1, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("east"));

        owner.settle(session, 2, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("3"));
        QCOMPARE(owner.submissions.size(), 3);
        QCOMPARE(owner.submissions.at(2).text, QStringLiteral("up"));

        owner.settle(session, 3, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("4"));

        QVERIFY(!session.active());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
        const TravelSessionStatus status = session.status();
        QCOMPARE(status.execution.reason, TravelExecutionReason::Arrived);
        QCOMPARE(status.execution.verifiedArrivals, 3);
    }

    void arrivalBeforeTransactionSettlementReleasesTheStaleTransaction() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(3).started);
        QCOMPARE(owner.submissions.size(), 1);

        // Room feed lands before the dispatcher settles the transaction.
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(owner.cancelled.contains(1));
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("east"));

        // The stale settlement afterwards must not consume the new step.
        owner.settle(session, 1, ResponseReason::Room);
        QCOMPARE(owner.submissions.size(), 2);
        owner.settle(session, 2, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("3"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void arrivalWaitsForRoundtimeAndStunToClear() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        SessionState state;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setSessionState(&state);
        QSignalSpy finished(&session, &TravelSession::travelFinished);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(owner.submissions.size(), 1);

        state.setRoundtime(5000);
        state.setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("y"));
        session.onRoomNumber(QStringLiteral("2"));

        QVERIFY(session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
        QCOMPARE(finished.count(), 0);

        state.setRoundtime(0);
        session.tick(1);
        QVERIFY(session.active());
        QCOMPARE(finished.count(), 0);

        state.setStatus(QStringLiteral("IconSTUNNED"), QStringLiteral("n"));
        session.tick(1);
        QVERIFY(!session.active());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
    }

    // The burst window honors the roundtime wall (Matza and Ratti, the
    // winding path off the Prairie, live 2026-09-19 and 2026-09-21): a
    // move inside the window answered with a 30 s roundtime, the window
    // kept offering the next moves, the dispatcher held them, and every
    // one of their 15 s dispatch budgets expired in the same second. Now
    // the window pauses while roundtime (or a stun) is up and resumes
    // when it clears; the trip never stalls or re-plans over it.
    void burstWindowWaitsOutRoundtime() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from <= 5; ++from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action = direction(TravelDirection::North);
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }
        FakeCommandOwner owner;
        SessionState state;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setSessionState(&state);
        // typeahead=2 means a window of 3 unconfirmed moves.
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("2")}};
        });
        QSignalSpy finished(&session, &TravelSession::travelFinished);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(6).started);
        QCOMPARE(owner.submissions.size(), 1); // solo first move
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.size(), 4); // window of 3 opens; 5->6 waits

        // The game answers one of the window's moves with a roundtime.
        // The next room confirms and frees a slot, but no new move may be
        // offered into the roundtime, and the wait is not a stall.
        state.setRoundtime(30000);
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        QCOMPARE(owner.submissions.size(), 4);
        session.tick(20000);
        QCOMPARE(owner.submissions.size(), 4);
        QVERIFY(session.active());
        QCOMPARE(finished.count(), 0);

        // Roundtime clears: the window resumes exactly where it stopped.
        state.setRoundtime(0);
        session.tick(1);
        QCOMPARE(owner.submissions.size(), 5);
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        session.onRoomNumber(QStringLiteral("5"));
        session.onRoomPushCompleted(QStringLiteral("5"));
        session.onRoomNumber(QStringLiteral("6"));
        session.onRoomPushCompleted(QStringLiteral("6"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
    }

    void typedStartRefusalsComeBeforeAnyCommand() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);

        // No observed room identity yet.
        QCOMPARE(session.startToRoom(4).reason,
                 TravelStartReason::UnknownLocation);

        session.onRoomNumber(QStringLiteral("1"));
        QCOMPARE(session.startToRoom(99).reason, TravelStartReason::Unresolved);
        QCOMPARE(session.startToTag(QStringLiteral("gate")).reason,
                 TravelStartReason::AmbiguousDestination);
        QCOMPARE(session.startToTag(QStringLiteral("nowhere")).reason,
                 TravelStartReason::Unresolved);
        QCOMPARE(session.startToRoom(1).reason, TravelStartReason::AlreadyThere);
        QCOMPARE(session.startToRoom(5).reason, TravelStartReason::NoRoute);
        QVERIFY(owner.submissions.isEmpty());

        TravelSession unwired;
        QCOMPARE(unwired.startToRoom(2).reason, TravelStartReason::Unavailable);

        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(session.startToRoom(3).reason, TravelStartReason::Busy);
    }

    void travelStartReconcilesItsRoomFromAuthoritativeSessionState() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        SessionState state;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setSessionState(&state);

        // This reproduces the Burgle boundary: the Lua-visible state has
        // reached the exterior room while the conductor's prior feed still
        // names an instanced home that is not in the travel graph.
        session.onRoomNumber(QStringLiteral("2175000"));
        state.setRoomNumber(QStringLiteral("1"));

        const TravelStartResult started = session.startToRoom(2);
        QVERIFY2(started.started, qPrintable(started.diagnostic));
        QCOMPARE(started.reason, TravelStartReason::Started);
        QCOMPARE(session.observedRoomId(), qint64(1));
        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.first().text, QStringLiteral("north"));
    }

    void dispatcherFailuresTimeoutsAndDisconnectsAreTyped() {
        TravelGraph graph;
        buildGraph(&graph);

        {
            FakeCommandOwner owner;
            owner.refuseSubmissions = true;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::CommandFailure);
        }
        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            owner.settle(session, 1, ResponseReason::Timeout);
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Timeout);
        }
        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            owner.settle(session, 1, ResponseReason::Disconnected);
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Disconnected);
        }
        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            session.onDisconnected();
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Disconnected);
        }
    }

    // Draegoth / Ratti 2026-09-22, both ends of the 30 s winding path: a
    // creature latched on during the roundtime and the next move went out
    // under the open window. The engaged line was ignored there, the burst
    // stalled out, a re-plan followed, and on the Prairie the stalled burst
    // benched a good edge. Now: cancel the window, retreat, re-offer.
    // Croflux 2026-09-22: the game froze for four seconds, five rooms then
    // arrived in one packet, five new moves went out, and the next tick
    // charged the whole gap to the fresh moves - "burst confirmations
    // stalled" three milliseconds after sending. A tick that spans a
    // progress charges nothing; the stall clock restarts at the progress.
    void lateTickAfterBurstProgressIsNotAStall() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 8; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from <= 7; ++from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action = direction(TravelDirection::North);
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }
        FakeCommandOwner owner;
        SessionState state;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setSessionState(&state);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("2")}};
        });
        QSignalSpy finished(&session, &TravelSession::travelFinished);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(8).started);
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.size(), 4); // window of 3 open

        // Four seconds of silence, then three rooms in one packet.
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        session.onRoomNumber(QStringLiteral("5"));
        session.onRoomPushCompleted(QStringLiteral("5"));
        QCOMPARE(owner.submissions.size(), 7); // three fresh moves out
        // The late tick spans that progress: not a stall.
        session.tick(4000);
        QVERIFY(session.active());
        QCOMPARE(finished.count(), 0);
        // Real silence after the fresh sends still is one.
        session.tick(1500);
        QVERIFY(session.active());
        session.tick(1600);
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Timeout);
    }

    void engagedUnderTheOpenWindowRetreatsAtOnce() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from <= 5; ++from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action = direction(TravelDirection::North);
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }
        FakeCommandOwner owner;
        SessionState state;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setSessionState(&state);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("2")}};
        });
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.startsWith(QStringLiteral("You are engaged to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::Engaged;
                match.matchedText = line;
            } else if (line.startsWith(QStringLiteral("You retreat back to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatProgress;
                match.matchedText = line;
            } else if (line == QStringLiteral("You retreat from combat.")) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatComplete;
                match.matchedText = line;
            } else if (line == QStringLiteral("You can't go there.")) {
                match.matched = true;
                match.category = TravelResponseCategory::HardFailure;
                match.matchedText = line;
            }
            return match;
        });
        QSignalSpy finished(&session, &TravelSession::travelFinished);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(6).started);
        QCOMPARE(owner.submissions.size(), 1); // solo first move
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.size(), 4); // window of 3 opens

        // A troll latched on: the oldest unconfirmed move is refused.
        session.onGameLine(QStringLiteral(
            "You are engaged to a rock troll at melee range!"));
        QCOMPARE(owner.submissions.size(), 5);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));
        // The later queued moves answer from the wrong room; those are
        // stale and must not bench anything.
        session.onGameLine(QStringLiteral("You can't go there."));
        session.onGameLine(QStringLiteral("You can't go there."));
        QVERIFY2(session.active(), qPrintable(QStringLiteral("reason=%1 %2").arg(static_cast<int>(session.status().execution.reason)).arg(session.status().execution.diagnostic)));
        QCOMPARE(finished.count(), 0);

        session.onGameLine(QStringLiteral("You retreat back to pole range."));
        owner.settle(session, owner.submissions.last().id, ResponseReason::Prompt);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));
        session.onGameLine(QStringLiteral("You retreat from combat."));
        owner.settle(session, owner.submissions.last().id, ResponseReason::Prompt);
        // The refused move goes out again, and the walk continues.
        QCOMPARE(owner.submissions.last().text, QStringLiteral("north"));
        QVERIFY(session.active());
        // The re-offered move is a fresh window send with its own stall
        // clock (3 s); a short wait is not a stall.
        session.tick(1000);
        QVERIFY(session.active());
        QCOMPARE(finished.count(), 0);
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        session.onRoomNumber(QStringLiteral("5"));
        session.onRoomPushCompleted(QStringLiteral("5"));
        session.onRoomNumber(QStringLiteral("6"));
        session.onRoomPushCompleted(QStringLiteral("6"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void engagementRecoveryIsLatencyTightSerializedAndRepeatable() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.startsWith(QStringLiteral("You are engaged to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::Engaged;
                match.matchedText = line;
            } else if (line.startsWith(
                           QStringLiteral("You retreat back to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatProgress;
                match.matchedText = line;
            } else if (line == QStringLiteral("You retreat from combat.")) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatComplete;
                match.matchedText = line;
            } else if (line.contains(QStringLiteral("stand up first"))) {
                match.matched = true;
                match.category = TravelResponseCategory::StandRequired;
                match.matchedText = line;
            }
            return match;
        });
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.at(0).text, QStringLiteral("north"));

        session.onGameLine(QStringLiteral(
            "You are engaged to a clay slayer at melee range!"));
        QVERIFY(owner.cancelled.contains(1));
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("retreat"));

        // A duplicate/late engaged line must not append another recovery
        // batch while this retreat is outstanding.
        session.onGameLine(QStringLiteral(
            "You are engaged to a clay slayer at melee range!"));
        QCOMPARE(owner.submissions.size(), 2);

        // Partial retreat sends another retreat; only confirmed escape sends
        // the movement retry.
        session.onGameLine(QStringLiteral("You retreat back to pole range."));
        owner.settle(session, 2, ResponseReason::Prompt);
        QCOMPARE(owner.submissions.size(), 3);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));
        session.onGameLine(QStringLiteral("You retreat from combat."));
        owner.settle(session, 3, ResponseReason::Prompt);
        QCOMPARE(owner.submissions.size(), 4);
        QCOMPARE(owner.submissions.at(3).text, QStringLiteral("north"));

        // A posture failure during retreat inserts stand, then returns to the
        // retreat loop; movement still waits for explicit escape.
        session.onGameLine(QStringLiteral(
            "You are engaged to a clay slayer at melee range!"));
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));
        session.onGameLine(QStringLiteral("You will have to stand up first."));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Prompt);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("stand"));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Prompt);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));
        session.onGameLine(QStringLiteral("You retreat from combat."));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Prompt);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("north"));

        // Re-engagement before the movement succeeds starts a fresh loop
        // with a fresh retreat budget; each cycle is bounded (see
        // engagementRetreatLoopIsBounded) so a broken escape signal can
        // never hammer the game, but a genuinely contested walk may
        // retreat as many times as the creatures demand.
        for (int cycle = 0; cycle < 7; ++cycle) {
            const qint64 moveId = owner.submissions.last().id;
            session.onGameLine(QStringLiteral(
                "You are engaged to a clay slayer at melee range!"));
            QVERIFY(owner.cancelled.contains(moveId));
            const int countAfterRetreat = owner.submissions.size();
            QCOMPARE(owner.submissions.last().text,
                     QStringLiteral("retreat"));
            session.onGameLine(QStringLiteral(
                "You retreat back to pole range."));
            owner.settle(session,
                         owner.submissions.last().id,
                         ResponseReason::Prompt);
            QCOMPARE(owner.submissions.size(), countAfterRetreat + 1);
            QCOMPARE(owner.submissions.last().text,
                     QStringLiteral("retreat"));
            session.onGameLine(QStringLiteral("You retreat from combat."));
            owner.settle(session, owner.submissions.last().id,
                         ResponseReason::Prompt);
            QCOMPARE(owner.submissions.size(), countAfterRetreat + 2);
            QCOMPARE(owner.submissions.last().text, QStringLiteral("north"));
            QVERIFY(session.active());
        }

        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    // Alaint, mistwood-lost-path, live 2026-08-29 03:20: a nightweaver
    // engaged him mid-crossing. The procedure-path classifier accepted
    // Engaged (starting the retreat loop) but dropped RetreatComplete
    // (its only exit), so retreat re-sent at prompt speed for six hours.
    // The escape line must end the loop and resume the crossing.
    void engagementDuringCrossingProcedureEscapesAndResumes() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 2; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = TravelActionKind::Procedure;
        edge.action.text = QStringLiteral("test-cross");
        edge.cost.ms = 1000;
        edge.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        CrossingProcedureCatalog catalog;
        const auto loaded = catalog.loadBytes(QByteArray(
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: test-cross\n"
            "    steps:\n"
            "      - send: \"search ledge\"\n"
            "      - arrive: { timeout_ms: 5000 }\n"),
            QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setCrossingCatalog(&catalog);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.startsWith(QStringLiteral("You are engaged to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::Engaged;
                match.matchedText = line;
            } else if (line.startsWith(
                           QStringLiteral("You retreat back to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatProgress;
                match.matchedText = line;
            } else if (line == QStringLiteral("You retreat from combat.")) {
                match.matched = true;
                match.category = TravelResponseCategory::RetreatComplete;
                match.matchedText = line;
            }
            return match;
        });

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QVERIFY(!owner.submissions.isEmpty());
        QCOMPARE(owner.submissions.last().text,
                 QStringLiteral("search ledge"));
        const int beforeEngagement = owner.submissions.size();

        // Engagement mid-procedure starts the retreat loop.
        session.onGameLine(QStringLiteral(
            "You are engaged to a nightweaver unyn at melee range!"));
        QCOMPARE(owner.submissions.size(), beforeEngagement + 1);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));

        // Partial retreat keeps retreating.
        session.onGameLine(QStringLiteral("You retreat back to pole range."));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Prompt);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));

        // The escape line must classify during the procedure step and end
        // the loop: the crossing re-sends its own command, NOT retreat.
        session.onGameLine(QStringLiteral("You retreat from combat."));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Prompt);
        QVERIFY(session.active());
        QCOMPARE(owner.submissions.last().text,
                 QStringLiteral("search ledge"));
    }

    // The retreat loop is response-driven; if the escape signal never
    // classifies (any future gap), the loop must stop at its bound and
    // fail the step instead of hammering the game at prompt speed.
    void engagementRetreatLoopIsBounded() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.startsWith(QStringLiteral("You are engaged to "))) {
                match.matched = true;
                match.category = TravelResponseCategory::Engaged;
                match.matchedText = line;
            }
            return match;
        });
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(owner.submissions.size(), 1);

        session.onGameLine(QStringLiteral(
            "You are engaged to a clay slayer at melee range!"));
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("retreat"));

        // Every settle answers with an unclassified response; the loop
        // re-sends retreat until the bound trips.
        int retreatsSent = 1;
        while (session.active() && retreatsSent < 100) {
            const int before = owner.submissions.size();
            owner.settle(session, owner.submissions.last().id,
                         ResponseReason::Prompt);
            if (owner.submissions.size() == before)
                break;  // no re-send: the cap fired
            QCOMPARE(owner.submissions.last().text,
                     QStringLiteral("retreat"));
            ++retreatsSent;
        }
        QCOMPARE(retreatsSent, 30);
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::CommandFailure);
        QCOMPARE(session.status().execution.diagnostic,
                 QStringLiteral("engagement retreat cap reached"));
    }

    void preStartLinesNeverClaimTravelFailures() {
        // The line fence (2026-08-18, Braxa live-hit): a rejection to a
        // script command ("tap anvil" -> "I could not find...") that was
        // EMITTED before the trip started but DELIVERED after must be
        // ignored, not classified as the first step's failure. Lines
        // stamped 0 (no arrival stamping) bypass the fence.
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line == QStringLiteral(
                    "I could not find what you were referring to.")) {
                match.matched = true;
                match.category = TravelResponseCategory::HardFailure;
                match.recovery = TravelResponseRecovery::AbandonMove;
                match.matchedText = line;
            }
            return match;
        });
        qint64 emitted = 7;  // the tap's rejection was emission #7
        session.setArrivalSequenceProvider([&emitted]() { return emitted; });

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(3).started);  // fence armed at 7

        // The stale rejection arrives late with its true emission stamp:
        // at or below the fence, it must be inert.
        session.onGameLine(QStringLiteral(
            "I could not find what you were referring to."), 7);
        QVERIFY(session.active());
        QVERIFY(!session.status().lastResponse.matched);

        // The same text emitted AFTER the trip began is travel's to act on.
        session.onGameLine(QStringLiteral(
            "I could not find what you were referring to."), 8);
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::CommandFailure);
    }

    void classifiedResponsesBecomeTypedEvidenceOrTerminalOutcomes() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line == QStringLiteral("You can't go in that direction.")) {
                match.matched = true;
                match.category = TravelResponseCategory::HardFailure;
                match.recovery = TravelResponseRecovery::AbandonMove;
                match.matchedText = line;
            } else if (line.startsWith(QStringLiteral("...wait"))) {
                match.matched = true;
                match.category = TravelResponseCategory::BusyWait;
                match.recovery = TravelResponseRecovery::WaitNumberRetry;
                match.matchedText = QStringLiteral("...wait");
            } else if (line.contains(QStringLiteral("pitch dark"))) {
                match.matched = true;
                match.category = TravelResponseCategory::Darkness;
                match.recovery = TravelResponseRecovery::NeedsLight;
                match.matchedText = QStringLiteral("pitch dark");
            }
            return match;
        });

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(3).started);

        // Unmatched and pre-active lines are inert; a busy response is
        // evidence without ending the attempt.
        session.onGameLine(QStringLiteral("The wind picks up."));
        QVERIFY(session.active());
        QVERIFY(!session.status().lastResponse.matched);
        session.onGameLine(QStringLiteral("...wait 2 seconds."));
        QVERIFY(session.active());
        QCOMPARE(session.status().lastResponse.category,
                 TravelResponseCategory::BusyWait);

        // Darkness is ambiguity evidence, never terminal: the game can move
        // the character while withholding the room display (live-verified).
        session.onGameLine(
            QStringLiteral("It's pitch dark and you can't see a thing!"));
        QVERIFY(session.active());
        QCOMPARE(session.status().lastResponse.category,
                 TravelResponseCategory::Darkness);
        // A lit room identifies itself again (a failure while still in the
        // dark is "lost in the dark" - covered by its own test).
        session.onRoomPushCompleted(QStringLiteral("1"));

        // A hard failure ends the attempt with the category as diagnostic.
        session.onGameLine(QStringLiteral("You can't go in that direction."));
        QVERIFY(!session.active());
        const TravelSessionStatus status = session.status();
        QCOMPARE(status.execution.reason, TravelExecutionReason::CommandFailure);
        QCOMPARE(status.execution.diagnostic, QStringLiteral("hard_failure"));
        QCOMPARE(status.lastResponse.category,
                 TravelResponseCategory::HardFailure);

        // Lines while idle stay inert. A FIRST hard failure does NOT
        // bench (2026-08-15: exits genuinely shift in some areas —
        // Seord Kerwaith — and Lich's decade-old answer is retry, not
        // poison), so the next start re-offers the same way.
        session.onGameLine(QStringLiteral("You can't go in that direction."));
        const TravelStartResult reStart = session.startToRoom(2);
        QVERIFY(reStart.started);
        // A REPEAT hard failure on the same edge benches it — but when
        // the benches sever the goal entirely, the last-resort replan
        // ignores them rather than stranding the character (some
        // crossings are a region's only link; Seord Kerwaith, live
        // 2026-08-15). The third start therefore still begins, offering
        // the benched way again.
        session.onGameLine(QStringLiteral("You can't go in that direction."));
        QVERIFY(!session.active());
        const TravelStartResult thirdStart = session.startToRoom(2);
        QVERIFY(thirdStart.started);
    }

    void guardRefusalAvoidsTheWayForThisTripOnly() {
        // Saemus at the Shard Channel Bank opening (Croflux live
        // 2026-09-25): a guarded_entrance refusal sends the reroute that
        // starts right then the other way (no free retry: the guard is
        // still there) and is never remembered: every later trip offers
        // the guarded way again, whether or not the detour arrived
        // (2026-09-26: a restarted master-train must try it too).
        TravelGraph graph;
        for (qint64 id = 1; id <= 3; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        const auto addEdge = [&graph](qint64 from, qint64 to,
                                      TravelDirection heading, qint64 ms) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = to;
            edge.action = direction(heading);
            edge.cost.ms = ms;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        };
        addEdge(1, 3, TravelDirection::North, 200);  // the guarded way
        addEdge(1, 2, TravelDirection::East, 1000);  // the long way round
        addEdge(2, 3, TravelDirection::North, 1000);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.contains(QStringLiteral(
                    "\"You can't go in there,\""))) {
                match.matched = true;
                match.category = TravelResponseCategory::GuardedEntrance;
                match.recovery = TravelResponseRecovery::SeekAlternate;
                match.matchedText = line;
            }
            return match;
        });

        session.onRoomNumber(QStringLiteral("1"));
        const TravelStartResult first = session.startToRoom(3);
        QVERIFY(first.started);
        QCOMPARE(first.route.steps.size(), 1);
        session.onGameLine(QStringLiteral(
            "The guard Saemus steps forward, shaking his head.  \"You "
            "can't go in there,\" he says.  \"Ferdahl's orders.\""));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.diagnostic,
                 QStringLiteral("guarded_entrance"));

        // Same trip: straight to the long way, no second try at the guard.
        const TravelStartResult detour = session.startToRoom(3);
        QVERIFY(detour.started);
        QCOMPARE(detour.route.steps.size(), 2);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("east"));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.last().text, QStringLiteral("north"));
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("3"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);

        // The trip arrived: the next trip tries the guarded way again.
        session.onRoomNumber(QStringLiteral("1"));
        const TravelStartResult nextTrip = session.startToRoom(3);
        QVERIFY(nextTrip.started);
        QCOMPARE(nextTrip.route.steps.size(), 1);

        // The guard refuses again and the detour is cut short (master-train
        // restarted mid-swim, Croflux 2026-09-26): no memory survives, the
        // next trip from the guard's room tries the guarded way first.
        session.onGameLine(QStringLiteral(
            "The guard Ivy steps forward, shaking her head.  \"You can't "
            "go in there,\" she says.  \"Ferdahl's orders.\""));
        QVERIFY(!session.active());
        const TravelStartResult cutShort = session.startToRoom(3);
        QVERIFY(cutShort.started);
        QCOMPARE(cutShort.route.steps.size(), 2);
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        session.cancel();
        QVERIFY(!session.active());
        session.onRoomNumber(QStringLiteral("1"));
        const TravelStartResult afterRestart = session.startToRoom(3);
        QVERIFY(afterRestart.started);
        QCOMPARE(afterRestart.route.steps.size(), 1);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("north"));

        // A refusal whose reroute never starts from the guard's room is
        // dropped by the next start, wherever it begins.
        session.onGameLine(QStringLiteral(
            "The guard Saemus steps forward, shaking his head.  \"You "
            "can't go in there,\" he says.  \"Ferdahl's orders.\""));
        QVERIFY(!session.active());
        session.onRoomNumber(QStringLiteral("2"));
        const TravelStartResult elsewhere = session.startToRoom(3);
        QVERIFY(elsewhere.started);
        owner.settle(session, owner.submissions.last().id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("3"));
        QVERIFY(!session.active());
        session.onRoomNumber(QStringLiteral("1"));
        const TravelStartResult later = session.startToRoom(3);
        QVERIFY(later.started);
        QCOMPARE(later.route.steps.size(), 1);
    }

    void darknessCountsTheMoveAndReleasesTheNextCompoundCommand() {
        // Braxa, Wicked Burrow Mine (live 2026-08-25): "go passage" into a
        // pitch-dark room answers with the darkness line and NO <nav>, so no
        // completed room push can ever confirm the move. Lich's move()
        // treats that line as success (global_defs.rb). The session must
        // release the pending transaction and send the compound step's next
        // command instead of stalling into the step-budget timeout —
        // the old stall bounced the character back and forth through the
        // passage and falsely benched the far side's edge.
        TravelGraph graph;
        for (qint64 id = 1; id <= 2; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelAction passage;
        passage.kind = TravelActionKind::Go;
        passage.text = QStringLiteral("passage");
        TravelAction hole;
        hole.kind = TravelActionKind::Go;
        hole.text = QStringLiteral("hole");
        TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = TravelActionKind::Compound;
        edge.action.steps = {passage, hole};
        edge.cost.ms = 1000;
        edge.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.contains(QStringLiteral("pitch dark"))) {
                match.matched = true;
                match.category = TravelResponseCategory::Darkness;
                match.recovery = TravelResponseRecovery::NeedsLight;
                match.matchedText = QStringLiteral("pitch dark");
            }
            return match;
        });

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.at(0).text, QStringLiteral("go passage"));
        const qint64 darkMove = owner.submissions.at(0).id;

        session.onGameLine(
            QStringLiteral("It's pitch dark and you can't see a thing!"));
        QVERIFY(session.active());
        // The unconfirmable move's transaction is released, not left to
        // burn the 15-second step budget...
        QVERIFY(owner.cancelled.contains(darkMove));
        // ...and the compound's next command goes out immediately.
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("go hole"));

        // The lit far side confirms the step and finishes the trip.
        owner.settle(session, owner.submissions.at(1).id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void aDarkLineNeverCancelsACommandThatHasNotBeenSent() {
        // Alaint, 21:30 live 2026-09-30: a spell-timer refresh ended in a
        // prompt that settled "go tube" before its real answer, so "west"
        // went out early. Then the dark answers to "go tube" AND "west"
        // landed in one packet: the first advanced to "southwest", the
        // second cancelled "southwest" while it was still queued - the
        // game never got it, and the final "go tube" drew "What were you
        // referring to?". A dark line may only release a command that has
        // actually gone out.
        TravelGraph graph;
        buildLavaTube(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(&classifyDarkAndRefusal);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.at(0).text, QStringLiteral("go tube"));

        // The spell-timer prompt settles "go tube" before its answer.
        owner.settle(session, owner.submissions.at(0).id,
                     ResponseReason::Prompt);
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("west"));

        // One packet: go tube's dark answer, then west's. Commands submitted
        // while the packet is processed are still queued.
        owner.holdNewSubmissions = true;
        const QString dark =
            QStringLiteral("It's pitch dark and you can't see a thing!");
        session.onGameLine(dark);
        QCOMPARE(owner.submissions.size(), 3);
        const qint64 southwest = owner.submissions.at(2).id;
        QCOMPARE(owner.submissions.at(2).text, QStringLiteral("southwest"));
        session.onGameLine(dark);
        QVERIFY(session.active());
        QVERIFY(!owner.cancelled.contains(southwest));
        QCOMPARE(owner.submissions.size(), 3);

        // "southwest" goes out; its own dark answer releases the last move.
        owner.holdNewSubmissions = false;
        owner.undispatched.remove(southwest);
        session.onGameLine(dark);
        QVERIFY(owner.cancelled.contains(southwest));
        QCOMPARE(owner.submissions.size(), 4);
        QCOMPARE(owner.submissions.at(3).text, QStringLiteral("go tube"));

        // Out of the tube into the lit far side.
        owner.settle(session, owner.submissions.at(3).id,
                     ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void aFailureInTheDarkStopsInsteadOfReplanningFromTheLastLitRoom() {
        // Same incident, second half: after "What were you referring to?"
        // inside the tube, travel still believed she stood at 56005 (dark
        // rooms send no room number) and re-planned from there - sixteen
        // "go tube" sent inside the tube across two walks. A failure after
        // a dark room is a hard stop, and no walk may start until a lit room
        // identifies itself.
        TravelGraph graph;
        buildLavaTube(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(&classifyDarkAndRefusal);

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        session.onGameLine(
            QStringLiteral("It's pitch dark and you can't see a thing!"));
        QCOMPARE(owner.submissions.last().text, QStringLiteral("west"));
        // Dark rooms re-announce the last lit room's number.
        session.onRoomNumber(QStringLiteral("1"));
        session.onGameLine(QStringLiteral("What were you referring to?"));

        QVERIFY(!session.active());
        const TravelSessionStatus status = session.status();
        QCOMPARE(status.execution.reason, TravelExecutionReason::Interrupted);
        QVERIFY(status.execution.diagnostic.startsWith(
            QStringLiteral("lost in the dark after 'west'")));

        // No new walk plans from the stale room...
        const TravelStartResult refused = session.startToRoom(2);
        QVERIFY(!refused.started);
        QCOMPARE(refused.reason, TravelStartReason::UnknownLocation);
        QVERIFY(refused.diagnostic.startsWith(
            QStringLiteral("lost in the dark")));

        // ...until a lit room identifies itself (walked out by hand). The
        // edge was never benched: nothing was wrong with it.
        session.onRoomPushCompleted(QStringLiteral("1"));
        const TravelStartResult resumed = session.startToRoom(2);
        QVERIFY(resumed.started);
        QCOMPARE(resumed.route.steps.size(), 1);
    }

    void aDarkLineThatArrivedBeforeTheMoveCannotConfirmIt() {
        // Braxa, Li Surmi Gelv (live 2026-10-03): "go hole" drew the
        // pitch-dark flash AND the lit room 55111 in one packet. The room was
        // handled first, the final "northeast" went out, and the dark line
        // (older than that send) then confirmed it: arrival claimed at 55114
        // while she stood in 55111, and the hunt stopped.
        TravelGraph graph;
        for (qint64 id = 1; id <= 3; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelAction hole;
        hole.kind = TravelActionKind::Go;
        hole.text = QStringLiteral("hole");
        TravelEdge down;
        down.fromRoomId = 1;
        down.toRoomId = 2;
        down.action = hole;
        down.cost.ms = 1200;
        down.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(down).accepted);
        TravelEdge onward;
        onward.fromRoomId = 2;
        onward.toRoomId = 3;
        onward.action = direction(TravelDirection::Northeast);
        onward.cost.ms = 200;
        onward.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(onward).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{{QStringLiteral("typeahead"),
                                            QStringLiteral("4")}};
        });
        session.setResponseClassifier(&classifyDarkAndRefusal);
        qint64 emitted = 0;
        session.setArrivalSequenceProvider([&emitted]() { return emitted; });

        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(3).started);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("go hole"));

        // One packet: the dark flash (line 41), then the lit room.
        emitted = 41;
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.submissions.last().text, QStringLiteral("northeast"));
        QVERIFY(owner.submissions.last().options.allowPipelinedDispatch);  // burst
        session.onGameLine(
            QStringLiteral("It's pitch dark and you can't see a thing!"), 41);
        QVERIFY(session.active());

        // The real arrival confirms the move.
        session.onRoomPushCompleted(QStringLiteral("3"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void anUnnumberedRoomCountsWhenItsPushBeatsTheMoveSettling() {
        // Tirax, Zaulfung Dense Swamp (live 2026-10-02): 1265067 has no
        // number in the map (synthetic key). The room push landed before
        // the move's room-bound transaction settled, was set aside as
        // mid-step, and the walk then waited for the game to re-send the
        // room - 13 s going in, a 15 s step timeout coming back.
        const qint64 unnumbered = (qint64(1) << 52) | 4242;
        TravelGraph graph;
        for (qint64 id : {qint64(1), unnumbered, qint64(3)}) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        const auto addEdge = [&graph](qint64 from, qint64 to,
                                      TravelDirection heading) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = to;
            edge.action = direction(heading);
            edge.cost.ms = 1200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        };
        addEdge(1, unnumbered, TravelDirection::Northeast);
        addEdge(unnumbered, 3, TravelDirection::East);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(3).started);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("northeast"));

        // The game's room (its own number, unknown to the map) first...
        session.onRoomNumber(QStringLiteral("1265067"));
        QCOMPARE(owner.submissions.size(), 1);
        // ...then the move's transaction settles: that is the arrival.
        owner.settle(session, owner.submissions.last().id, ResponseReason::Room);
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.last().text, QStringLiteral("east"));

        owner.settle(session, owner.submissions.last().id, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("3"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    void preludeCommandsOfACompoundSettleAtThePromptNotTheRoom() {
        // Draegoth, Mountainous Route (live 2026-09-16): the converted Lich
        // edge "stow left;stow right;climb creeper" sent "stow left" and
        // then waited for a room change a stow never produces; the 15 s
        // budget expired, the edge was benched and retried six times, and
        // "climb creeper" never went out. Every command but the step's
        // last settles at the next prompt; the last is judged by the room.
        TravelGraph graph;
        for (qint64 id = 1; id <= 2; ++id) {
            TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelAction stowLeft;
        stowLeft.kind = TravelActionKind::Interact;
        stowLeft.text = QStringLiteral("stow left");
        TravelAction stowRight;
        stowRight.kind = TravelActionKind::Interact;
        stowRight.text = QStringLiteral("stow right");
        TravelAction climb;
        climb.kind = TravelActionKind::Climb;
        climb.text = QStringLiteral("creeper");
        TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = TravelActionKind::Compound;
        edge.action.steps = {stowLeft, stowRight, climb};
        edge.cost.ms = 2200;
        edge.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);

        QCOMPARE(owner.submissions.size(), 1);
        QCOMPARE(owner.submissions.at(0).text, QStringLiteral("stow left"));
        QVERIFY(owner.submissions.at(0).options.completeOnPrompt);
        QVERIFY(!owner.submissions.at(0).options.completeOnRoom);
        // "Stow what?" then the prompt: the stow is done, whatever it said.
        owner.settle(session, owner.submissions.at(0).id, ResponseReason::Prompt);
        QCOMPARE(owner.submissions.size(), 2);
        QCOMPARE(owner.submissions.at(1).text, QStringLiteral("stow right"));
        QVERIFY(owner.submissions.at(1).options.completeOnPrompt);
        owner.settle(session, owner.submissions.at(1).id, ResponseReason::Prompt);

        // The step's last command is the move: judged by the room, travel
        // owning its rebuff retry as before.
        QCOMPARE(owner.submissions.size(), 3);
        QCOMPARE(owner.submissions.at(2).text, QStringLiteral("climb creeper"));
        QVERIFY(owner.submissions.at(2).options.completeOnRoom);
        QVERIFY(!owner.submissions.at(2).options.completeOnPrompt);
        QVERIFY(owner.submissions.at(2).options.callerOwnsRebuff);
        QVERIFY(session.active());
        owner.settle(session, owner.submissions.at(2).id, ResponseReason::Room);
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(!session.active());
        QCOMPARE(session.status().execution.reason,
                 TravelExecutionReason::Arrived);
    }

    // The travel journal writes through the process-wide sink, always
    // (user law 2026-09-17: no switch); without a sink it is a no-op.
    void travelJournalReachesTheInstalledSink() {
        QStringList captured;
        GrayEngine::TravelDebug::setSink([&captured](const QString& line) { captured << line; });
        QVERIFY(GrayEngine::TravelDebug::enabled());
        GrayEngine::TravelDebug::log("session", QStringLiteral("session bench: edge 1->2"));
        QCOMPARE(captured.size(), 1);
        QVERIFY2(captured.first().endsWith(QStringLiteral(" session | session bench: edge 1->2")),
                 qPrintable(captured.first()));

        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(session.startToRoom(2).started);
        QVERIFY2(captured.size() > 1, "a travel start writes journal lines");

        GrayEngine::TravelDebug::setSink({});
        QVERIFY(!GrayEngine::TravelDebug::enabled());
        const int before = captured.size();
        GrayEngine::TravelDebug::log("session", QStringLiteral("dropped"));
        QCOMPARE(captured.size(), before);
    }

    // The incident (2026-09-21): the journal wrote through ONE process-wide
    // sink that each Session installed at login, so with ten-plus characters
    // in one process the LAST to log in received everyone else's travel
    // lines - Tirax's debug log carried the whole account's journal, and the
    // journal explaining Ratti's stall was filed under Tirax. Routing is now
    // per thread: each Session registers the threads it owns, and a line
    // from an unregistered thread is dropped rather than misfiled.
    void eachCharacterJournalStaysInItsOwnLog() {
        QStringList first;
        QStringList second;
        QStringList strayed;

        // Two characters, each with its own engine thread, exactly as two
        // Sessions in one GrayDR process.
        JournalWriterThread alpha;
        alpha.messages << QStringLiteral("alpha bench: edge 1->2")
                       << QStringLiteral("alpha plan: 5 rooms");
        JournalWriterThread beta;
        beta.messages << QStringLiteral("beta bench: edge 3->4");

        QMutex guard;
        GrayEngine::TravelDebug::registerSink(
            &alpha, [&first, &guard](const QString& line) {
                QMutexLocker lock(&guard);
                first << line;
            });
        GrayEngine::TravelDebug::registerSink(
            &beta, [&second, &guard](const QString& line) {
                QMutexLocker lock(&guard);
                second << line;
            });

        alpha.start();
        beta.start();
        QVERIFY(alpha.wait(5000));
        QVERIFY(beta.wait(5000));

        QCOMPARE(first.size(), 2);
        QCOMPARE(second.size(), 1);
        QVERIFY2(first.at(0).endsWith(QStringLiteral("alpha bench: edge 1->2")),
                 qPrintable(first.at(0)));
        QVERIFY2(first.at(1).endsWith(QStringLiteral("alpha plan: 5 rooms")),
                 qPrintable(first.at(1)));
        QVERIFY2(second.at(0).endsWith(QStringLiteral("beta bench: edge 3->4")),
                 qPrintable(second.at(0)));
        // The whole point: neither character's lines appear in the other's.
        for (const QString& line : first)
            QVERIFY2(!line.contains(QStringLiteral("beta")), qPrintable(line));
        for (const QString& line : second)
            QVERIFY2(!line.contains(QStringLiteral("alpha")), qPrintable(line));

        // An unregistered thread (the shared GUI thread) is dropped, never
        // broadcast to whoever happened to register last.
        GrayEngine::TravelDebug::setSink({});
        QVERIFY(!GrayEngine::TravelDebug::enabled());
        GrayEngine::TravelDebug::log("session", QStringLiteral("unattributed"));
        QCOMPARE(first.size(), 2);
        QCOMPARE(second.size(), 1);
        QCOMPARE(strayed.size(), 0);

        // ScopedSink lends this thread to one character for a direct call
        // (Session::travelToMapRoom) and restores what was there after.
        {
            GrayEngine::TravelDebug::ScopedSink borrowed(
                GrayEngine::TravelDebug::registry(),
                [&strayed](const QString& line) { strayed << line; });
            GrayEngine::TravelDebug::log("session", QStringLiteral("map click"));
        }
        QCOMPARE(strayed.size(), 1);
        QVERIFY(!GrayEngine::TravelDebug::enabled());
        GrayEngine::TravelDebug::log("session", QStringLiteral("after scope"));
        QCOMPARE(strayed.size(), 1);

        GrayEngine::TravelDebug::unregisterSink(&alpha);
        GrayEngine::TravelDebug::unregisterSink(&beta);
    }

    void wrongTurnsCancellationAndTicksBehaveTyped() {
        TravelGraph graph;
        buildGraph(&graph);

        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(3).started);
            owner.settle(session, 1, ResponseReason::Room);
            session.onRoomNumber(QStringLiteral("6")); // off-route
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::WrongRoom);
            QCOMPARE(session.status().execution.observedRoomId, qint64(6));
        }
        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            TravelExecutionOptions options;
            options.stepTimeoutMs = 4000;
            session.setExecutionOptions(options);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            owner.settle(session, 1, ResponseReason::Room);
            session.tick(4001); // no arrival within the budget
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Timeout);
            // First timeout replans free (circumstantial), the REPEAT
            // benches the edge so the replan goes another way — live
            // 2026-08-26: a stalled segoltha crossing was re-planned
            // eight times into the identical stall because timeouts
            // never benched.
            QVERIFY(session.refusedCrossings().isEmpty());
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            owner.settle(session, 2, ResponseReason::Room);
            session.tick(4001);
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Timeout);
            QVERIFY(session.refusedCrossings().contains(
                qMakePair(qint64(1), qint64(2))));
        }
        {
            FakeCommandOwner owner;
            TravelSession session;
            session.setGraph(&graph);
            session.setCommandOwner(&owner);
            QSignalSpy finished(&session, &TravelSession::travelFinished);
            session.onRoomNumber(QStringLiteral("1"));
            QVERIFY(session.startToRoom(2).started);
            session.cancel();
            QVERIFY(!session.active());
            QCOMPARE(session.status().execution.reason,
                     TravelExecutionReason::Cancelled);
            QVERIFY(owner.cancelled.contains(1));
            QCOMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toBool(), false);
            // The session is reusable after a terminal outcome.
            QVERIFY(session.startToRoom(2).started);
        }
    }
};

QTEST_APPLESS_MAIN(EngineTravelSessionTest)

#include "tst_engine_travel_session.moc"
