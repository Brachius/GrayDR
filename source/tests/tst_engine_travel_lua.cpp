#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "crossingprocedures.h"
#include "luaengine.h"
#include "sessionstate.h"
#include "travelgraph.h"
#include "travelsession.h"

using namespace GrayEngine;

namespace {

// Scripted response-transaction owner so the Lua movement call can be
// driven end-to-end offline.
class FakeCommandOwner final : public CommandResponseOwner {
public:
    qint64 submitCommandResponse(QString text, QList<ResponsePattern>,
                                 ResponseTransactionOptions,
                                 QString*, CommandSource) override {
        commands.append(text);
        return ++nextId;
    }
    qint64 submitCommandResponseIntent(CommandIntent, QList<ResponsePattern>,
                                       ResponseTransactionOptions,
                                       QString*) override { return 0; }
    bool takeResponseTransactionResult(qint64 transactionId,
                                       ResponseTransactionResult* result) override {
        result->transactionId = transactionId;
        result->reason = ResponseReason::Room;
        return true;
    }
    bool cancelResponseTransaction(qint64) override { return true; }

    qint64 nextId = 0;
    QStringList commands;
};

TravelAction direction(TravelDirection value) {
    TravelAction action;
    action.kind = TravelActionKind::Direction;
    action.direction = value;
    return action;
}

// A small graph exercising every result field: rooms 1-4 in a line, a
// tagged pair for ambiguity, an unsupported edge, and a wait edge.
void buildGraph(TravelGraph* graph) {
    for (qint64 id = 1; id <= 6; ++id) {
        TravelRoom room;
        room.roomId = id;
        room.title = QStringLiteral("Room %1").arg(id);
        if (id == 2) {
            room.extraTitles = QStringList{QStringLiteral("Bank at Night")};
            room.descriptions = QStringList{QStringLiteral("A marble bank.")};
            room.tags = QStringList{
                QStringLiteral("bank"),
                QStringLiteral("meta:trashcan:waste bucket")};
        }
        if (id == 5 || id == 6)
            room.tags = QStringList{QStringLiteral("gate")};
        QVERIFY(graph->addRoom(room).accepted);
    }
    const auto addEdge = [graph](qint64 from, qint64 to,
                                 const TravelAction& action, qint64 costMs,
                                 TravelCostProvenance provenance) {
        TravelEdge edge;
        edge.fromRoomId = from;
        edge.toRoomId = to;
        edge.action = action;
        edge.cost.ms = costMs;
        edge.cost.provenance = provenance;
        QVERIFY(graph->addEdge(edge).accepted);
    };
    addEdge(1, 2, direction(TravelDirection::North), 200,
            TravelCostProvenance::Measured);
    TravelAction goDoor;
    goDoor.kind = TravelActionKind::Go;
    goDoor.text = QStringLiteral("door");
    addEdge(2, 3, goDoor, 5000, TravelCostProvenance::Estimated);
    TravelAction unsupported;
    unsupported.kind = TravelActionKind::Unsupported;
    unsupported.text = QStringLiteral("residual:12ab34cd");
    addEdge(3, 4, unsupported, 0, TravelCostProvenance::Unknown);
    TravelAction ferryWait;
    ferryWait.kind = TravelActionKind::Wait;
    ferryWait.waitMs = 2000;
    addEdge(4, 5, ferryWait, 30000, TravelCostProvenance::Measured);
    // A synthetic-key room (bit 52, the travelpack convention): its id
    // must survive the Lua crossing bit-for-bit.
    TravelRoom vault;
    vault.roomId = (qint64(1) << 52) | 0x123;
    vault.title = QStringLiteral("Synthetic Vault");
    vault.tags = QStringList{QStringLiteral("vault")};
    QVERIFY(graph->addRoom(vault).accepted);
    addEdge(1, vault.roomId, direction(TravelDirection::East), 100,
            TravelCostProvenance::Measured);
}

} // namespace

class EngineTravelLuaTest : public QObject {
    Q_OBJECT

private:
    bool runLua(LuaEngine& engine, const char* source) {
        QString error;
        const bool ok = engine.run(QString::fromUtf8(source), &error);
        if (!ok)
            qWarning().noquote() << error;
        return ok;
    }

private slots:
    // Event-island rooms carry our own names (Brachius 2026-11-01): scripts
    // turn "h249" into its key and a key back into "h249"; a game number
    // stays a number, and anything else is nil.
    void eventRoomNamesCrossIntoLua() {
        TravelGraph graph;
        buildGraph(&graph);
        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        const QByteArray script = QStringLiteral(
            "local key = dr.travel.room_key('h249')\n"
            "assert(key == %1, 'h249 key ' .. tostring(key))\n"
            "assert(dr.travel.room_key('H249') == key, 'names are case-free')\n"
            "assert(dr.travel.room_name(key) == 'h249', dr.travel.room_name(key))\n"
            "assert(dr.travel.room_key('10190') == 10190)\n"
            "assert(dr.travel.room_name(10190) == '10190')\n"
            "assert(dr.travel.room_key('magic_room') == nil)\n"
            "assert(dr.travel.room_key('h0') == nil)\n")
            .arg(eventRoomKey(QLatin1Char('h'), 249)).toUtf8();
        QVERIFY(runLua(engine, script.constData()));
    }

    void resolvesRoomsAndTagsWithTypedReasons() {
        TravelGraph graph;
        buildGraph(&graph);
        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);

        QVERIFY(runLua(engine, R"lua(
local exact = dr.travel.resolve({ room_id = 2 })
assert(exact.resolved == true)
assert(exact.reason == 'resolved')
assert(exact.room_id == 2)
assert(exact.generation > 0)

local missing = dr.travel.resolve({ room_id = 99 })
assert(missing.resolved == false)
assert(missing.reason == 'unknown_room')
assert(missing.room_id == nil)

local tag = dr.travel.resolve({ tag = 'bank' })
assert(tag.resolved == true and tag.room_id == 2)

local unknown = dr.travel.resolve({ tag = 'temple' })
assert(unknown.resolved == false and unknown.reason == 'unknown_tag')

local ambiguous = dr.travel.resolve({ tag = 'gate' })
assert(ambiguous.resolved == false)
assert(ambiguous.reason == 'ambiguous_tag')
assert(#ambiguous.candidates == 2)
assert(ambiguous.candidates[1] == 5 and ambiguous.candidates[2] == 6)
assert(ambiguous.total_candidates == 2)
)lua"));
    }

    void exposesCompleteRoomMetadataWithoutFrontendChanges() {
        TravelGraph graph;
        buildGraph(&graph);
        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);

        QVERIFY(runLua(engine, R"lua(
local room = dr.travel.room(2)
assert(room.room_id == 2 and room.title == 'Room 2')
assert(room.extra_titles[1] == 'Bank at Night')
assert(room.descriptions[1] == 'A marble bank.')
assert(room.tags[1] == 'bank')
assert(room.tags[2] == 'meta:trashcan:waste bucket')
assert(type(room.generation) == 'number')
local missing, reason = dr.travel.room(99)
assert(missing == nil and reason == 'unknown_room')
)lua"));
    }

    void rejectsMalformedResolveArguments() {
        TravelGraph graph;
        buildGraph(&graph);
        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);

        QVERIFY(runLua(engine, R"lua(
local badBoth = select(2, pcall(function()
  return dr.travel.resolve({ room_id = 1, tag = 'bank' })
end))
assert(tostring(badBoth):find('exactly one'))

local badNeither = select(2, pcall(function()
  return dr.travel.resolve({})
end))
assert(tostring(badNeither):find('exactly one'))

local badType = select(2, pcall(function()
  return dr.travel.resolve({ room_id = 'two' })
end))
assert(tostring(badType):find('integer'))

local badArg = select(2, pcall(function()
  return dr.travel.resolve(7)
end))
assert(tostring(badArg):find('options table'))
)lua"));
    }

    void plansBoundedRoutesWithCostsProvenanceAndUnsupportedCount() {
        TravelGraph graph;
        buildGraph(&graph);
        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);

        QVERIFY(runLua(engine, R"lua(
local route = dr.travel.route({ from = 1, to = 3 })
assert(route.ok == true)
assert(route.reason == 'route_found')
assert(route.step_count == 2)
assert(route.steps_truncated == false)
assert(route.unsupported_steps == 0)
assert(route.total_cost_ms == 5200)

local first = route.steps[1]
assert(first.from == 1 and first.to == 2)
assert(first.kind == 'direction' and first.direction == 'north')
assert(first.cost_ms == 200 and first.cost_provenance == 'measured')

local second = route.steps[2]
assert(second.kind == 'go' and second.text == 'door')
assert(second.cost_provenance == 'estimated')

-- Quarantined edges are evidence, not routes (live 2026-08-13): the
-- only path to 5 crosses one, so 5 is unreachable for planning.
local benched = dr.travel.route({ from = 1, to = 5 })
assert(benched.ok == false and benched.reason == 'unreachable')

local same = dr.travel.route({ from = 2, to = 2 })
assert(same.ok == true and same.reason == 'already_at_destination')
assert(same.step_count == 0)

local unreachable = dr.travel.route({ from = 5, to = 1 })
assert(unreachable.ok == false and unreachable.reason == 'unreachable')

local badStart = dr.travel.route({ from = 77, to = 1 })
assert(badStart.ok == false and badStart.reason == 'unknown_start_room')
)lua"));
    }

    void reportsUnavailableWithoutAGraphAndBoundsArguments() {
        SessionState state;
        LuaEngine engine(nullptr, &state);

        QVERIFY(runLua(engine, R"lua(
local value, reason = dr.travel.resolve({ room_id = 1 })
assert(value == nil and reason == 'unavailable')
local searched, searchReason = dr.travel.search({ text = 'bank' })
assert(searched == nil and searchReason == 'unavailable')
local route, routeReason = dr.travel.route({ from = 1, to = 2 })
assert(route == nil and routeReason == 'unavailable')
local go, goReason = dr.travel.start({ room_id = 1 })
assert(go == nil and goReason == 'unavailable')
local st, stReason = dr.travel.status()
assert(st == nil and stReason == 'unavailable')
local cancelled, cancelReason = dr.travel.cancel()
assert(cancelled == nil and cancelReason == 'unavailable')
)lua"));
    }

    // Distance-ranked text search over the pack's community vocabulary:
    // tags before title substrings, session-observed default start room,
    // strict result reads per the 2026-08-13 discipline.
    void searchesDestinationsThroughLua() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        session.setSessionState(&state);
        // An idle conductor may still remember the instanced room from the
        // preceding activity.  Implicit search must rank from SessionState,
        // never from that stale private cursor.
        session.onRoomNumber(QStringLiteral("2175000"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
local found = dr.travel.search({ text = 'bank', from = 1 })
assert(found.ok == true and found.reason == 'matched')
assert(found.total_match_count == 1)
assert(#found.candidates == 1)
local best = found.candidates[1]
assert(best.room_id == 2 and best.matched_tag == 'bank')
assert(best.matched == 'tag')
assert(best.reachable == true and best.total_cost_ms == 200)
assert(best.step_count == 1)

local implicit = dr.travel.search({ text = 'bank' })
assert(implicit.ok == true and implicit.candidates[1].room_id == 2)
assert(implicit.candidates[1].reachable == true and
       implicit.candidates[1].total_cost_ms == 200)

local rooms = dr.travel.search({ text = 'Room', limit = 6 })
assert(rooms.ok == true and rooms.total_match_count == 6)
assert(rooms.candidates[1].room_id == 1 and rooms.candidates[1].total_cost_ms == 0)
assert(rooms.candidates[1].matched == 'title')
local last = rooms.candidates[#rooms.candidates]
assert(last.reachable == false and last.total_cost_ms == nil)
assert(last.step_count == nil)

local ok, err = pcall(function() return found.candidats end)
assert(not ok and string.find(tostring(err), "unknown field 'candidats'", 1, true),
       tostring(err))

local none = dr.travel.search({ text = 'nowhere' })
assert(none.ok == false and none.reason == 'no_matches')
)lua"));
    }

    // The live gate's probe scripts are data files in the tooling tree
    // (single source with travel_live_validation.rb). EXECUTE them here
    // against the offline engine so a probe that reads a nonexistent
    // field or asserts a wrong shape fails in this suite, not during a
    // supervised login. (A dr.state().room_number nil read cost four
    // live runs on 2026-08-13; text-only checks cannot catch that.)
    void executesLiveGateProbeSourcesOffline() {
        const QDir toolingLua = QFileInfo(QString::fromUtf8(__FILE__))
            .absoluteDir().filePath(QStringLiteral(
                "../../graydr-engine-lab-tooling/lua"));
        const auto loadProbe = [&toolingLua](const char* name) {
            QFile file(toolingLua.filePath(QString::fromUtf8(name)));
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                return QString();
            QString source = QString::fromUtf8(file.readAll());
            source.replace(QStringLiteral("__TRAVEL_DESTINATION__"),
                           QStringLiteral("2"));
            return source;
        };

        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        state.setRoomTitle(QStringLiteral("[Room 1]"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        // run() also returns true for a script parked on a wait, so require
        // each probe's dr.log marker: a probe stuck polling (the 2026-08-13
        // failure shape) emits nothing and fails here directly.
        QStringList output;
        connect(&engine, &LuaEngine::scriptOutput,
                [&output](QString text) { output.append(text); });

        const QString readiness = loadProbe("travel-readiness.lua");
        QVERIFY2(!readiness.isEmpty(), "travel-readiness.lua was not found");
        QString error;
        QVERIFY2(engine.run(readiness, &error), qPrintable(error));
        QVERIFY2(!output.filter(QStringLiteral("LIVE|travel|ready")).isEmpty(),
                 "readiness probe did not complete (no LIVE|travel|ready line)");

        const QString start = loadProbe("travel-start.lua");
        QVERIFY2(!start.isEmpty(), "travel-start.lua was not found");
        QVERIFY2(engine.run(start, &error), qPrintable(error));

        const QString status = loadProbe("travel-status.lua");
        QVERIFY2(!status.isEmpty(), "travel-status.lua was not found");
        QVERIFY2(engine.run(status, &error), qPrintable(error));

        const QString cancel = loadProbe("travel-cancel.lua");
        QVERIFY2(!cancel.isEmpty(), "travel-cancel.lua was not found");
        QVERIFY2(engine.run(cancel, &error), qPrintable(error));

        QVERIFY(!output.filter(QStringLiteral("LIVE|travel|start")).isEmpty());
        QVERIFY(!output.filter(QStringLiteral("LIVE|travel|status")).isEmpty());
        QVERIFY(!output.filter(QStringLiteral("LIVE|travel|cancel")).isEmpty());
    }

    void startsTravelsAndReportsStatusThroughTheMovementCall() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
local refused = dr.travel.start({ room_id = 99 })
assert(refused.started == false and refused.reason == 'unresolved')

local began = dr.travel.start({ room_id = 2 })
assert(began.started == true)
assert(began.reason == 'started')
assert(began.destination == 2)
assert(began.step_count == 1)

local busy = dr.travel.start({ room_id = 3 })
assert(busy.started == false and busy.reason == 'busy')

local progress = dr.travel.status()
assert(progress.active == true)
assert(progress.reason == 'in_progress')
assert(progress.total_steps == 1 and progress.completed_steps == 0)
assert(progress.destination == 2)
)lua"));

        // Classified game text surfaces in the Lua status projection.
        session.setResponseClassifier([](const QString& line) {
            TravelResponseMatch match;
            if (line.contains(QStringLiteral("type ahead"))) {
                match.matched = true;
                match.category = TravelResponseCategory::Typeahead;
                match.recovery = TravelResponseRecovery::PauseRetry;
                match.matchedText = QStringLiteral("type ahead");
            }
            return match;
        });
        session.onGameLine(
            QStringLiteral("Sorry, you may only type ahead 2 commands."));
        QVERIFY(runLua(engine, R"lua(
local seen = dr.travel.status()
assert(seen.response_category == 'typeahead')
assert(seen.response_recovery == 'pause_retry')
assert(seen.response_text == 'type ahead')
)lua"));

        // The movement command reached the dispatcher; feed arrival.
        QCOMPARE(owner.commands, QStringList{QStringLiteral("north")});
        session.onTransactionFinished(1);
        session.onRoomNumber(QStringLiteral("2"));

        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false)
assert(done.ok == true)
assert(done.reason == 'arrived')
assert(done.completed_steps == 1)
assert(done.verified_arrivals == 1)

local idleCancel = dr.travel.cancel()
assert(idleCancel == false)

local again = dr.travel.start({ room_id = 3 })
assert(again.started == true)
local cancelled = dr.travel.cancel()
assert(cancelled == true)
local after = dr.travel.status()
assert(after.active == false and after.reason == 'cancelled')
)lua"));
    }
    // The go2 hand-off: a room id read from a search result must be
    // accepted verbatim by dr.travel.start. Caught live 2026-08-13 —
    // search results crossed a JSON double and arrived as Lua floats,
    // which the strict integer option check refused.
    void startsTravelFromASearchResultRoomId() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
local found = dr.travel.search({ text = 'bank', limit = 10 })
assert(found.ok == true)
local best = found.candidates[1]
assert(best.room_id == 2)
assert(math.type(best.room_id) == 'integer',
       'search room_id must be a Lua integer, got ' ..
       tostring(math.type(best.room_id)))

local began = dr.travel.start({ room_id = best.room_id })
assert(began.started == true, 'start refused a search room_id: ' ..
       tostring(began.reason))
assert(began.destination == 2)
assert(dr.travel.cancel() == true)

-- Synthetic keys (bit 52) are the live 2026-08-13 failure: they must
-- cross into Lua bit-for-bit and be accepted back by start.
local giant = dr.travel.search({ text = 'vault', limit = 10 })
assert(giant.ok == true)
local vault = giant.candidates[1]
assert(vault.room_id == 0x10000000000123,
       'synthetic key corrupted in transit: ' .. tostring(vault.room_id))
assert(math.type(vault.room_id) == 'integer')
local walked = dr.travel.start({ room_id = vault.room_id })
assert(walked.started == true, 'start refused a synthetic room_id: ' ..
       tostring(walked.reason))
)lua"));
    }

    // Conditioned crossings follow the configured traveler facts
    // (travel-conditions-model.md): unqualified characters see them as
    // unreachable; qualified characters route through them.
    void conditionedCrossingsFollowTravelerFacts() {
        TravelGraph graph;
        TravelRoom bridge;
        bridge.roomId = 1;
        bridge.title = QStringLiteral("Bridge");
        QVERIFY(graph.addRoom(bridge).accepted);
        TravelRoom vault;
        vault.roomId = 2;
        vault.title = QStringLiteral("Vault");
        vault.tags = QStringList{QStringLiteral("bank")};
        QVERIFY(graph.addRoom(vault).accepted);
        TravelAction climb;
        climb.kind = TravelActionKind::Climb;
        climb.text = QStringLiteral("city wall");
        TravelEdge wall;
        wall.fromRoomId = 1;
        wall.toRoomId = 2;
        wall.action = climb;
        wall.cost.ms = 100;
        wall.cost.provenance = TravelCostProvenance::Measured;
        TravelCondition athletics;
        athletics.kind = TravelConditionKind::FactAtLeast;
        athletics.key = QStringLiteral("athletics");
        athletics.value = QStringLiteral("100");
        wall.conditions.append(athletics);
        QVERIFY(graph.addEdge(wall).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        // No facts configured: the conditioned crossing is unusable.
        QVERIFY(runLua(engine, R"lua(
local found = dr.travel.search({ text = 'bank', limit = 5 })
assert(found.ok == true)
assert(found.candidates[1].reachable == false)
local refused = dr.travel.start({ room_id = 2 })
assert(refused.started == false and refused.reason == 'no_route')
)lua"));

        // Qualified facts: the same crossing serves.
        QHash<QString, QString> facts{
            {QStringLiteral("athletics"), QStringLiteral("520")}};
        auto provider = [facts]() { return facts; };
        engine.setTravelerFactsProvider(provider);
        session.setTravelerFactsProvider(provider);
        QVERIFY(runLua(engine, R"lua(
local found = dr.travel.search({ text = 'bank', limit = 5 })
assert(found.ok == true)
assert(found.candidates[1].reachable == true)
local began = dr.travel.start({ room_id = 2 })
assert(began.started == true, 'qualified start refused: ' ..
       tostring(began.reason))
)lua"));
    }

    // Facts the game exposes are DISCOVERED, never typed (user
    // directive 2026-08-13): parsed skill ranks become facts and
    // override configured values; configured facts survive for what the
    // game has not been probed for.
    void skillRanksBecomeTravelerFactsAutomatically() {
        SessionState state;
        SkillRecord athletics;
        athletics.name = QStringLiteral("Athletics");
        athletics.rank = 520;
        QVERIFY(state.upsertSkill(athletics, 1,
                                  QStringLiteral("parser")));
        SkillRecord twoWord;
        twoWord.name = QStringLiteral("Melee Mastery");
        twoWord.rank = 400;
        QVERIFY(state.upsertSkill(twoWord, 2, QStringLiteral("parser")));
        state.setCharacterIdentity(QStringLiteral("Elf"),
                                   QStringLiteral("Thief"));

        QHash<QString, QString> configured{
            {QStringLiteral("athletics"), QStringLiteral("1")},
            {QStringLiteral("citizenship"), QStringLiteral("Ilithi")}};
        const QHash<QString, QString> facts =
            TravelSession::travelerFactsFromState(state, configured);
        QCOMPARE(facts.value(QStringLiteral("athletics")),
                 QStringLiteral("520"));
        QCOMPARE(facts.value(QStringLiteral("melee_mastery")),
                 QStringLiteral("400"));
        QCOMPARE(facts.value(QStringLiteral("citizenship")),
                 QStringLiteral("Ilithi"));
        QCOMPARE(facts.value(QStringLiteral("guild")),
                 QStringLiteral("Thief"));
        QVERIFY(!TravelSession::travelerFactsFromState(SessionState(), {})
                     .contains(QStringLiteral("guild")));
    }

    void sharedWalkWaitsForObservedSkillsBeforePlanning() {
        const QString path = QFINDTESTDATA(
            "../deploy/common/scripts/lib/30-travel.lua");
        QVERIFY2(!path.isEmpty(), "30-travel.lua fixture is missing");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray source = file.readAll();
        QVERIFY(source.contains("dr.skills.ensure()"));
        QVERIFY(source.contains("skill snapshot unavailable"));
    }

    void sharedWalkWaitsForProjectedRoomStateAfterNativeArrival() {
        const QString path = QFINDTESTDATA(
            "../deploy/common/scripts/lib/30-travel.lua");
        QVERIFY2(!path.isEmpty(), "30-travel.lua fixture is missing");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));

        QByteArray script = R"lua(
local observed_room = 1
local wait_calls = 0
dr.skills = nil
dr.travel.start = function(options)
  assert(options.room_id == 2)
  return { started = true, reason = "started" }
end
dr.travel.status = function()
  return { active = false, reason = "arrived" }
end
dr.state = function()
  return { room = { number = tostring(observed_room) } }
end
dr.field = function(path) return dr.state()[path] end
dr.wait_ms = function(milliseconds)
  assert(milliseconds == 25)
  wait_calls = wait_calls + 1
  observed_room = 2
end
)lua";
        script.append(file.readAll());
        script.append(R"lua(
local ok, why = dr.travel.walk_to(2, "forge")
assert(ok == true, tostring(why))
assert(wait_calls == 1)
)lua");

        SessionState state;
        LuaEngine engine(nullptr, &state);
        QVERIFY(runLua(engine, script.constData()));
    }

    // End to end: a route whose step is a crossing procedure — the
    // walker runs the gate exchange and travel arrives, with the
    // play-by-play emitted as it happens.
    void routesThroughACrossingProcedureEdge() {
        GrayEngine::CrossingProcedureCatalog catalog;
        const char* yaml =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: shard-gate\n"
            "    fare: { currency: kronars, copper: 35, exchange: { spend: \"1 silver dok\", minimum_copper: 100, withdraw: \"1 silver dok\" } }\n"
            "    steps:\n"
            "      - send: \"go gate\"\n"
            "      - expect:\n"
            "          - { kind: prefix, text: \"You pass\", outcome: proceed }\n"
            "          - { kind: fragment, text: \"Sorry, you're not a citizen\", outcome: unavailable, reason: citizenship }\n"
            "      - arrive: {}\n";
        const auto loaded =
            catalog.loadBytes(QByteArray(yaml), QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));

        TravelGraph graph;
        TravelRoom bridge;
        bridge.roomId = 1;
        bridge.title = QStringLiteral("Bridge");
        QVERIFY(graph.addRoom(bridge).accepted);
        TravelRoom gates;
        gates.roomId = 2;
        gates.title = QStringLiteral("Gates");
        QVERIFY(graph.addRoom(gates).accepted);
        TravelEdge crossing;
        crossing.fromRoomId = 1;
        crossing.toRoomId = 2;
        crossing.action.kind = TravelActionKind::Procedure;
        crossing.action.text = QStringLiteral("shard-gate");
        crossing.cost.ms = 400;
        crossing.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(crossing).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setCrossingCatalog(&catalog);
        session.onRoomNumber(QStringLiteral("1"));
        QStringList notes;
        connect(&session, &TravelSession::crossingNote,
                [&notes](QString note) { notes.append(note); });

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        // The planned route names its crossing procedures and the fares
        // among them (2026-09-16), so the walk scripts can settle a toll
        // before the first step. The plain 'direction' graph elsewhere in
        // this file reports empty lists.
        QVERIFY(runLua(engine, R"lua(
local plan = dr.travel.route({ from = 1, to = 2 })
assert(plan.ok == true and plan.step_count == 1)
assert(#plan.procedures == 1 and plan.procedures[1] == 'shard-gate',
       'procedures: ' .. tostring(#plan.procedures))
assert(#plan.fares == 1, 'fares: ' .. tostring(#plan.fares))
local fare = plan.fares[1]
assert(fare.procedure == 'shard-gate' and fare.from == 1 and fare.to == 2)
assert(fare.currency == 'kronars' and fare.copper == 35 and fare.round_trip == true)
assert(fare.exchange.spend == '1 silver dok' and fare.exchange.minimum_copper == 100
       and fare.exchange.withdraw == '1 silver dok')
local same = dr.travel.route({ from = 2, to = 2 })
assert(#same.procedures == 0 and #same.fares == 0)
)lua"));

        QVERIFY(runLua(engine, R"lua(
local began = dr.travel.start({ room_id = 2 })
assert(began.started == true, 'crossing edge refused: ' ..
       tostring(began.reason))
)lua"));
        QCOMPARE(owner.commands, QStringList{QStringLiteral("go gate")});
        session.onGameLine(QStringLiteral(
            "You pass by the sharp gaze of the Sentinel guard who is "
            "guarding the city gate."));
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false)
assert(done.ok == true and done.reason == 'arrived')
assert(done.verified_arrivals == 1)
)lua"));
        QVERIFY(notes.join(QStringLiteral("\n"))
                    .contains(QStringLiteral("sent: go gate")));

        // The refusal path surfaces as a typed stop, not a timeout.
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(runLua(engine, R"lua(
local again = dr.travel.start({ room_id = 2 })
assert(again.started == true)
)lua"));
        session.onGameLine(QStringLiteral(
            "The Sentinel Esharis eventually frowns.  \"Sorry, you're "
            "not a citizen.  I can't let you through.\""));
        QVERIFY(runLua(engine, R"lua(
local stopped = dr.travel.status()
assert(stopped.active == false)
assert(stopped.reason == 'crossing_unavailable',
       'reason was ' .. tostring(stopped.reason))
)lua"));
    }

    // Live 2026-08-14 (segoltha ferry): the docking line satisfies the
    // arrive step while the character is still aboard — the game's
    // auto-disembark pushes the dock room a beat LATER. An off-route
    // judgment at that moment must be held (one arrive-timeout) until
    // the disembark push lands; only a genuinely different room, or the
    // timeout, ends the run wrong_room.
    void autoDisembarkGraceHoldsOffRouteJudgment() {
        GrayEngine::CrossingProcedureCatalog catalog;
        const char* yaml =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: test-ferry\n"
            "    steps:\n"
            "      - send: \"go ferry\"\n"
            "      - wait_for:\n"
            "          any:\n"
            "            - { kind: fragment, text: \"ties the ferry off\" }\n"
            "          timeout_ms: 60000\n"
            "      - arrive: { timeout_ms: 5000, auto_disembark: true, manual_exit: \"go dock\" }\n";
        const auto loaded =
            catalog.loadBytes(QByteArray(yaml), QStringLiteral("inline"));
        QVERIFY2(loaded.ok, qPrintable(loaded.diagnostic));

        TravelGraph graph;
        for (qint64 id : {qint64(1), qint64(2), qint64(9)}) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Room %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelEdge ferry;
        ferry.fromRoomId = 1;
        ferry.toRoomId = 2;
        ferry.action.kind = TravelActionKind::Procedure;
        ferry.action.text = QStringLiteral("test-ferry");
        ferry.cost.ms = 400;
        ferry.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(ferry).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setCrossingCatalog(&catalog);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        // Boarding pushes the ferry's own room (9, off-route); the
        // docking line then completes the arrive step immediately via
        // the pending room change — exactly the live sequence.
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 2 }).started == true)
)lua"));
        QVERIFY(owner.commands.contains(QStringLiteral("go ferry")));
        session.onRoomNumber(QStringLiteral("9"));
        session.onGameLine(QStringLiteral(
            "The ferry reaches the dock and its crew ties the ferry off."));
        // Success was judged aboard: travel must still be RUNNING
        // (grace), not stopped wrong_room.
        QVERIFY(runLua(engine, R"lua(
local held = dr.travel.status()
assert(held.active == true,
       'grace did not hold: ' .. tostring(held.reason))
)lua"));
        // The auto-disembark push lands: verified arrival.
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false)
assert(done.ok == true and done.reason == 'arrived')
assert(done.verified_arrivals == 1)
)lua"));

        // Second ride: no disembark push ever arrives — the grace
        // expires at the arrive timeout and the run ends wrong_room.
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 2 }).started == true)
)lua"));
        session.onRoomNumber(QStringLiteral("9"));
        session.onGameLine(QStringLiteral(
            "The ferry reaches the dock and its crew ties the ferry off."));
        session.tick(6000);
        QVERIFY(runLua(engine, R"lua(
local expired = dr.travel.status()
assert(expired.active == false)
assert(expired.reason == 'wrong_room',
       'reason was ' .. tostring(expired.reason))
)lua"));
    }

    // After a refusal the session routes around the crossing: the next
    // start takes the long way instead of knocking again.
    void refusedCrossingsAreRoutedAroundOnRetry() {
        GrayEngine::CrossingProcedureCatalog catalog;
        const char* yaml =
            "schema_version: 1\n"
            "procedures:\n"
            "  - name: shard-gate\n"
            "    steps:\n"
            "      - send: \"go gate\"\n"
            "      - expect:\n"
            "          - { kind: fragment, text: \"Sorry, you're not a citizen\", outcome: unavailable, reason: citizenship }\n"
            "      - arrive: {}\n";
        QVERIFY(catalog.loadBytes(QByteArray(yaml),
                                  QStringLiteral("inline")).ok);

        TravelGraph graph;
        for (qint64 id = 1; id <= 3; ++id) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Room %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        TravelEdge gate;
        gate.fromRoomId = 1;
        gate.toRoomId = 2;
        gate.action.kind = TravelActionKind::Procedure;
        gate.action.text = QStringLiteral("shard-gate");
        gate.cost.ms = 400;
        gate.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(gate).accepted);
        const auto direction = [](TravelDirection value) {
            TravelAction action;
            action.kind = TravelActionKind::Direction;
            action.direction = value;
            return action;
        };
        TravelEdge detourOut;
        detourOut.fromRoomId = 1;
        detourOut.toRoomId = 3;
        detourOut.action = direction(TravelDirection::East);
        detourOut.cost.ms = 2000;
        detourOut.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(detourOut).accepted);
        TravelEdge detourIn;
        detourIn.fromRoomId = 3;
        detourIn.toRoomId = 2;
        detourIn.action = direction(TravelDirection::North);
        detourIn.cost.ms = 2000;
        detourIn.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(detourIn).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setCrossingCatalog(&catalog);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        // First attempt: gate is cheapest; it refuses.
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 2 }).started == true)
)lua"));
        QCOMPARE(owner.commands, QStringList{QStringLiteral("go gate")});
        session.onGameLine(QStringLiteral(
            "The Sentinel Esharis eventually frowns.  \"Sorry, you're "
            "not a citizen.  I can't let you through.\""));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.status().reason == 'crossing_unavailable')
)lua"));

        // Second attempt: the refused crossing is off the table; the
        // route goes the long way.
        QVERIFY(runLua(engine, R"lua(
local retry = dr.travel.start({ room_id = 2 })
assert(retry.started == true, 'retry refused: ' .. tostring(retry.reason))
assert(retry.step_count == 2)
)lua"));
        QCOMPARE(owner.commands.last(), QStringLiteral("east"));
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomNumber(QStringLiteral("2"));
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false and done.reason == 'arrived')
)lua"));
    }

    // The agreed burst design (2026-08-14): sliding window of
    // typeahead-many unconfirmed moves across roundtime-free steps;
    // every confirmed room frees a slot; the window always drains
    // before a step that can generate roundtime; stalled confirmations
    // stop travel for a re-plan.
    void burstWalkingSlidesTheWindowAndStopsAtRoundtimeSteps() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Road %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        const auto northEdge = [&graph](qint64 from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action.kind = TravelActionKind::Direction;
            edge.action.direction = TravelDirection::North;
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        };
        northEdge(1);
        northEdge(2);
        northEdge(3);
        northEdge(4);
        TravelEdge climb;
        climb.fromRoomId = 5;
        climb.toRoomId = 6;
        climb.action.kind = TravelActionKind::Climb;
        climb.action.text = QStringLiteral("wall");
        climb.cost.ms = 200;
        climb.cost.provenance = TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(climb).accepted);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("3")}};
        });
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 6 }).started == true)
)lua"));
        // go2's first_move rule (user, 2026-08-14): move one ALWAYS runs
        // solo so a dirty start draws its complaint before any burst.
        QCOMPARE(owner.commands.size(), 1);
        // The solo first step confirms on room identity; only then does
        // the window of 3 open.
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.commands.size(), 4);
        // A re-push of the room we are leaving frees no burst slot.
        session.onRoomPushCompleted(QStringLiteral("2"));
        QCOMPARE(owner.commands.size(), 4);
        // Rooms confirm in order; the climb is NOT in the burst — the
        // window drains, THEN it goes alone through the careful path.
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        QCOMPARE(owner.commands.size(), 4);
        session.onRoomNumber(QStringLiteral("5"));
        session.onRoomPushCompleted(QStringLiteral("5"));
        QCOMPARE(owner.commands.size(), 5);
        QCOMPARE(owner.commands.last(), QStringLiteral("climb wall"));
        session.onRoomNumber(QStringLiteral("6"));
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false and done.reason == 'arrived',
       'reason was ' .. tostring(done.reason))
assert(done.verified_arrivals == 5)
)lua"));

        // Stalled confirmations mid-burst end the trip with a typed
        // timeout instead of walking blind (first step confirms, the
        // window opens, then everything goes quiet).
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 5 }).started == true)
)lua"));
        session.onRoomNumber(QStringLiteral("2"));
        // The first tick after a confirmed room is not charged to the
        // moves just sent (Croflux 2026-09-22: a game freeze plus one
        // packet of rooms read as "stalled" 3 ms after sending), so the
        // stall clock only starts on the tick after it.
        session.tick(3000);
        session.tick(3000);
        QVERIFY(runLua(engine, R"lua(
local stalled = dr.travel.status()
assert(stalled.active == false and stalled.reason == 'timeout',
       'reason was ' .. tostring(stalled.reason))
)lua"));

        // Bunched rooms (live-proven 2026-08-14): two rooms arrive in
        // one network chunk, so their room-number updates outrun the
        // first push's delivery. Confirmation must use the identity
        // stamped ON the push, never the separately-delivered number —
        // pairing with the number here would read room 3 while the
        // push belongs to room 2 and desync the walk.
        session.onRoomNumber(QStringLiteral("1"));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 4 }).started == true)
)lua"));
        session.onRoomNumber(QStringLiteral("2"));
        session.onRoomNumber(QStringLiteral("3")); // number runs ahead
        session.onRoomPushCompleted(QStringLiteral("2"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        QVERIFY(runLua(engine, R"lua(
local bunched = dr.travel.status()
assert(bunched.active == false and bunched.reason == 'arrived',
       'reason was ' .. tostring(bunched.reason))
assert(bunched.verified_arrivals == 3,
       'verified was ' .. tostring(bunched.verified_arrivals))
)lua"));
    }

    // A typeahead rejection DROPS the newest send at the game's gate —
    // it never enters the queue and never confirms. The walker must
    // rewind and re-send that move under the lowered window instead of
    // believing the character is one room ahead (live-hit 2026-08-16 on
    // Braxa, whose account allows 1 typed-ahead command: every walk
    // died on "You can't go there" one step after the Sorry line).
    void typeaheadRejectionResendsTheDroppedMove() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Road %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        const auto northEdge = [&graph](qint64 from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action.kind = TravelActionKind::Direction;
            edge.action.direction = TravelDirection::North;
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        };
        northEdge(1);
        northEdge(2);
        northEdge(3);
        northEdge(4);
        northEdge(5);

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("3")}};
        });
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 6 }).started == true)
)lua"));
        QCOMPARE(owner.commands.size(), 1);  // solo first move
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.commands.size(), 5);  // processing + 3 typed ahead
        // The game refuses the newest queued move and drops it.
        session.onGameLine(QStringLiteral(
            "Sorry, you may only type ahead 2 commands."));
        // No instant re-send: the processing move plus two legitimately
        // queued moves fill the newly lowered total window of 3.
        QCOMPARE(owner.commands.size(), 5);
        // A confirmed room frees a slot; the dropped move goes again.
        session.onRoomNumber(QStringLiteral("3"));
        session.onRoomPushCompleted(QStringLiteral("3"));
        QCOMPARE(owner.commands.size(), 6);
        QCOMPARE(owner.commands.last(), QStringLiteral("north"));
        session.onRoomNumber(QStringLiteral("4"));
        session.onRoomPushCompleted(QStringLiteral("4"));
        session.onRoomNumber(QStringLiteral("5"));
        session.onRoomPushCompleted(QStringLiteral("5"));
        session.onRoomNumber(QStringLiteral("6"));
        session.onRoomPushCompleted(QStringLiteral("6"));
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false and done.reason == 'arrived',
       'reason was ' .. tostring(done.reason))
)lua"));
    }

    // An item-at-feet refusal on move two or later, i.e. inside the burst
    // window: the game refuses the oldest unconfirmed move AND every
    // queued move behind it, so the walker rewinds, cancels the dead
    // window, stows, and re-sends on the spot — no stall timeout, no
    // re-plan (live 2026-09-01: Brachius, walk after a reconnect with a
    // thrown club at his feet, lost the whole stall timeout before a
    // re-plan's solo first move handled the same line; go2 handles it
    // at any move).
    void itemAtFeetMidBurstStowsAndResendsWithoutTimeout() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Road %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from <= 5; ++from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action.kind = TravelActionKind::Direction;
            edge.action.direction = TravelDirection::North;
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(recoveryClassifier);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("3")}};
        });
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 6 }).started == true)
)lua"));
        QCOMPARE(owner.commands.size(), 1);  // solo first move
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.commands.size(), 5);  // processing + 3 typed ahead
        const QString refusal = QStringLiteral(
            "You notice a steel sword at your feet, and do not wish to "
            "leave it behind!");
        session.onGameLine(refusal);
        // Handled on the spot: the stow goes out at once.
        QCOMPARE(owner.commands.size(), 6);
        QCOMPARE(owner.commands.last(), QStringLiteral("stow feet"));
        // The later queued moves draw the same refusal; they belong to
        // the recovery already in progress and must not count as a
        // failed stow.
        session.onGameLine(refusal);
        session.onGameLine(refusal);
        session.onGameLine(refusal);
        QCOMPARE(owner.commands.size(), 6);
        session.onTransactionFinished(6);  // stow feet answered
        session.tick(1000);                // re-send delay
        // The refused move goes again first, and the window refills
        // behind it exactly as after any confirmed room.
        QCOMPARE(owner.commands.size(), 10);
        QCOMPARE(owner.commands.at(6), QStringLiteral("north"));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.status().active == true)
)lua"));
        for (int room = 3; room <= 6; ++room) {
            session.onRoomNumber(QString::number(room));
            session.onRoomPushCompleted(QString::number(room));
        }
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false and done.reason == 'arrived',
       'reason was ' .. tostring(done.reason))
)lua"));
    }

    // Live 2026-09-09 (Alaint, walking home from Noladet Ala right after
    // a hunt): the window fired "north, north, up, up, up"; the two
    // norths drew "You're still recovering from your recent cast" and
    // the three ups "You can't go there" (still in the first room). The
    // walk sat out the stall timeout and re-planned. Now: the state wait
    // cancels the window, the stale rejections are ignored, and the
    // rewound move goes again after the wait.
    void stateWaitMidBurstWaitsAndResendsWithoutTimeout() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id) {
            TravelRoom room;
            room.roomId = id;
            room.title = QStringLiteral("Road %1").arg(id);
            QVERIFY(graph.addRoom(room).accepted);
        }
        for (qint64 from = 1; from <= 5; ++from) {
            TravelEdge edge;
            edge.fromRoomId = from;
            edge.toRoomId = from + 1;
            edge.action.kind = TravelActionKind::Direction;
            edge.action.direction = TravelDirection::North;
            edge.cost.ms = 200;
            edge.cost.provenance = TravelCostProvenance::Measured;
            QVERIFY(graph.addEdge(edge).accepted);
        }

        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(recoveryClassifier);
        session.setTravelerFactsProvider([]() {
            return QHash<QString, QString>{
                {QStringLiteral("typeahead"), QStringLiteral("3")}};
        });
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 6 }).started == true)
)lua"));
        QCOMPARE(owner.commands.size(), 1);  // solo first move
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.commands.size(), 5);  // processing + 3 typed ahead
        const QString recovering = QStringLiteral(
            "You're still recovering from your recent cast.");
        session.onGameLine(recovering);
        session.onGameLine(recovering);
        session.onGameLine(QStringLiteral("You can't go there."));
        session.onGameLine(QStringLiteral("You can't go there."));
        session.onGameLine(QStringLiteral("You can't go there."));
        // Nothing new goes out during the wait, and the stale
        // rejections must not fail the step.
        QCOMPARE(owner.commands.size(), 5);
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.status().active == true)
)lua"));
        session.tick(2000);  // the state wait
        // The refused move goes again first, and the window refills
        // behind it exactly as after any confirmed room.
        QCOMPARE(owner.commands.size(), 9);
        QCOMPARE(owner.commands.at(5), QStringLiteral("north"));
        for (int room = 3; room <= 6; ++room) {
            session.onRoomNumber(QString::number(room));
            session.onRoomPushCompleted(QString::number(room));
        }
        QVERIFY(runLua(engine, R"lua(
local done = dr.travel.status()
assert(done.active == false and done.reason == 'arrived',
       'reason was ' .. tostring(done.reason))
)lua"));
    }

    // Shared classifier over the key recovery categories (the real texts
    // live in travel-responses.yaml; the unit tests stay hermetic).
    static TravelResponseMatch recoveryClassifier(const QString& line) {
        TravelResponseMatch match;
        const auto matchAs = [&match](TravelResponseCategory category) {
            match.matched = true;
            match.category = category;
        };
        if (line.startsWith(QStringLiteral("You're still recovering")))
            matchAs(TravelResponseCategory::StateWait);
        else if (line == QStringLiteral("You can't go there."))
            matchAs(TravelResponseCategory::HardFailure);
        else if (line.startsWith(QStringLiteral("You are engaged to ")))
            matchAs(TravelResponseCategory::Engaged);
        else if (line.startsWith(QStringLiteral("You retreat back to ")))
            matchAs(TravelResponseCategory::RetreatProgress);
        else if (line == QStringLiteral("You retreat from combat."))
            matchAs(TravelResponseCategory::RetreatComplete);
        else if (line.contains(QStringLiteral("stand up first")))
            matchAs(TravelResponseCategory::StandRequired);
        else if (line.contains(QStringLiteral(
                     "at your feet, and do not wish to leave it behind")))
            matchAs(TravelResponseCategory::ItemAtFeet);
        else if (line.contains(QStringLiteral("seems to be closed.")))
            matchAs(TravelResponseCategory::ClosedEntrance);
        return match;
    }

    // The Lich move() repertoire, executed natively (user decision
    // 2026-08-14): a complaint performs its remedy and re-sends the
    // move; the closed door is opened exactly once, then the edge fails
    // so the planner routes around it.
    void complaintsRecoverAndResendTheMove() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(recoveryClassifier);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 3 }).started == true)
)lua"));
        QCOMPARE(owner.commands, QStringList{QStringLiteral("north")});
        // Engaged: retreat until an escape response, then re-send the move.
        session.onGameLine(QStringLiteral(
            "You are engaged to a fledgling forest gryphon at pole "
            "weapon range!"));
        QCOMPARE(owner.commands,
                 (QStringList{QStringLiteral("north"),
                              QStringLiteral("retreat")}));
        session.onGameLine(QStringLiteral("You retreat back to pole range."));
        session.onTransactionFinished(2);
        QCOMPARE(owner.commands.size(), 3);
        QCOMPARE(owner.commands.last(), QStringLiteral("retreat"));
        session.onGameLine(QStringLiteral("You retreat from combat."));
        session.onTransactionFinished(3);
        QCOMPARE(owner.commands.last(), QStringLiteral("north"));
        // Sitting: stand, then re-send after a settle pause.
        session.onGameLine(QStringLiteral(
            "You will have to stand up first."));
        QCOMPARE(owner.commands.last(), QStringLiteral("stand"));
        session.onTransactionFinished(5);
        session.tick(500);
        QCOMPARE(owner.commands.last(), QStringLiteral("north"));
        session.onRoomNumber(QStringLiteral("2"));
        QCOMPARE(owner.commands.last(), QStringLiteral("go door"));
        // Closed door: opened once (verb rewritten), move re-sent...
        session.onGameLine(QStringLiteral(
            "The door seems to be closed."));
        QCOMPARE(owner.commands.last(), QStringLiteral("open door"));
        session.onTransactionFinished(8);
        session.tick(500);
        QCOMPARE(owner.commands.last(), QStringLiteral("go door"));
        // ...but a second closed complaint fails the step. The first
        // command failure replans WITHOUT a bench (shifting exits,
        // 2026-08-15), and even once benched, the last-resort replan
        // re-offers a benched-only way rather than stranding the
        // character — so the retry still starts.
        session.onGameLine(QStringLiteral(
            "The door seems to be closed."));
        QVERIFY(runLua(engine, R"lua(
local stopped = dr.travel.status()
assert(stopped.active == false and stopped.reason == 'command_failure',
       'reason was ' .. tostring(stopped.reason))
local retry = dr.travel.start({ room_id = 3 })
assert(retry.started == true,
       'retry reason was ' .. tostring(retry.reason))
)lua"));
    }

    void packagedTravelEntrypointsRetryTimeouts() {
        const QStringList scripts{
            QStringLiteral("../deploy/common/scripts/go2.lua"),
            QStringLiteral("../deploy/common/scripts/haul-to-2014100.lua"),
            QStringLiteral("../deploy/common/scripts/haul-to-241002.lua")};
        for (const QString& relative : scripts) {
            const QString path = QFINDTESTDATA(relative);
            QVERIFY2(!path.isEmpty(), qPrintable(relative));
            QFile file(path);
            QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text),
                     qPrintable(path));
            const QString source = QString::fromUtf8(file.readAll());
            QVERIFY2(source.contains(
                         QStringLiteral("or status.reason == \"timeout\"")),
                     qPrintable(path));
        }
    }

    // The user's hard rule (2026-08-14): NEVER leave the room with
    // something at your feet. One stow attempt; if the complaint comes
    // back the walk stops dead rather than abandoning the item.
    void stowFeetFailureStopsDeadInsteadOfAbandoning() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.setResponseClassifier(recoveryClassifier);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 2 }).started == true)
)lua"));
        session.onGameLine(QStringLiteral(
            "You notice a steel sword at your feet, and do not wish to "
            "leave it behind!"));
        QCOMPARE(owner.commands.last(), QStringLiteral("stow feet"));
        session.onTransactionFinished(2);
        session.tick(1000);
        QCOMPARE(owner.commands.last(), QStringLiteral("north"));
        session.onGameLine(QStringLiteral(
            "You notice a steel sword at your feet, and do not wish to "
            "leave it behind!"));
        QVERIFY(runLua(engine, R"lua(
local stopped = dr.travel.status()
assert(stopped.active == false and stopped.reason == 'interrupted',
       'reason was ' .. tostring(stopped.reason))
assert(string.find(stopped.diagnostic, 'refusing') ~= nil,
       'diagnostic was ' .. tostring(stopped.diagnostic))
)lua"));
    }

    // Pre-flight from structured state (go2's shape, state-driven): dead
    // refuses the start outright; a seated character stands before the
    // first move.
    void preflightRefusesDeadAndStandsSeated() {
        TravelGraph graph;
        buildGraph(&graph);
        FakeCommandOwner owner;
        TravelSession session;
        session.setGraph(&graph);
        session.setCommandOwner(&owner);
        session.onRoomNumber(QStringLiteral("1"));

        SessionState state;
        state.setRoomNumber(QStringLiteral("1"));
        session.setSessionState(&state);
        LuaEngine engine(nullptr, &state);
        engine.setTravelGraph(&graph);
        engine.setTravelSession(&session);

        state.setStatus(QStringLiteral("IconDEAD"), QStringLiteral("y"));
        QVERIFY(runLua(engine, R"lua(
local began = dr.travel.start({ room_id = 2 })
assert(began.started == false and began.reason == 'dead',
       'reason was ' .. tostring(began.reason))
)lua"));
        QVERIFY(owner.commands.isEmpty());

        state.setStatus(QStringLiteral("IconDEAD"), QStringLiteral("n"));
        state.setStatus(QStringLiteral("IconSITTING"), QStringLiteral("y"));
        QVERIFY(runLua(engine, R"lua(
assert(dr.travel.start({ room_id = 2 }).started == true)
)lua"));
        QCOMPARE(owner.commands,
                 (QStringList{QStringLiteral("stand"),
                              QStringLiteral("north")}));
    }
};

QTEST_APPLESS_MAIN(EngineTravelLuaTest)

#include "tst_engine_travel_lua.moc"
