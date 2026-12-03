#include <QtTest/QtTest>

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

#include "enginesession.h"
#include "luaengine.h"
#include "luaexecutionguard.h"
#include "travelgraph.h"
#include "travelsession.h"
#include "workflowhub.h"

class EngineLuaSessionTest : public QObject {
    Q_OBJECT

private slots:
    // Typed-input routing end to end (accepted design 2026-08-13):
    // game text passes through, `.name` runs <scriptsRoot>/name.lua
    // with script_args, unknown names get the exact reply line, the
    // default promoted `go2` runs bare, and dr.wait_input claims the
    // next Manual line (match consumed, non-answer released to game).
    void routesTypedInputToScriptsAndClaims() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        const auto writeScript = [&scripts](const char* name,
                                            const char* source) {
            QFile file(scripts.filePath(QString::fromUtf8(name)));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write(source);
        };
        writeScript("argecho.lua",
                    "dr.log('args', table.concat(script_args, '+'))\n");
        writeScript("go2.lua",
                    "dr.log('walk', table.concat(script_args, '+'))\n");
        writeScript("chooser.lua",
                    "local line, reason = dr.wait_input('^[0-9]+$', 60000,"
                    " 'pick a number')\n"
                    "dr.log('picked', tostring(line), tostring(reason))\n");

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        session.notifyConnected();
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy toGame(&session, &GrayEngine::EngineSession::commandReady);

        // Ordinary game text reaches the game untouched.
        QVERIFY(session.submitCommand(QStringLiteral("look"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(toGame.count(), 1);
        QCOMPARE(toGame.takeLast().at(0).toString(), QStringLiteral("look"));

        // Unknown script: the exact reply, nothing to the game.
        QVERIFY(session.submitCommand(QStringLiteral(".missing"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(toGame.count(), 0);
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("script missing not found"));

        // Prefix form runs the script with its arguments.
        QVERIFY(session.submitCommand(QStringLiteral(".argecho one two"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("args\tone+two"));

        // The default promoted command runs bare, like a game verb.
        QVERIFY(session.submitCommand(QStringLiteral("go2 bank"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("walk\tbank"));
        QCOMPARE(toGame.count(), 0);

        // Input claim: a matching answer is consumed by the script.
        QVERIFY(session.submitCommand(QStringLiteral(".chooser"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("pick a number"));
        QVERIFY(session.submitCommand(QStringLiteral("7"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(toGame.count(), 0);
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("picked\t7\tnil"));

        // A non-answer releases the claim and continues to the game.
        QVERIFY(session.submitCommand(QStringLiteral(".chooser"),
                                      GrayEngine::CommandSource::Manual));
        output.clear();
        QVERIFY(session.submitCommand(QStringLiteral("north"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(toGame.count(), 1);
        QCOMPARE(toGame.takeLast().at(0).toString(),
                 QStringLiteral("north"));
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("picked\tnil\treleased"));
    }

    // .quit [cascade] [close] (user 2026-09-12): a logout request the host
    // acts on; cascade reaches every session in the process like .gka.
    void quitCommandRequestsLogoutAndOptionalWindowClose() {
        GrayEngine::EngineSession session;
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy quits(&session, &GrayEngine::EngineSession::quitRequested);

        QVERIFY(session.submitCommand(QStringLiteral(".quit"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(quits.count(), 1);
        QCOMPARE(quits.at(0).at(0).toBool(), false);

        QVERIFY(session.submitCommand(QStringLiteral(".quit close"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(quits.count(), 2);
        QCOMPARE(quits.at(1).at(0).toBool(), true);

        QVERIFY(session.submitCommand(QStringLiteral(".quit bogus"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(quits.count(), 2);
        QVERIFY(output.last().at(0).toString().contains(QStringLiteral("usage")));

        GrayEngine::EngineSession other;
        QSignalSpy otherQuits(&other, &GrayEngine::EngineSession::quitRequested);
        QVERIFY(session.submitCommand(QStringLiteral(".quit close cascade"),
                                      GrayEngine::CommandSource::Manual));
        QTRY_COMPARE_WITH_TIMEOUT(otherQuits.count(), 1, 1000);
        QCOMPARE(otherQuits.at(0).at(0).toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(quits.count(), 3, 1000);
        QCOMPARE(quits.at(2).at(0).toBool(), true);
    }

    void lichStyleKillCommandsRespectKillAllProtection() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        const auto writeScript = [&scripts](const char* name,
                                            const char* source) {
            QFile file(scripts.filePath(QString::fromUtf8(name)));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write(source);
        };
        writeScript("alpha.lua", "dr.wait_text('never-alpha')\n");
        writeScript("beta.lua", "dr.wait_text('never-beta')\n");
        writeScript("protected.lua",
                    "no_kill_all()\n"
                    "dr.wait_input('^yes$', 60000, 'protected-ready')\n");

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);

        // .k stops the most recently started script.
        QVERIFY(session.submitCommand(QStringLiteral(".alpha"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(session.submitCommand(QStringLiteral(".beta"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 2);
        QVERIFY(session.submitCommand(QStringLiteral(".k"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("alpha"));

        // Named kills use Lich's exact-name-then-prefix selection.
        QVERIFY(session.submitCommand(QStringLiteral(".beta"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(session.submitCommand(QStringLiteral(".k al"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("beta"));

        // .ka spares no_kill_all scripts; .kd remains the force escape hatch.
        QVERIFY(session.submitCommand(QStringLiteral(".protected"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(output.last().at(0).toString() == QStringLiteral("protected-ready"));
        QVERIFY(session.submitCommand(QStringLiteral(".ka"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("protected"));
        QVERIFY(session.submitCommand(QStringLiteral(".kd"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
    }

    void automaticAfkStartsOnceAndKeepsKillAllProtection() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile afk(scripts.filePath(QStringLiteral("afk.lua")));
        QVERIFY(afk.open(QIODevice::WriteOnly | QIODevice::Text));
        afk.write("no_kill_all()\n"
                  "dr.wait_text('never-afk')\n");
        afk.close();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        session.setAutomaticStartupScripts({QStringLiteral("afk")});

        session.notifyConnected();
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("afk"));

        // Repeated prompts call notifyConnected in the GUI. They must not
        // duplicate or resurrect an automatically started service.
        session.notifyConnected();
        QCOMPARE(session.runningScripts().size(), 1);
        QVERIFY(session.submitCommand(QStringLiteral(".ka"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 1);

        QVERIFY(session.submitCommand(QStringLiteral(".k afk"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
        session.notifyConnected();
        QVERIFY(!session.scriptRunning());

        // A new connection is a new startup boundary.
        session.notifyDisconnected();
        session.notifyConnected();
        QCOMPARE(session.runningScripts().size(), 1);
        QVERIFY(session.submitCommand(QStringLiteral(".kd"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
    }

    void profitLedgerLuaApiWritesAndSummarizesDirectAttribution() {
        QTemporaryDir profile;
        QVERIFY(profile.isValid());
        GrayEngine::EngineSession session;
        session.luaEngine()->setProfitLedgerDirectory(profile.path());
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QVERIFY2(session.run(QStringLiteral(R"LUA(
local id, why = dr.profit.add_event({
  event_id = '20260820-001', occurred_at = 1000,
  character = 'Brachius', category = 'hunting', source = 'gem-pouch',
  subtype = 'ground_gems', creature = '', amount = 451,
  currency = 'Dokoras', during_master = true,
  details = { adjective = 'black', sold_by = 'Jang' },
})
assert(id == '20260820-001', tostring(why))
local summary = assert(dr.profit.summary({
  character = 'Brachius', from = 0, creature = '', now = 1100,
}))
assert(summary.hunting == 625)
assert(summary.overall == 625)
assert(summary.hunting_sources['gem-pouch'] == 625)
dr.log('profit-api-ok')
)LUA"), &error), qPrintable(error));
        QCOMPARE(output.count(), 1);
        QCOMPARE(output.takeFirst().at(0).toString(),
                 QStringLiteral("profit-api-ok"));
    }

    void killCommandsAlsoCancelNativeTravel() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile protectedScript(scripts.filePath(QStringLiteral("afk.lua")));
        QVERIFY(protectedScript.open(QIODevice::WriteOnly | QIODevice::Text));
        protectedScript.write("no_kill_all()\n"
                              "dr.wait_text('never-afk')\n");
        protectedScript.close();
        QFile go2(scripts.filePath(QStringLiteral("go2.lua")));
        QVERIFY(go2.open(QIODevice::WriteOnly | QIODevice::Text));
        go2.write("dr.wait_text('never-go2')\n");
        go2.close();

        GrayEngine::TravelGraph graph;
        GrayEngine::TravelRoom first;
        first.roomId = 1;
        GrayEngine::TravelRoom second;
        second.roomId = 2;
        QVERIFY(graph.addRoom(first).accepted);
        QVERIFY(graph.addRoom(second).accepted);
        GrayEngine::TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = GrayEngine::TravelActionKind::Direction;
        edge.action.direction = GrayEngine::TravelDirection::North;
        edge.cost.ms = 200;
        edge.cost.provenance = GrayEngine::TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        session.notifyConnected();
        GrayEngine::TravelSession travel;
        travel.setGraph(&graph);
        travel.setCommandOwner(&session);
        travel.onRoomNumber(QStringLiteral("1"));
        session.setTravelSession(&travel);

        QVERIFY(session.submitCommand(QStringLiteral(".afk"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(travel.startToRoom(2).started);
        QVERIFY(session.submitCommand(QStringLiteral(".ka"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!travel.active());
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("afk"));

        QVERIFY(travel.startToRoom(2).started);
        QVERIFY(session.submitCommand(QStringLiteral(".k travel"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!travel.active());
        QCOMPARE(session.runningScripts().size(), 1);

        QVERIFY(session.submitCommand(QStringLiteral("go2 bank"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(travel.startToRoom(2).started);
        QVERIFY(session.submitCommand(QStringLiteral(".k go2"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!travel.active());
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(QFileInfo(session.runningScripts().first().name)
                     .completeBaseName(), QStringLiteral("afk"));

        QVERIFY(session.submitCommand(QStringLiteral(".kd"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
    }

    void roomNotificationUpdatesTravelBeforeResumingWaitingLua() {
        GrayEngine::TravelGraph graph;
        GrayEngine::TravelRoom first;
        first.roomId = 1;
        GrayEngine::TravelRoom second;
        second.roomId = 2;
        QVERIFY(graph.addRoom(first).accepted);
        QVERIFY(graph.addRoom(second).accepted);
        GrayEngine::TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = GrayEngine::TravelActionKind::Direction;
        edge.action.direction = GrayEngine::TravelDirection::North;
        edge.cost.ms = 200;
        edge.cost.provenance = GrayEngine::TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        GrayEngine::EngineSession session;
        GrayEngine::TravelSession travel;
        travel.setGraph(&graph);
        travel.setCommandOwner(&session);
        travel.onRoomNumber(QStringLiteral("2175000"));
        session.setTravelSession(&travel);

        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QVERIFY2(session.run(QStringLiteral(R"LUA(
dr.wait_room()
local started = dr.travel.start({ room_id = 2 })
assert(started.started and started.reason == "started", started.reason)
dr.log("reentrant-room-sync-ok")
)LUA"), &error), qPrintable(error));
        QVERIFY(output.isEmpty());

        // notifyRoom is synchronous. It must update TravelSession before it
        // resumes the actor that immediately calls dr.travel.start.
        session.state()->setRoomNumber(QStringLiteral("1"));
        session.notifyRoom();

        QCOMPARE(output.count(), 1);
        QCOMPARE(output.first().at(0).toString(),
                 QStringLiteral("reentrant-room-sync-ok"));
        QCOMPARE(travel.observedRoomId(), qint64(1));
        travel.cancel();
    }

    void listCommandShowsRunningScriptsAndHiddenOnlyWithAll() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        const auto writeScript = [&scripts](const char* name,
                                            const char* source) {
            QFile file(scripts.filePath(QString::fromUtf8(name)));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write(source);
        };
        writeScript("visible.lua", "dr.wait_text('never-visible')\n");
        writeScript("ghost.lua",
                    "dr.scripts.hide()\n"
                    "dr.wait_text('never-ghost')\n");

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);

        QVERIFY(session.submitCommand(QStringLiteral(".visible"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(session.submitCommand(QStringLiteral(".ghost"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 2);

        const auto capturedLines = [&output]() {
            QStringList lines;
            for (const QList<QVariant>& emitted : output)
                lines.append(emitted.at(0).toString());
            return lines;
        };

        // Plain .list omits the hidden script.
        output.clear();
        QVERIFY(session.submitCommand(QStringLiteral(".list"),
                                      GrayEngine::CommandSource::Manual));
        QStringList lines = capturedLines();
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines.at(0), QStringLiteral("[Engine] Running scripts:"));
        QVERIFY(lines.at(1).startsWith(QStringLiteral("  visible (")));
        QVERIFY(!lines.join(QLatin1Char('\n'))
                     .contains(QStringLiteral("ghost")));

        // .list all shows the hidden script with its marker.
        output.clear();
        QVERIFY(session.submitCommand(QStringLiteral(".list all"),
                                      GrayEngine::CommandSource::Manual));
        lines = capturedLines();
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines.at(2).startsWith(QStringLiteral("  ghost (")));
        QVERIFY(lines.at(2).contains(QStringLiteral("hidden")));

        // Any other argument is rejected with usage, not sent to the game.
        output.clear();
        QVERIFY(session.submitCommand(QStringLiteral(".list junk"),
                                      GrayEngine::CommandSource::Manual));
        lines = capturedLines();
        QCOMPARE(lines.size(), 1);
        QVERIFY(lines.at(0).contains(QStringLiteral("usage")));

        // With nothing running, .list says so.
        QVERIFY(session.submitCommand(QStringLiteral(".kd"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
        output.clear();
        QVERIFY(session.submitCommand(QStringLiteral(".list"),
                                      GrayEngine::CommandSource::Manual));
        lines = capturedLines();
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.at(0), QStringLiteral("[Engine] no scripts running"));
    }

    // "Print experience gains": the steps since the last prompt print as
    // one line at the next prompt, added up per skill; the switch is read
    // at print time; without a reader nothing prints.
    void printsExperienceGainsAtThePrompt() {
        GrayEngine::EngineSession session;
        QSignalSpy output(&session, &GrayEngine::EngineSession::experienceGainOutput);
        QSignalSpy scriptLines(&session, &GrayEngine::EngineSession::scriptOutput);

        session.notifySkillGained(QStringLiteral("First Aid"), 2, 7);
        session.notifyPrompt();
        QCOMPARE(output.count(), 0);

        bool enabled = true;
        session.setExperienceGainPrintReader([&enabled]() { return enabled; });
        session.notifySkillGained(QStringLiteral("Small Edged"), 1, 3);
        session.notifySkillGained(QStringLiteral("First Aid"), 2, 7);
        session.notifySkillGained(QStringLiteral("First Aid"), 1, 9);
        QCOMPARE(output.count(), 0);
        session.notifyPrompt();
        QCOMPARE(output.count(), 1);
        QCOMPARE(output.at(0).at(0).toString(),
                 QStringLiteral("[XP] First Aid +3, Small Edged +1"));
        // Its own channel: never a "[Lua]" script line.
        QCOMPARE(scriptLines.count(), 0);
        session.notifyPrompt();
        QCOMPARE(output.count(), 1);

        enabled = false;
        session.notifySkillGained(QStringLiteral("First Aid"), 2, 7);
        session.notifyPrompt();
        QCOMPARE(output.count(), 1);
        // Gains seen while the switch was off are not printed later.
        enabled = true;
        session.notifyPrompt();
        QCOMPARE(output.count(), 1);
    }

    void routesMasterTrainControlsWithoutStartingSecondLua() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile file(scripts.filePath(QStringLiteral("master-train.lua")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(
            "dr.master_train.report('running', 2, 5, 'athletics', 3, '')\n"
            "for i=1,2 do\n"
            "  local control=nil\n"
            "  while control==nil do control=dr.master_train.take_control(); "
            "    if control==nil then dr.wait_ms(10) end end\n"
            "  dr.log('control', tostring(control))\n"
            "end\n"
            "dr.wait_ms(60000)\n");
        file.close();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);

        QVERIFY(session.submitCommand(QStringLiteral(".master-train"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(session.scriptRunning());

        QVERIFY(session.submitCommand(QStringLiteral(".master-train skip"),
                                      GrayEngine::CommandSource::Manual));
        QTRY_VERIFY_WITH_TIMEOUT(output.count() >= 2, 1000);
        bool sawControl = false;
        for (const QList<QVariant> &entry : output) {
            if (entry.at(0).toString() == QStringLiteral("control\tskip"))
                sawControl = true;
        }
        QVERIFY(sawControl);

        QVERIFY(session.submitCommand(
                    QStringLiteral(".master-train handoff-test"),
                    GrayEngine::CommandSource::Manual));
        QTRY_VERIFY_WITH_TIMEOUT(output.count() >= 4, 1000);
        bool sawHandoffTest = false;
        for (const QList<QVariant> &entry : output) {
            if (entry.at(0).toString()
                    == QStringLiteral("control\thandoff-test"))
                sawHandoffTest = true;
        }
        QVERIFY(sawHandoffTest);

        QVERIFY(session.submitCommand(QStringLiteral(".master-train status"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(output.last().at(0).toString().contains(
                    QStringLiteral("step 2/5")));

        QVERIFY(session.submitCommand(QStringLiteral(".master-train stop"),
                                      GrayEngine::CommandSource::Manual));
        QVERIFY(!session.scriptRunning());
        QCOMPARE(session.luaEngine()->masterTrainStatusText(),
                 QStringLiteral("stopped"));
    }

    void retainedHistoryCoversTheMeasuredCorpusWindow() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        for (int index = 1; index <= 400; ++index) {
            session.notifyText(QStringLiteral("line %1").arg(index).toUtf8(), false);
            session.notifyPrompt();
        }
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(session.run(
            "local r=dr.history({maximum_lines=400}); "
            "assert(r.reason=='complete', r.reason); assert(#r.lines==400, #r.lines); "
            "assert(r.lines[1]=='line 1' and r.lines[400]=='line 400')", &error),
            qPrintable(error));
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY2(finishedSpy.at(0).at(0).toBool(),
                 qPrintable(finishedSpy.at(0).at(1).toString()));
    }

    void patternedCommandUsesTheSessionCommandTransaction() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run(
            "assert(package.preload['lich_compat']==nil, 'the Lich helper module is gone'); "
            "local r=dr.command('look', {'you see', 'obvious exits'}, "
            "  {scope='line', case_insensitive=true, complete_on_prompt=false}); "
            "assert(r.match=='You see', 'match='..tostring(r.match)); "
            "assert(r.reason=='match', 'reason='..tostring(r.reason)); "
            "assert(r.pattern_index==1, 'index='..tostring(r.pattern_index)); "
            "assert(r.command=='look', 'command='..tostring(r.command)); "
            "assert(r.command_source=='script', 'source='..tostring(r.command_source))", &error),
            qPrintable(error));

        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QStringLiteral("look"));
        session.notifyText("You see a quiet room.", false);

        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY2(finishedSpy.at(0).at(0).toBool(),
                 qPrintable(finishedSpy.at(0).at(1).toString()));
    }

    void ignoresStaleEventsUntilDispatchAndReturnsPromptProvenance() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(session.run(
            "local r=dr.command('look'); "
            "assert(r.reason=='prompt'); "
            "assert(r.transaction_id>0 and r.command_id>0); "
            "assert(r.command=='look' and r.command_source=='script' "
            "  and r.command_owner=='script:1'); "
            "assert(r.dispatch_sequence>r.submission_sequence); "
            "dr.send('after-prompt')", &error), qPrintable(error));

        session.notifyText("stale response", false);
        session.notifyPrompt();
        QVERIFY(session.scriptRunning());
        QCOMPARE(finishedSpy.count(), 0);
        QCOMPARE(commandSpy.count(), 0);

        session.notifyConnected();
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QStringLiteral("look"));
        QCOMPARE(commandSpy.at(0).at(1).toInt(),
                 static_cast<int>(GrayEngine::CommandSource::Script));

        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("after-prompt"));
    }

    void finishesOnlyAfterTheFinalCommandResponseBoundary() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run(
            "local first=dr.command('first'); assert(first.reason=='prompt'); "
            "local second=dr.command('second'); assert(second.reason=='prompt')",
            &error), qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        // The first response prompt resumes Lua and dispatches the second
        // command; the script is still waiting on that one.
        session.notifyPrompt();
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(finishedSpy.count(), 0);
        QVERIFY(session.scriptRunning());

        // The prompt that closes the final command's response IS the
        // lifecycle boundary (2026-09-13: waiting for yet another prompt
        // held a finished sell-loot "running" in an empty bank for 9 s).
        session.notifyText("The final command response.", false);
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QVERIFY(!session.scriptRunning());
    }

    // A fire-and-forget final command whose prompt never comes must not
    // hold the script open forever: the cap announces the finish.
    void finishAnnouncementIsCappedWhenNoPromptFollows() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run("dr.send('wave')", &error), qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);
        QCOMPARE(finishedSpy.count(), 0);
        QVERIFY(session.scriptRunning());
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 5000);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QVERIFY(!session.scriptRunning());
    }

    void emptyPatternTableIsThePromptOnlyCommandForm() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run(
            "local r=dr.command('look', {}); "
            "assert(r.reason=='prompt'); dr.send('after-empty')", &error),
            qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyText("You see a quiet room.", false);
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();

        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY2(finishedSpy.at(0).at(0).toBool(),
                 qPrintable(finishedSpy.at(0).at(1).toString()));
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("after-empty"));
    }

    void patternedCommandIgnoresPromptByDefault() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run(
            "local r=dr.command('look', 'target line'); "
            "assert(r.reason=='match' and r.match=='target line')", &error),
            qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyText("target line", false);

        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY2(finishedSpy.at(0).at(0).toBool(),
                 qPrintable(finishedSpy.at(0).at(1).toString()));
    }

    void returnsOrderedNativeCapturesFromPostDispatchTextOnly() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        session.notifyText("You get a stale sword.", false);
        QVERIFY2(session.run(
            "local r=dr.command('get sword', "
            "  {'never', [[You get (?<item>.+)\\.]]}, "
            "  {scope='buffer', complete_on_prompt=false}); "
            "assert(r.reason=='match' and r.pattern_index==2); "
            "assert(r.match=='You get a steel sword.'); "
            "assert(r.captures[2]=='a steel sword' and r.named.item=='a steel sword'); "
            "assert(not string.find(r.text, 'stale', 1, true)); "
            "assert(r.command_source=='script'); "
            "dr.send('captured')", &error), qPrintable(error));

        QCOMPARE(commandSpy.count(), 1);
        session.notifyText("<span class=\"bold\">You get </span>", false);
        QVERIFY(session.scriptRunning());
        session.notifyText("a steel sword.", false);

        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("captured"));
    }

    void excludesAmbientTextWhileRoundtimeDelaysDispatch() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        session.state()->setRoundtime(40);
        QVERIFY2(session.run(
            "local r=dr.command('search', 'ambient target', "
            "  {complete_on_prompt=false, timeout_ms=1000}); "
            "assert(r.reason=='match' and r.match=='ambient target'); "
            "dr.send('after-roundtime')", &error), qPrintable(error));
        QCOMPARE(commandSpy.count(), 0);

        session.notifyText("ambient target", false);
        QVERIFY(session.scriptRunning());
        QCOMPARE(finishedSpy.count(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(commandSpy.count(), 1, 1500);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QStringLiteral("search"));
        session.notifyText("ambient target", false);

        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("after-roundtime"));
    }

    void returnsDisconnectedAfterDispatch() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        session.notifyConnected();
        QVERIFY2(session.run(
            "local r=dr.command('look', 'never', {complete_on_prompt=false}); "
            "assert(r.reason=='disconnected' and r.dispatch_sequence>0); "
            "assert(r.command=='look' and r.command_source=='script')", &error),
            qPrintable(error));
        QCOMPARE(commandSpy.count(), 1);

        session.notifyDisconnected();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
    }

    void consumesAResponseCompletedSynchronouslyDuringSubmission() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy finishedSpy(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        bool suppliedPrompt = false;
        connect(&session, &GrayEngine::EngineSession::commandReady,
                &session, [&session, &suppliedPrompt](const QString& text, int) {
            if (text == QStringLiteral("instant") && !suppliedPrompt) {
                suppliedPrompt = true;
                session.notifyPrompt();
            }
        });

        session.notifyConnected();
        QVERIFY2(session.run(
            "local r=dr.command('instant'); "
            "assert(r.reason=='prompt' and r.dispatch_sequence>0); "
            "dr.send('after-instant')", &error), qPrintable(error));

        QVERIFY(suppliedPrompt);
        QCOMPARE(finishedSpy.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(finishedSpy.at(0).at(0).toBool());
        QCOMPARE(commandSpy.count(), 2);
        QCOMPARE(commandSpy.at(0).at(0).toString(), QStringLiteral("instant"));
        QCOMPARE(commandSpy.at(1).at(0).toString(), QStringLiteral("after-instant"));
    }

    void stoppingBeforeDispatchCancelsTheQueuedCommand() {
        GrayEngine::EngineSession session;
        QSignalSpy commandSpy(&session, &GrayEngine::EngineSession::commandReady);
        QString error;

        QVERIFY2(session.run("dr.command('never-send')", &error), qPrintable(error));
        QVERIFY(session.scriptRunning());
        QCOMPARE(session.commandRouter()->pendingCount(), 1);

        session.stopScript();
        QVERIFY(!session.scriptRunning());
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
        session.notifyConnected();
        QCOMPARE(commandSpy.count(), 0);
    }

    void runsIsolatedScriptsConcurrentlyAgainstOneSession() {
        GrayEngine::EngineSession session;
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(session.run(
            "dr.wait_text('first-ready'); dr.log('first-finished')", &error),
            qPrintable(error));
        QVERIFY2(session.run(
            "dr.wait_text('second-ready'); dr.log('second-finished')", &error),
            qPrintable(error));
        QCOMPARE(session.runningScripts().size(), 2);

        session.notifyText("second-ready", false);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(session.runningScripts().size(), 1);
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("second-finished"));

        session.notifyText("first-ready", false);
        QCOMPARE(finished.count(), 2);
        QVERIFY(!session.scriptRunning());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("first-finished"));
    }

    void scriptsCanStartAndInspectOtherScriptsWithoutFrontendCode() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile child(scripts.filePath(QStringLiteral("observer.lua")));
        QVERIFY(child.open(QIODevice::WriteOnly | QIODevice::Text));
        child.write("dr.wait_text('observer-stop')\n");
        child.close();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QVERIFY2(session.run(
            "local missing,message=dr.scripts.start('missing'); "
            "assert(missing==false and type(message)=='string' "
            "and string.find(message,'not found',1,true)); "
            "local ok,id=dr.scripts.start('observer', {'quiet'}); "
            "assert(ok, id); assert(type(id)=='number' and id>0); "
            "local running=dr.scripts.list(); assert(#running==2); "
            "local found=false; for _,script in ipairs(running) do "
            "if script.id==id and string.find(script.name,'observer.lua',1,true) "
            "then found=true end end; assert(found)", &error), qPrintable(error));
        QCOMPARE(finished.count(), 1);
        QCOMPARE(session.runningScripts().size(), 1);
        session.notifyText("observer-stop", false);
        QCOMPARE(finished.count(), 2);
        QVERIFY(!session.scriptRunning());
    }

    void scriptsCanStopOtherScriptsWithoutFrontendCode() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile child(scripts.filePath(QStringLiteral("observer.lua")));
        QVERIFY(child.open(QIODevice::WriteOnly | QIODevice::Text));
        child.write("dr.on_stop(function() dr.log('observer-cleanup') end)\n"
                    "dr.wait_text('never-arrives')\n");
        child.close();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy lifecycle(&session,
                             &GrayEngine::EngineSession::scriptLifecycleEnded);
        QString error;
        QVERIFY2(session.run(
            "local ok,err=dr.scripts.start('observer'); assert(ok,err); "
            "assert(dr.scripts.stop('observer')==1); dr.wait_ms(10); "
            "local running=dr.scripts.list(); assert(#running==1)",
            &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(lifecycle.count(), 2, 1000);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(output.count(), 1);
        QCOMPARE(output.at(0).at(0).toString(),
                 QStringLiteral("observer-cleanup"));
        QVERIFY(!session.scriptRunning());
    }

    void workflowOwnershipIsBoundPerActorAndSharedByFrontends() {
        GrayEngine::WorkflowHub hub;
        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;
        first.notifyConnected();
        second.notifyConnected();
        const auto firstIdentity = hub.beginSession(QStringLiteral("Alaint"));
        const auto secondIdentity = hub.beginSession(QStringLiteral("Brachius"));
        first.setWorkflowClientFactory(
            [&hub, firstIdentity](qint64 id, const QString& name, QObject* owner) {
                return hub.createClient(firstIdentity, id, name, owner);
            });
        second.setWorkflowClientFactory(
            [&hub, secondIdentity](qint64 id, const QString& name, QObject* owner) {
                return hub.createClient(secondIdentity, id, name, owner);
            });
        QSignalSpy firstFinished(&first,
                                 &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy secondFinished(&second,
                                  &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(first.run(
            "local l=dr.workflow.acquire('test:actor', {ttl_ms=5000}); "
            "assert(l.reason=='acquired'); dr.wait_text('owner-stop')", &error),
            qPrintable(error));
        QVERIFY2(first.run(
            "local l=dr.workflow.acquire('test:actor', {ttl_ms=5000}); "
            "assert(l.reason=='busy'); "
            "local m=dr.workflow.receive({timeout_ms=1000}); "
            "assert(m.text=='hello' and m.source_owner.character_id=='Brachius')",
            &error), qPrintable(error));
        QCOMPARE(first.runningScripts().size(), 2);

        QVERIFY2(second.run(
            "assert(dr.workflow.online('Alaint')); "
            "local sent=dr.workflow.send('Alaint', 'hello'); "
            "assert(sent.reason=='sent')", &error), qPrintable(error));
        QCOMPARE(secondFinished.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(firstFinished.count(), 1, 1000);
        first.notifyText("owner-stop", false);
        QCOMPARE(firstFinished.count(), 2);
    }

    void workflowOnlineReflectsConnectedSessionWithoutTargetScript() {
        GrayEngine::WorkflowHub hub;
        QObject targetLifetime;
        GrayEngine::EngineSession source;
        GrayEngine::EngineSession target;
        source.notifyConnected();
        target.notifyConnected();
        const auto sourceIdentity = hub.beginSession(QStringLiteral("Source"));
        const auto targetIdentity =
            hub.beginSession(QStringLiteral("IdleTarget"), &targetLifetime);
        QObject::connect(
            &target, &GrayEngine::EngineSession::connectionStateChanged,
            &hub, [&hub, targetIdentity](bool online) {
                hub.setSessionOnline(targetIdentity, online);
            });
        hub.setSessionOnline(targetIdentity,
                             target.commandRouter()->isConnected());
        source.setWorkflowClientFactory(
            [&hub, sourceIdentity](qint64 id, const QString& name,
                                   QObject* owner) {
                return hub.createClient(sourceIdentity, id, name, owner);
            });

        QString error;
        QVERIFY2(source.run("assert(dr.workflow.online('IdleTarget'))", &error),
                 qPrintable(error));
        target.notifyDisconnected();
        QVERIFY2(source.run("assert(not dr.workflow.online('IdleTarget'))",
                            &error), qPrintable(error));
    }

    void allowsStopHooksToYieldBeforeLifecycleEnds() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy lifecycle(&session,
                             &GrayEngine::EngineSession::scriptLifecycleEnded);
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QString error;

        QVERIFY2(session.run(
            "dr.on_stop(function() dr.wait_ms(10); dr.send('cleanup') end); "
            "dr.wait_text('never')", &error), qPrintable(error));
        session.stopScript();

        QVERIFY(session.scriptRunning());
        QCOMPARE(lifecycle.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!session.scriptRunning(), 1000);
        QCOMPARE(lifecycle.count(), 1);
        QCOMPARE(commands.count(), 1);
        QCOMPARE(commands.at(0).at(0).toString(), QStringLiteral("cleanup"));
    }

    void projectsModifiedSkillRankFromExpMods() {
        GrayEngine::EngineSession session;
        GrayEngine::SkillRecord athletics;
        athletics.name = QStringLiteral("Athletics");
        athletics.rank = 500;
        QVERIFY(session.state()->upsertSkill(
            athletics, 1, QStringLiteral("test")));
        session.notifyConnected();
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(session.run(
            "dr.command('exp mods'); local s=dr.skills.get('Athletics'); "
            "assert(s.modifier_known and s.modifier==75 and "
            "s.modified_rank==575)", &error), qPrintable(error));
        session.notifyText("<span class=\"speech\">+75 Athletics</span>",
                           false);
        QCOMPARE(finished.count(), 0);
        // The prompt that completes the command is the finish boundary.
        session.notifyPrompt();
        QCOMPARE(finished.count(), 1);
        session.notifyPrompt();
        QCOMPARE(finished.count(), 1);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
    }

    void projectsBattleTestedDayAndNightTimePhrases() {
        GrayEngine::EngineSession session;
        session.notifyConnected();
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(session.run(
            "dr.command('time'); local w=dr.state().world; "
            "assert(w.time_period=='morning' and w.daylight==true)", &error),
            qPrintable(error));
        session.notifyText("It is morning in the province of Zoluren.", false);
        QCOMPARE(finished.count(), 0);
        session.notifyPrompt();
        QCOMPARE(finished.count(), 1);
        QVERIFY(finished.at(0).at(0).toBool());

        QVERIFY2(session.run(
            "dr.command('time'); local w=dr.state().world; "
            "assert(w.time_period=='midnight' and w.daylight==false)", &error),
            qPrintable(error));
        session.notifyText("It is currently midnight.", false);
        QCOMPARE(finished.count(), 1);
        session.notifyPrompt();
        QCOMPARE(finished.count(), 2);
        QVERIFY(finished.at(1).at(0).toBool());
    }

    void destroyingASessionCancelsPendingLuaOwnershipSafely() {
        std::unique_ptr<GrayEngine::EngineSession> session(new GrayEngine::EngineSession);
        QString error;

        QVERIFY2(session->run("dr.command('never-send')", &error), qPrintable(error));
        QCOMPARE(session->commandRouter()->pendingCount(), 1);
        session.reset();
    }

    void rejectsInvalidCommandPatternBeforeQueueing() {
        GrayEngine::EngineSession session;
        QString error;

        QVERIFY(!session.run("dr.command('look', '(')", &error));
        QVERIFY(error.contains(QStringLiteral("invalid regular expression")));
        QCOMPARE(session.commandRouter()->pendingCount(), 0);
    }

    void responseWatchesUseTheSharedJournalAndRemainPerCharacter() {
        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;
        QSignalSpy firstFinished(&first, &GrayEngine::EngineSession::scriptFinished);
        QSignalSpy secondFinished(&second, &GrayEngine::EngineSession::scriptFinished);
        QString error;

        QVERIFY2(first.run(
            "dr.watch.add('same','target'); dr.wait_prompt(); "
            "assert(dr.watch.get('same').reason=='match')", &error), qPrintable(error));
        QVERIFY2(second.run(
            "dr.watch.add('same','target'); dr.wait_prompt(); "
            "assert(dr.watch.get('same').reason=='pending')", &error), qPrintable(error));

        first.notifyText("target", false);
        first.notifyPrompt();
        second.notifyPrompt();

        QCOMPARE(firstFinished.count(), 1);
        QCOMPARE(secondFinished.count(), 1);
        QVERIFY(firstFinished.at(0).at(0).toBool());
        QVERIFY(secondFinished.at(0).at(0).toBool());
    }

    void masterTrainOfflineProbeKeepsTarantulaDisabledForOneHuntCycle() {
        const QString masterTrain = QFINDTESTDATA(
            "../deploy/common/scripts/master-train.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/master-train-probe.lua");
        QVERIFY(!masterTrain.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(masterTrain).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral(
            "dr.paths={scripts=[=[%1]=],activity_files={"
            "'buffs.lua','utility-train.lua','ward-train.lua',"
            "'sorcery-train.lua','aug-train.lua'}}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString& library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(
                    libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error),
                 qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("master-train offline probe passed"));
    }

    // support.argv glues quoted words torn apart by a space-splitting
    // caller (multi -> sew "duffel bag"), like Lich's Script#initialize.
    void argvGluesQuotedWordsLikeLich() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/multi.lua");
        const QString probePath = QFINDTESTDATA("fixtures/argv-quotes-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // F2P sell-loot: teller consolidation runs before the banker preflight,
    // WEALTH completes on the Dokoras line and reads every denomination,
    // and a wealth read without that line is a hard stop (Matza 2026-09-11).
    void f2pSellLootConsolidatesBeforeThePreflight() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/sell-loot.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/sell-loot-f2p-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("sell-loot-f2p-behavior-probe: ok"));
    }

    // support.room_has_npc = DRRoom.npcs.include?: exact noun, never a
    // word search over the room text (Matza, 2026-09-11).
    void roomNpcPresenceIsAnExactNounMatch() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/workorders.lua");
        const QString probePath = QFINDTESTDATA("fixtures/room-npc-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // workorders `continue` (workorders.lic 1.0.1): a restarted workorders
    // resumes the order the logbook already tracks through the same
    // crafting/turn-in code, never asking the NPC for a new order.
    void workordersContinueResumesTheLogbookOrder() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/workorders.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/workorders-continue-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('workorders',{file='workorders.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("workorders-continue-probe: ok"));
    }

    // Ethereal Fissure (CONC-read room-mana buff, keep / close and recast /
    // cast rule, FATAL on unknown wording) and the Buff users table that
    // decides which script casts which set (Brachius 2026-09-30).
    void fissureAndBuffUsersFollowTheAgreedRules() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/buffs.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/fissure-buffs-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('buffs',{file='buffs.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("fissure-buffs-behavior-probe: ok"));
    }

    // reconnect-recovery: the post-reconnect cleanup (stand, stow feet,
    // unload a held bow, empty hands through the gear routing, re-wear the
    // standard set); in combat it stops after the hand cleanup and reports
    // in_combat; hands that cannot be emptied are a hard stop.
    void reconnectRecoveryCleansUpBeforeMasterTrainResumes() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/reconnect-recovery.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/reconnect-recovery-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('reconnect-recovery',"
            "{file='reconnect-recovery.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("reconnect-recovery-probe: ok"));
    }

    // scroll-manage (port of Brachius's custom Lich script, 2026-09-20): the
    // full sorting pass, white-then-black folio, refusals, container law.
    void scrollManageSortsScrollsIntoTheFolios() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/scroll-manage.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/scroll-manage-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('scroll-manage',{file='scroll-manage.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("scroll-manage-probe: ok"));
    }

    // .handofftest kinds (2026-09-20): the command words, the notice text
    // that carries them to Jang, and the parse back.
    void handoffKindsRideInTheStartNotice() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/handofftest.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/handoff-kinds-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "assert(loadfile([=[%1]=], 't'), 'handofftest.lua does not compile')\n"
            "assert(loadfile([=[%2]=], 't'), 'handoff-receive.lua does not compile')\n")
            .arg(QDir::fromNativeSeparators(script),
                 QDir::fromNativeSeparators(QDir(scriptsRoot).filePath(
                     QStringLiteral("handoff-receive.lua"))));
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("handoff-kinds-probe: ok"));
    }

    // dr.scripts.start_on (2026-09-20): a script on one character's session
    // starts a named script on another character's session; a running
    // unless_running script answers "busy:<name>"; an unknown character and
    // the caller's own character are refused.
    void startScriptOnTargetsAnotherCharactersSession() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        {
            QFile file(QDir(scripts.path()).filePath(QStringLiteral("handoff-receive.lua")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("dr.wait_text('never-receive')\n");
            file.close();
        }
        {
            QFile file(QDir(scripts.path()).filePath(QStringLiteral("master-train.lua")));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
            file.write("dr.wait_text('never-master')\n");
            file.close();
        }

        GrayEngine::EngineSession giver;
        GrayEngine::EngineSession jang;
        giver.setScriptsRoot(scripts.path());
        jang.setScriptsRoot(scripts.path());
        giver.luaEngine()->setScriptVarsDirectory(scripts.path(), QStringLiteral("Braxa"));
        jang.luaEngine()->setScriptVarsDirectory(scripts.path(), QStringLiteral("Jang"));
        QSignalSpy output(&giver, &GrayEngine::EngineSession::scriptOutput);
        QString error;

        // Idle Jang: started.
        QVERIFY2(giver.run(QStringLiteral(
            "local s, e = dr.scripts.start_on('Jang', 'handoff-receive', {},"
            " {unless_running='master-train'})\n"
            "dr.log(tostring(s) .. '|' .. tostring(e))\n"), &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(jang.runningScripts().size(), 1, 2000);
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(), QStringLiteral("started|nil"));

        // Already running: no second copy.
        QVERIFY2(giver.run(QStringLiteral(
            "local s, e = dr.scripts.start_on('Jang', 'handoff-receive', {},"
            " {unless_running='master-train'})\n"
            "dr.log(tostring(s) .. '|' .. tostring(e))\n"), &error), qPrintable(error));
        QCOMPARE(output.takeLast().at(0).toString(), QStringLiteral("already_running|nil"));
        QCOMPARE(jang.runningScripts().size(), 1);

        // Jang running master-train: busy, nothing started.
        GrayEngine::EngineSession busyJang;
        busyJang.setScriptsRoot(scripts.path());
        busyJang.luaEngine()->setScriptVarsDirectory(scripts.path(), QStringLiteral("Tirax"));
        QVERIFY(busyJang.submitCommand(QStringLiteral(".master-train"),
                                       GrayEngine::CommandSource::Manual));
        QCOMPARE(busyJang.runningScripts().size(), 1);
        QVERIFY2(giver.run(QStringLiteral(
            "local s, e = dr.scripts.start_on('tirax', 'handoff-receive', {},"
            " {unless_running='master-train'})\n"
            "dr.log(tostring(s) .. '|' .. tostring(e))\n"), &error), qPrintable(error));
        QCOMPARE(output.takeLast().at(0).toString(), QStringLiteral("busy:master-train|nil"));
        QCOMPARE(busyJang.runningScripts().size(), 1);

        // Unknown character, and the caller's own character.
        QVERIFY2(giver.run(QStringLiteral(
            "local s, e = dr.scripts.start_on('Nobody', 'handoff-receive')\n"
            "dr.log(tostring(s) .. '|' .. tostring(e))\n"), &error), qPrintable(error));
        QVERIFY(output.takeLast().at(0).toString().startsWith(
            QStringLiteral("nil|no session for Nobody")));
        QVERIFY2(giver.run(QStringLiteral(
            "local s, e = dr.scripts.start_on('Braxa', 'handoff-receive')\n"
            "dr.log(tostring(s) .. '|' .. tostring(e))\n"), &error), qPrintable(error));
        QVERIFY(output.takeLast().at(0).toString().contains(
            QStringLiteral("own character")));
    }

    // .testdc (2026-09-20): the engine asks the host to drop the link; the
    // host owns the socket, so the engine side is the signal alone.
    void testdcAsksTheHostToDropTheLink() {
        GrayEngine::EngineSession session;
        QSignalSpy drops(&session, &GrayEngine::EngineSession::linkDropRequested);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QVERIFY(session.submitCommand(QStringLiteral(".testdc"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(drops.count(), 1);
        QVERIFY(!output.isEmpty());
        QVERIFY(output.last().at(0).toString().contains(QStringLiteral("testdc")));
        QCOMPARE(session.runningScripts().size(), 0);
    }

    // The crafting record (resumechanges.txt, 2026-09-20): forge and shape
    // write it before their first irreversible send, keep `where` and
    // `finished` current, bundle by the recorded name and clear it after
    // the logbook stow; "You cannot figure out how to do that" is a FATAL.
    void craftingScriptsWriteTheCraftingRecord() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/activities/forge.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/craft-record-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        QDir activities = QFileInfo(script).dir();
        QVERIFY(activities.cdUp());
        const QString scriptsRoot = activities.path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('forge',{file='forge.lua'})\n"
            "dr.activities.register('shape',{file='shape.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("craft-record-probe: ok"));
    }

    // .lichroom (2026-09-16): uid <-> Lich map number from the offline table
    // scripts/data/lich-rooms.lua, read on demand, both directions, with
    // the current room as the default.
    void lichroomTranslatesUidsBothWays() {
        const QString script = QFINDTESTDATA("../deploy/common/scripts/lichroom.lua");
        const QString table = QFINDTESTDATA("../deploy/common/scripts/data/lich-rooms.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY2(!table.isEmpty(), "run engine_lab_tool.rb lich-rooms to build the table");
        QFile file(script);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString body = QString::fromUtf8(file.readAll());
        const QString scriptsRoot = QFileInfo(script).dir().path();

        auto run = [&](const QString& args, const QString& room) {
            GrayEngine::EngineSession session;
            session.setScriptsRoot(scriptsRoot);
            session.state()->setRoomNumber(room);
            QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
            QString error;
            const QString source = QStringLiteral(
                "dr.paths={scripts=[=[%1]=]}\nscript_args=%2\n")
                .arg(QDir::fromNativeSeparators(scriptsRoot), args) + body;
            const bool ok = session.run(source, &error);
            QStringList lines;
            for (const auto& call : output) lines << call.at(0).toString();
            return qMakePair(ok ? QString() : error, lines.join(QLatin1Char('\n')));
        };

        auto crossing = run(QStringLiteral("{'19104'}"), QStringLiteral("1"));
        QVERIFY2(crossing.first.isEmpty(), qPrintable(crossing.first));
        QVERIFY2(crossing.second.contains(QStringLiteral("uid 19104 -> Lich room 1900")),
                 qPrintable(crossing.second));

        auto reverse = run(QStringLiteral("{'lich', '1900'}"), QStringLiteral("1"));
        QVERIFY2(reverse.second.contains(QStringLiteral("Lich room 1900 -> uid 19104")),
                 qPrintable(reverse.second));

        auto here = run(QStringLiteral("{}"), QStringLiteral("2014101"));
        QVERIFY2(here.second.contains(QStringLiteral("uid 2014101 -> Lich room ")),
                 qPrintable(here.second));

        auto unknown = run(QStringLiteral("{'1'}"), QStringLiteral("1"));
        QVERIFY2(unknown.second.contains(QStringLiteral("uid 1: no Lich room carries this uid")),
                 qPrintable(unknown.second));

        auto junk = run(QStringLiteral("{'bank'}"), QStringLiteral("1"));
        QVERIFY2(junk.first.contains(QStringLiteral("usage")), qPrintable(junk.first));
    }

    // Travel fares (2026-09-16, Segoltha ferry band-aid): the money step
    // holds the round trip in the fare currency, exchanging the fare's
    // own-coin amount at a toll-free changer (withdrawing first when on-hand
    // coin is under the minimum), and the shared walk runs it once, guarded
    // against re-entry.
    void travelFaresAreSettledBeforeTheWalk() {
        const QString probePath = QFINDTESTDATA("fixtures/travel-fare-probe.lua");
        const QString script = QFINDTESTDATA("../deploy/common/scripts/master-train.lua");
        QVERIFY(!probePath.isEmpty());
        QVERIFY(!script.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files, QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("travel-fare-probe: ok"));
    }

    // fixtures/remaining-activities-behavior-probe.lua covers first-aid,
    // scholarship-train and friends; it had no case running it until the
    // no-tome scholarship path was added (2026-09-11).
    void remainingActivitiesProbeCoversFirstAidAndScholarship() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/first-aid.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/remaining-activities-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("favor"), QStringLiteral("first-aid"),
                 QStringLiteral("healme"), QStringLiteral("locksmithing"),
                 QStringLiteral("medic-check"), QStringLiteral("memory-orbs"),
                 QStringLiteral("om"),
                 QStringLiteral("safe-room"), QStringLiteral("scholarship-train"),
                 QStringLiteral("tendother"), QStringLiteral("theurgy"),
                 QStringLiteral("trading-train")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // makesteel.lic + smelt.lic ports (2026-09-12): orders, crucible
    // loading order, the smelt work loop, flux purchase and refine.
    void makesteelProbeSmeltsAndRefinesOneIngot() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/makesteel-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("makesteel"), QStringLiteral("smelt")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("makesteel-behavior-probe: ok"));
    }

    // The profit tracker's pouch-sale attribution: Jang's sale of a colored
    // pouch is credited to its owner, from the Studio map first and the
    // built-in roster otherwise (fixture predates this harness and was
    // never wired until 2026-09-13).
    void profitTrackerProbeCreditsPouchOwners() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/profit-tracker-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("profit-tracker-behavior-probe-ok"));
    }

    // Gem pouch colors decide the shop (user 2026-09-13): plain colors at
    // the town gem shop, fancy ones at the nearest financed shop.
    void pouchShopProbeRoutesColorsToTheRightShop() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/pouch-shop-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("pouch-shop-probe: ok"));
    }

    // data/hunting-zones.yaml (user 2026-09-13): the user's own zones,
    // both line forms, replacing base zones by name; missing file = none.
    // User rule 2026-09-14: a throwing verb never leaves the script unless
    // the hand holds a configured thrown weapon; a shot never leaves unless
    // the hand holds the configured weapon for the skill.
    void throwGuardProbeRefusesUnconfiguredThrows() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-throw-guard-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-throw-guard-probe: ok"));
    }

    // .master-train cascade (user 2026-09-14): every session in the
    // process starts master-train unless it already runs it.
    void masterTrainCascadeStartsItOnEverySession() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile file(QDir(scripts.path()).filePath(QStringLiteral("master-train.lua")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("dr.wait_text('never-master')\n");
        file.close();

        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;
        first.setScriptsRoot(scripts.path());
        second.setScriptsRoot(scripts.path());
        QVERIFY(second.submitCommand(QStringLiteral(".master-train"),
                                     GrayEngine::CommandSource::Manual));
        QCOMPARE(second.runningScripts().size(), 1);
        QSignalSpy secondOutput(&second, &GrayEngine::EngineSession::scriptOutput);

        QVERIFY(first.submitCommand(QStringLiteral(".master-train cascade"),
                                    GrayEngine::CommandSource::Manual));
        QTRY_COMPARE_WITH_TIMEOUT(first.runningScripts().size(), 1, 2000);
        QCOMPARE(second.runningScripts().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!secondOutput.isEmpty(), 2000);
        QVERIFY(secondOutput.last().at(0).toString().contains(
            QStringLiteral("already running")));
    }

    // "<script> cascade [arguments]" works for any script (Brachius
    // 2026-09-24): every session starts it with the remaining words as
    // its arguments, without an engine change per script.
    void anyScriptCascadeStartsItOnEverySessionWithArguments() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile file(QDir(scripts.path()).filePath(QStringLiteral("deed-sort.lua")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("dr.log('deed-sort-args:' .. table.concat(script_args or {}, ' '))\n"
                   "dr.wait_text('never-deed-sort')\n");
        file.close();

        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;
        first.setScriptsRoot(scripts.path());
        second.setScriptsRoot(scripts.path());
        QSignalSpy firstOutput(&first, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy secondOutput(&second, &GrayEngine::EngineSession::scriptOutput);

        QVERIFY(first.submitCommand(QStringLiteral(".deed-sort cascade tidy now"),
                                    GrayEngine::CommandSource::Manual));
        QTRY_COMPARE_WITH_TIMEOUT(first.runningScripts().size(), 1, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(second.runningScripts().size(), 1, 2000);
        QVERIFY(!firstOutput.isEmpty());
        QVERIFY(firstOutput.first().at(0).toString().contains(
            QStringLiteral("deed-sort cascade")));
        bool secondSawArguments = false;
        QTRY_VERIFY_WITH_TIMEOUT(([&]() {
            for (const QList<QVariant>& row : secondOutput) {
                if (row.at(0).toString().contains(QStringLiteral("deed-sort-args:tidy now")))
                    secondSawArguments = true;
            }
            return secondSawArguments;
        })(), 2000);
    }

    // A promoted bare command takes the same engine check as its dotted
    // form (user 2026-09-15: "master-train cascade" typed without the dot
    // started the script with "cascade" as an argument and got its usage
    // line instead of the cascade).
    void promotedBareMasterTrainCascadeReachesTheEngineCheck() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile file(QDir(scripts.path()).filePath(QStringLiteral("master-train.lua")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("dr.wait_text('never-master')\n");
        file.close();

        GrayEngine::EngineSession first;
        GrayEngine::EngineSession second;
        for (GrayEngine::EngineSession* session : {&first, &second}) {
            session->setScriptsRoot(scripts.path());
            session->setInputRoutingConfigReader([](const QString& fieldId) {
                if (fieldId == QStringLiteral("commands.script_prefix"))
                    return QStringLiteral(".");
                if (fieldId == QStringLiteral("commands.promoted"))
                    return QStringLiteral("go2 master-train");
                return QString();
            });
        }
        QSignalSpy firstOutput(&first, &GrayEngine::EngineSession::scriptOutput);

        QVERIFY(first.submitCommand(QStringLiteral("master-train cascade"),
                                    GrayEngine::CommandSource::Manual));
        QTRY_COMPARE_WITH_TIMEOUT(first.runningScripts().size(), 1, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(second.runningScripts().size(), 1, 2000);
        QVERIFY(!firstOutput.isEmpty());
        QVERIFY(firstOutput.first().at(0).toString().contains(
            QStringLiteral("master-train cascade")));
    }

    // Live 2026-09-14 (Tirax): a dropped connection must end every script,
    // or the reconnect's master-train restart runs beside the old one.
    void disconnectStopsEveryRunningScript() {
        QTemporaryDir scripts;
        QVERIFY(scripts.isValid());
        QFile file(QDir(scripts.path()).filePath(QStringLiteral("alpha.lua")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("dr.wait_text('never-alpha')\n");
        file.close();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scripts.path());
        QVERIFY(session.submitCommand(QStringLiteral(".alpha"),
                                      GrayEngine::CommandSource::Manual));
        QCOMPARE(session.runningScripts().size(), 1);
        session.notifyDisconnected();
        QCOMPARE(session.runningScripts().size(), 0);
    }

    void huntingZonesProbeParsesTheUserZoneFile() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/hunting-zones-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("hunting-zones-probe: ok"));
    }

    // Configuration validator (2026-09-28, lib/95-validation.lua): a
    // broken configuration produces exactly the expected findings (the
    // "Twohhanded Edged" Tarantula cutoff incident included), a clean one
    // none, and the Tarantula cutoff stops loud on an unknown skill.
    void validationProbeFindsTheBrokenSettings() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/validate.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/validation-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("validation-probe: ok"));
    }

    // moonwatch.lic v4.5.4 core port (2026-09-13, lib/49-moons.lua): the
    // Lua DR calendar, Bresenham moon ticks, sun table and offset
    // corrections must reproduce values computed by the Ruby itself.
    void moonsProbeMatchesTheRubyModel() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/makesteel.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/moons-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("moons-probe: ok"));
    }

    // astrology.lic port (2026-09-12): observe the best visible body, read
    // the pools (predict state all), predict from the full pool, analyze;
    // then the rtr path (cast, vision -> center/peer, perc mana, store).
    void astrologyTrainerProbeObservesPondersAndPredicts() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/astrology.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/astrology-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("astrology"), QStringLiteral("safe-room")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("astrology-behavior-probe: ok"));
    }

    // walkingastro.lic port (2026-09-12): buffs, telescope, time-of-day
    // centering, peer, predict on a full pool, then the 10 s watch loop.
    void walkingastroProbeObservesAndPredictsOnFullPool() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/walkingastro.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/walkingastro-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("walkingastro"), QStringLiteral("buffs")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("walkingastro-behavior-probe: ok"));
    }

    // summoning.lic port (2026-09-11): summon, break, pathway focus until
    // the target mind state; bounded by the max threshold; Warrior Mage only.
    void summoningTrainerProbeCyclesToTheTargetMindstate() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/summoning.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/summoning-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('summoning',{file='summoning.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void activityBehaviorProbeDrainsAllProcessedPouches() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/pouch-appraisal.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/activities-six-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("athletics"), QStringLiteral("buffs"),
                 QStringLiteral("burgle"),
                 QStringLiteral("performance"),
                 QStringLiteral("pouch-appraisal"),
                 QStringLiteral("pick"), QStringLiteral("sell-loot"),
                 QStringLiteral("trader-perc")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/performance-chunk-limit-probe.lua: mind lock arriving in the
    // restarted song's answer after the 600 s round is the goal, not
    // runtime_limit (Braxa 2026-10-15).
    void performanceGoalInRestartAnswerIsTheGoal() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/activities/performance.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/performance-chunk-limit-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().absolutePath()
            + QStringLiteral("/..");
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('performance',{file='performance.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/repair-pickup-refusal-probe.lua: Ylono's refusals are fatal
    // and anchored, so another player's line never stops the pickup (Jang
    // 2026-10-15, "you cannot quite hear").
    void repairPickupRefusalsAreAnchoredAndFatal() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/activities/repair-pickup.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/repair-pickup-refusal-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().absolutePath()
            + QStringLiteral("/..");
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('repair-pickup',"
            "{file='repair-pickup.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/khri-kneel-if-refused-probe.lua: a buff's "Kneel if the khri
    // is refused" kneels only after the standing refusal, retreats first,
    // stands after, and never under 75% health (Ratti 2026-10-16).
    void khriKneelsOnlyWhenRefused() {
        const QString probePath = QFINDTESTDATA(
            "fixtures/khri-kneel-if-refused-probe.lua");
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/lib/45-spells.lua");
        QVERIFY(!probePath.isEmpty());
        QVERIFY(!script.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().absolutePath()
            + QStringLiteral("/..");
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/trading-pouch-preflight-probe.lua: pouch discovery and the
    // nuloe stem count read only the container's own "In the ... you see"
    // line, never another player's (Jang 2026-10-16, Andaris's stems). The
    // probe existed but nothing ran it until 2026-10-16.
    void tradingTrainReadsOnlyItsOwnContainerLine() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/activities/trading-train.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/trading-pouch-preflight-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().absolutePath()
            + QStringLiteral("/..");
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('trading-train',"
            "{file='trading-train.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/spell-refresh-same-probe.lua: a refresh of "same" saved by
    // the Data Editor as a one-item list means the success lines, never
    // the text "same" (Draegoth 2026-10-16, Tirax's "gossamer" line).
    void spellRefreshSameMeansTheSuccessLines() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/spell-refresh-same-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/burgle-behavior-probe.lua: the house walk (sneak in hiding,
    // search, retreat to the entry room, go window), loot storage, and the
    // escape on a failure inside the house (Ratti's hand, 2026-09-25). The
    // probe existed but nothing ran it until 2026-09-25.
    void burgleBehaviorProbeWalksTheHouseAndEscapesOnFailure() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/pouch-appraisal.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/burgle-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('burgle',{file='burgle.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/combat-autocast-target-lost-probe.lua: a targeted spell whose
    // target died is released and the cast wound down at once (Croflux
    // 2026-09-25), never a cast, never a hold until the 70 s timer.
    void combatAutocastReleasesASpellWhoseTargetDied() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-autocast-target-lost-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // fixtures/rezz-behavior-probe.lua: rezz.lic's port replaying Tirax's
    // by-hand rezz of Croflux (2026-09-25) and its branches.
    void rezzProbeRaisesTheDeadLikeRezzLic() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/rezz.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/rezz-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('rezz',{file='rezz.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void lazyDataStaysPackedThroughLibraryLoad() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/pouch-appraisal.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/lazy-data-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // Loads every lib and runs a fixture probe that asserts on its own
    // (session.run reports the first failed assert as the error).
    void runLibraryProbe(const char *fixture) {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(fixture);
        QVERIFY(!script.isEmpty());
        QVERIFY2(!probePath.isEmpty(), fixture);
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // Skill gain warnings (fixtures/skill-gains-probe.lua): a low gain
    // warns once per watch; healthy gains, other skills and gains that
    // started at 33 stay quiet.
    void skillGainRulesWarnOncePerWatch() {
        runLibraryProbe("fixtures/skill-gains-probe.lua");
    }

    // The lighthouse class (fixtures/zasele-teaching-probe.lua, Brachius
    // 2026-10-11): the teacher invites the students present until one
    // listens and opens the class, tells every student's script, and
    // students listen on an invite or an open note, once, only with the
    // teacher in the room at the lighthouse.
    void zaseleTeachingOpensTheClassAndStudentsListen() {
        runLibraryProbe("fixtures/zasele-teaching-probe.lua");
    }

    // Stop hunting below vitality (fixtures/combat-safety-vitality-probe.lua):
    // retreat first, skip the last kill, name the reason; the stun exit is gone.
    void combatSafetyVitalityStopLeavesTheHunt() {
        runLibraryProbe("fixtures/combat-safety-vitality-probe.lua");
    }

    // The afk lane rule (fixtures/afk-behavior-probe.lua): afk never sends
    // beside another script; it stops them first, defers to a running hunt
    // that owns low vitality, and only nudges idle when alone.
    // Bare-name target mode (fixtures/combat-bare-name-target-probe.lua):
    // a dead engage answer leaves it, a target without an ID never latches
    // the advance wait, and the "lost sight" line ends an advance.
    void bareNameTargetLeavesOnDeadAnswerAndNeverLatches() {
        runLibraryProbe("fixtures/combat-bare-name-target-probe.lua");
    }

    // Hand matching (fixtures/items-hand-match-probe.lua): a reference
    // binds by its last word to the item's noun; "lockpick" is never the
    // lockpick ring (Matza 2026-09-22).
    void heldItemLookupBindsTheLastWordToTheNoun() {
        runLibraryProbe("fixtures/items-hand-match-probe.lua");
    }

    // Training wind-down (fixtures/magic-training-release-probe.lua): only
    // a spell marked release_after_training is released; Heal stays up.
    void trainingWindDownReleasesOnlyMarkedSpells() {
        runLibraryProbe("fixtures/magic-training-release-probe.lua");
    }

    // Sell-loot's currency exchange choice (fixtures/sell-loot-exchange-probe.lua):
    // "all" wins; otherwise only the checked currencies; never the town's own.
    void sellLootExchangesOnlyTheChosenCurrencies() {
        runLibraryProbe("fixtures/sell-loot-exchange-probe.lua");
    }

    void afkNeverSendsBesideAnotherScript() {
        runLibraryProbe("fixtures/afk-behavior-probe.lua");
    }

    void gracefulRequestDoesNotLeakIntoNextScriptRun() {
        // Live incident 2026-08-31: after a completed .gka, a fresh
        // .master-train immediately wound itself down — beginScript
        // reuses the session's base Lua actor, which still carried the
        // previous run's graceful mode. A new run must start clean.
        GrayEngine::EngineSession session;
        QString error;
        QVERIFY2(session.run(QStringLiteral(
            "assert(dr.graceful_requested() == nil,"
            " 'baseline run must see no graceful request')"), &error),
            qPrintable(error));
        // The stale state a completed .gka leaves on the base actor.
        session.luaEngine()->requestGracefulStop(QStringLiteral("full"));
        QVERIFY2(session.run(QStringLiteral(
            "assert(dr.graceful_requested() == nil,"
            " 'a reused actor must not leak the previous graceful"
            " request into a new run')"), &error),
            qPrintable(error));
    }

    void activityGracefulRestoreProbeCoversUnwindPaths() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/pouch-appraisal.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/graceful-restore-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir tempDir(temp.path());
        QVERIFY(tempDir.mkpath(QStringLiteral("activities")));
        QFile activity(tempDir.filePath(
            QStringLiteral("activities/graceful-probe.lua")));
        QVERIFY(activity.open(QIODevice::WriteOnly | QIODevice::Text));
        activity.write(
            "dr.activities.set_restore_handler(function()\n"
            "  _G.__restore_ran = (_G.__restore_ran or 0) + 1\n"
            "  if _G.__restore_should_fail then\n"
            "    error('restore boom (GRACEFUL_STOP_REQUESTED)', 0)\n"
            "  end\n"
            "end)\n"
            "dr.activities.set_stop_handler(function()\n"
            "  _G.__stop_ran = (_G.__stop_ran or 0) + 1\n"
            "end)\n"
            "if _G.__probe_mode == 'graceful' then\n"
            "  error('GRACEFUL_STOP_REQUESTED', 0)\n"
            "end\n"
            "if _G.__probe_mode == 'error' then\n"
            "  error('plain failure', 0)\n"
            "end\n"
            "return { ok = true }\n");
        activity.close();

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        // The probe activity lives in a temp scripts root; run() reads
        // dr.paths.scripts at call time, so repoint it after the
        // libraries have loaded from the real root.
        prelude += QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(temp.path()));
        prelude += QStringLiteral(
            "dr.activities.register('graceful-probe',"
            "{file='graceful-probe.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // chain (user design 2026-09-13): pipe-separated steps, scripts by
    // first word, everything else to the game, Nx repeats, > forces game.
    // Forging guide "magic ingot" arithmetic (user 2026-09-14).
    void mixcalcProbeMatchesTheForgingGuide() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/mixcalc.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/mixcalc-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('mixcalc',{file='mixcalc.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("mixcalc-probe: ok"));
    }

    void chainProbeRunsPipedSteps() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/chain.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/chain-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('chain',{file='chain.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void multiWaitBehaviorProbeMatchesLichEdges() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/multi.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/multi-wait-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('multi',{file='multi.lua'})\n"
            "dr.activities.register('wait',{file='wait.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void itemsCollapsedNameMatchingResolvesGameReferences() {
        // Live Jang 2026-08-26 / crash 2026-08-27: held()/gone() must
        // resolve game-collapsed references ("jagged shaper" for "jagged
        // wood shaper") and must do it inside the engine sandbox, where
        // Lua pattern syntax is a native CPU-safety error. Running the
        // probe under EngineSession is what catches an illegal gmatch.
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/multi.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/items-collapsed-name-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void equipmentCombatItemsRejectsPreHeaderAndInterleavedChatter() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/equipment-combat-items-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(commands.count(), 1, 1000);
        QCOMPARE(commands.at(0).at(0).toString(), QStringLiteral("inv combat"));
        session.notifyText(
            "You are holding a glaes war sword in your right hand.", false);
        session.notifyText(
            "Driving in with exacting precision, Braxa jabs a glaes thrusting blade.",
            false);
        session.notifyText("All of your worn combat equipment:", false);
        session.notifyText("a lumium scale helm", false);
        session.notifyText(
            "Braxa jabs a glaes thrusting blade at a juvenile wyvern.", false);
        session.notifyText("some padded fine zenganne gloves", false);
        session.notifyText("[Use INVENTORY HELP for more options.]", false);
        session.notifyPrompt();

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("equipment-combat-items-probe: ok"));
    }

    void combatSoloBlockedAimFallsBackToBareAimWithoutSafetyStop() {
        // Brachius, umbral moth, live 2026-08-26: solo hunts have no buddy
        // contention, so ensure_target_face skips FACE and the old
        // exact-facing retry could never clear the game's "too closely
        // engaged / will have to retreat first" refusal - every solo
        // melee-close during AIM escalated to the fatal safety stop. The
        // blocked exact AIM must instead enter the implicit
        // current-opponent fallback (bare AIM), and a refused bare AIM
        // must abandon quietly so keep_away can restore range.
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-solo-aim-blocked-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        const QStringList expectedCommands = {
            QStringLiteral("aim #101"),
            QStringLiteral("aim"),
            QStringLiteral("aim"),
        };
        const QStringList responses = {
            QStringLiteral("You are too closely engaged and will have to retreat first."),
            QStringLiteral("You begin to target a void-black umbral moth."),
            QStringLiteral("You are too closely engaged and will have to retreat first."),
        };
        for (int i = 0; i < expectedCommands.size(); ++i) {
            QTRY_COMPARE_WITH_TIMEOUT(commands.count(), i + 1, 1000);
            QCOMPARE(commands.at(i).at(0).toString(), expectedCommands.at(i));
            session.notifyText(responses.at(i).toUtf8(), false);
            QTest::qWait(5);
            if (!finished.isEmpty() && !finished.last().at(0).toBool()) {
                const QList<QVariant> completion = finished.takeLast();
                QFAIL(qPrintable(completion.at(1).toString()));
            }
        }
        session.notifyPrompt();

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-solo-aim-blocked-probe: ok"));
    }

    // A creature's live claim is released the moment it is observed dead
    // (buddies must not select corpses), so corpse ownership must survive
    // as a recorded loot right — losing it made LootProcess skip every
    // identity-known kill (live 2026-08-26: no skinning/dissecting/looting
    // on all six characters).
    void combatCorpsesAreFreeForAllWithSharedProcessedFlag() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-creature-id-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-creature-id-behavior-probe: ok"));
    }

    void combatTacticsFillersRequireRoundtimeReceipt() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-tactics-receipt-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        const QStringList expectedCommands = {
            QStringLiteral("bob"), QStringLiteral("weave"),
            QStringLiteral("circle"),
        };
        for (int i = 0; i < expectedCommands.size(); ++i) {
            QTRY_COMPARE_WITH_TIMEOUT(commands.count(), i + 1, 1000);
            QCOMPARE(commands.at(i).at(0).toString(), expectedCommands.at(i));
            session.notifyText(
                "You bull-rush at an adult wyvern, colliding with it head-on.",
                false);
            QTest::qWait(100);
            QCOMPARE(commands.count(), i + 1);
            session.notifyText("Roundtime: 4 sec.", false);
        }
        session.notifyPrompt();

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-tactics-receipt-probe: ok"));
    }

    void combatSoloPacingSuppressesActiveBerserksAndAdvanceLoop() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-solo-pacing-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        session.notifyConnected();
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(commands.count(), 1, 1000);
        QCOMPARE(commands.at(0).at(0).toString(),
                 QStringLiteral("berserk tornado"));
        session.notifyText(
            "But you are already enraged with that berserk.", false);

        QTRY_COMPARE_WITH_TIMEOUT(commands.count(), 2, 1000);
        QCOMPARE(commands.at(1).at(0).toString(),
                 QStringLiteral("engage #202"));
        session.notifyText(
            "You begin to advance on a juvenile wyvern.", false);

        // The fixture is now inside the advancing attack gate.  Deliver the
        // live-caught pole-range stop transition and verify no attack/ENGAGE
        // command was emitted before it arrived.
        QTest::qWait(25);
        QCOMPARE(commands.count(), 2);
        session.notifyText(
            "The juvenile wyvern stops you from advancing any farther!", false);

        QTRY_COMPARE_WITH_TIMEOUT(commands.count(), 3, 1000);
        QCOMPARE(commands.at(2).at(0).toString(),
                 QStringLiteral("engage #202"));
        session.notifyText(
            "You are already at melee range with a juvenile wyvern.", false);
        session.notifyPrompt();

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-solo-pacing-probe: ok"));
    }

    // The Trader kiosk (fixtures/kiosk-behavior-probe.lua): STUDY and CONC
    // parsing, the tessera law, tap / top-up / sell sequencing.
    void kioskProbeServicesTheTraderKiosk() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/kiosk.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/kiosk-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('kiosk',{file='kiosk.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("kiosk-behavior-probe: ok"));
    }

    // sell-loot's Trader-kiosk branch (fixtures/sell-loot-kiosk-behavior-probe.lua):
    // kiosk room first, remove, give (quote) + give (confirm), wear; no
    // kiosk -> the furrier; partial sale / empty reserve -> hard stop.
    // Hollow Eve (Brachius 2026-09-23): the Zasele task loop and the deed sorting party.
    void zaseleProbeRunsOneTaskTurn() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/zasele.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/zasele-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('zasele',{file='zasele.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        // Every game answer and pause is faked, so the whole probe (dozens
        // of task turns) runs as one slice; live, each command pauses.
        // Judge it at 8x the 250 ms limit (4x from Brachius 2026-11-02; raised
        // with his go 2026-11-16 when the two restart cases put the probe
        // right at 1000 ms).
        struct SlowdownScope {
            SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(8); }
            ~SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(1); }
        } slowdown;
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("zasele-behavior-probe: ok"));
    }

    // sell-loot's Trader-kiosk branch (fixtures/sell-loot-zasele-behavior-probe.lua):
    // kiosk room first, remove, give (quote) + give (confirm), wear; no
    // kiosk -> the furrier; partial sale / empty reserve -> hard stop.
    void deedSortProbeRebuildsAClothRegister() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/deed-sort.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/deed-sort-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('deed-sort',{file='deed-sort.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        // Every game answer and pause is faked, so the whole probe (Brachius's
        // real platinum and quelium piles, played piece by piece) runs as one
        // slice; live, each command pauses. Judged at 8x the 250 ms limit, as
        // the zasele probe is (2026-12-01).
        struct SlowdownScope {
            SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(8); }
            ~SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(1); }
        } slowdown;
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("deed-sort-behavior-probe: ok"));
    }

    // The sorting party run (Brachius 2026-09-24): turns in name order, sortdeed
    // gives, acceptdeed accepts, nods pass the turn.
    void deedSortPartyProbeTakesATurn() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/deed-sort.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/deed-sort-party-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('deed-sort',{file='deed-sort.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("deed-sort-party-probe: ok"));
    }

    // matfetch (Brachius 2026-12-01): an exact amount out of the deed register,
    // smallest deed first, the last one cut, the leftover deeded and noted;
    // metal cut by the counted piece and melted into one ingot.
    void matfetchProbeFetchesFromTheRegister() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/matfetch.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/matfetch-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('matfetch',{file='matfetch.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        // Every game answer is faked, so the whole probe runs as one slice;
        // judged at 8x the 250 ms limit, as the deed-sort probe is.
        struct SlowdownScope {
            SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(8); }
            ~SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(1); }
        } slowdown;
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("matfetch-behavior-probe: ok"));
    }

    // Tirax 2026-12-02 (fixtures/enchant-brazier-probe.lua): Calahaan's
    // enchanting on the Copper Workroom brazier. The room search moves on
    // without touching his things and logs the players it read; enchant at
    // his brazier stops naming him.
    void enchantBrazierProbeLeavesAnotherPlayersBrazier() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/enchant.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/enchant-brazier-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('enchant',{file='enchant.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        struct SlowdownScope {
            SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(8); }
            ~SlowdownScope() { GrayEngine::LuaExecutionGuard::setProcessSlowdownFactor(1); }
        } slowdown;
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("enchant-brazier-probe: ok"));
    }

    // sell-loot's Trader-kiosk branch (fixtures/sell-loot-deed-sort-behavior-probe.lua):
    // kiosk room first, remove, give (quote) + give (confirm), wear; no
    // kiosk -> the furrier; partial sale / empty reserve -> hard stop.
    void sellLootGivesTheBundleToTheKiosk() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/sell-loot.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/sell-loot-kiosk-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral("dr.activities.register('sell-loot',{file='sell-loot.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("sell-loot-kiosk-behavior-probe: ok"));
    }

    // The one send door against the real command registry file: lookup,
    // families, verdict kinds, the FATAL stops, block reads and pass-through
    // (fixtures/command-door-behavior-probe.lua).
    void commandDoorJudgesPlainSendsByTheRegistry() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/command-door-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("command-door-behavior-probe: ok"));
    }

    // The casting library against the real registry file: positive cast
    // verdict, failure / retry / hard-stop arms, prepare classification,
    // ability routing (fixtures/spell-library-behavior-probe.lua).
    void spellLibraryJudgesCastsByTheRegistry() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/spell-library-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QCOMPARE(commands.count(), 0);
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("spell-library-behavior-probe: ok"));
    }

    void combatRitualFocusNormalizesStructuredItemsAndFailsClosed() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hunt.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/combat-ritual-focus-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy commands(&session, &GrayEngine::EngineSession::commandReady);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QSignalSpy finished(&session, &GrayEngine::EngineSession::scriptFinished);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));

        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1000);
        QVERIFY2(finished.at(0).at(0).toBool(),
                 qPrintable(finished.at(0).at(1).toString()));
        QCOMPARE(commands.count(), 0);
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("combat-ritual-focus-probe: ok"));
    }

    void favorAndOsrelMeraudPortProbeIsExecuted() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/favor.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/favor-om-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        for (const QString &activity : {
                 QStringLiteral("favor"), QStringLiteral("om")}) {
            prelude += QStringLiteral(
                "dr.activities.register('%1',{file='%1.lua'})\n")
                .arg(activity);
        }
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("favor-om-behavior-probe: ok"));
    }

    void magicTrainerOfflineProbeUsesCompactSharedConfiguration() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/utility-train.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/magic-trainers-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString prelude = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            prelude += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        prelude += QStringLiteral(
            "dr.activities.register('buffs',{file='buffs.lua'})\n"
            "dr.activities.register('utility-train',{file='utility-train.lua'})\n"
            "dr.activities.register('ward-train',{file='ward-train.lua'})\n"
            "dr.activities.register('sorcery-train',{file='sorcery-train.lua'})\n"
            "dr.activities.register('aug-train',{file='aug-train.lua'})\n");
        const QString source = prelude + QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void hospitalHealWaitsForMatchedCompletionReceipt() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/hospital-heal.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/hospital-heal-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QStringLiteral(
            "dr.activities.register('hospital-heal',"
            "{file='hospital-heal.lua'})\n");
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("hospital-heal-behavior-probe: ok"));
    }

    void yiamuraLifecycleLatchesRaiseAndClaimsObserver() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/yiamura.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/yiamura-behavior-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    // Tirax 2026-10-06: deposit all, withdraw whole platinum, hard stops.
    void moneyTopUpDepositsAllAndWithdrawsWholePlatinum() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/yiamura.lua");
        const QString probePath = QFINDTESTDATA(
            "fixtures/money-top-up-probe.lua");
        QVERIFY(!script.isEmpty());
        QVERIFY(!probePath.isEmpty());
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::ReadOnly | QIODevice::Text));

        GrayEngine::EngineSession session;
        const QString scriptsRoot = QFileInfo(script).dir().path();
        session.setScriptsRoot(scriptsRoot);
        QString error;
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(libraries.filePath(library)));
        }
        source += QString::fromUtf8(probe.readAll());
        QVERIFY2(session.run(source, &error), qPrintable(error));
    }

    void townServicesResolveCurrentTownAndNearestFinancedGemshop() {
        const QString script = QFINDTESTDATA(
            "../deploy/common/scripts/pick.lua");
        QVERIFY(!script.isEmpty());
        const QString scriptsRoot = QFileInfo(script).dir().path();

        GrayEngine::EngineSession session;
        session.setScriptsRoot(scriptsRoot);
        QString source = QStringLiteral("dr.paths={scripts=[=[%1]=]}\n")
            .arg(QDir::fromNativeSeparators(scriptsRoot));
        QDir libraries(QDir(scriptsRoot).filePath(QStringLiteral("lib")));
        const QStringList libraryFiles = libraries.entryList(
            QStringList() << QStringLiteral("*.lua"), QDir::Files,
            QDir::Name);
        QVERIFY(!libraryFiles.isEmpty());
        for (const QString &library : libraryFiles) {
            source += QStringLiteral("assert(loadfile([=[%1]=], 't'))()\n")
                .arg(QDir::fromNativeSeparators(
                    libraries.filePath(library)));
        }
        source += QStringLiteral(R"LUA(
local here = 2014101
dr.state = function() return {room={number=tostring(here)}} end
dr.field = function(path) return dr.state()[path] end
local preferred_financed = 3093066
dr.travel.route = function(options)
  local destination = tonumber(options.to)
  if destination == preferred_financed then
    return {ok=true,total_cost_ms=10}
  end
  if destination == 2014101 then
    return {ok=true,total_cost_ms=20}
  end
  if destination == 2014036 or destination == 2014051
      or destination == 2014040 or destination == 2017413 then
    return {ok=true,total_cost_ms=30}
  end
  return {ok=true,total_cost_ms=100000 + destination}
end

local town, why = dr.services.current({required={
  'bank','locksmith','locksmith_npc','lockpick_costs'}})
assert(town, why)
assert(town.town == 'Shard' and town.bank == 2014101)
assert(town.locksmith == 2014036 and town.locksmith_npc == 'Kilam')
assert(town.default_lockpick == 'stout iron')
assert(town.lockpick_costs['stout iron'] == 270)

local normal, normal_why = dr.services.normal_gemshop()
assert(normal, normal_why)
assert(normal.town == 'Shard' and normal.room == 2014051)
assert(normal.npc == 'Fatimi')

local financed, financed_why = dr.services.financed_gemshop()
assert(financed, financed_why)
assert(financed.room == 3093066 and financed.npc == 'Zhendil')

preferred_financed = 1060281
financed, financed_why = dr.services.financed_gemshop()
assert(financed, financed_why)
assert(financed.room == 1060281 and financed.npc == 'Barberry')
dr.log('town-services-probe: ok')
)LUA");
        QSignalSpy output(&session, &GrayEngine::EngineSession::scriptOutput);
        QString error;
        QVERIFY2(session.run(source, &error), qPrintable(error));
        QVERIFY(!output.isEmpty());
        QCOMPARE(output.takeLast().at(0).toString(),
                 QStringLiteral("town-services-probe: ok"));
    }
};

QTEST_MAIN(EngineLuaSessionTest)
#include "tst_engine_lua_session.moc"
