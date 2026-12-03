#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QSignalSpy>
#include <QElapsedTimer>

#include "commandrouter.h"
#include "luaengine.h"
#include "nativematcher.h"
#include "sessionstate.h"

class EngineLuaTest : public QObject {
    Q_OBJECT

private slots:
    void exposesHandsCreaturesAndSpellState() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setHand("right", "a steel sword", "sword", "12345");
        state.setHand("left", "Empty", "", "");
        QList<GrayEngine::SessionState::CreatureRecord> creatures;
        GrayEngine::SessionState::CreatureRecord musk;
        musk.existId = "120120457";
        musk.flags = QStringList() << "hostile" << "stunned";
        creatures.append(musk);
        state.replaceCreatures(creatures);
        state.setActiveSpells(QStringList()
                              << "Khri Sagacity  (12 roisaen)"
                              << "See the Wind");
        state.setPreparedSpell("Ethereal Shield");
        state.replaceKnownAbilities(
            QStringList() << "Moonblade" << "Vanish",
            QStringList() << "Sorcerous Patterns");

        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        QVERIFY2(engine.run(R"lua(
local hands = dr.hands()
assert(hands.right.id == '12345' and hands.right.noun == 'sword')
assert(not hands.right.empty)
assert(hands.left.empty)
local list = dr.creatures()
assert(#list == 1 and list[1].id == '120120457')
assert(list[1].display_name == '' and list[1].noun == '')
assert(list[1].room_uid == '' and list[1].observation_generation == 0)
assert(not list[1].identity_known)
assert(list[1].flags.hostile and list[1].flags.stunned)
assert(not list[1].flags.dead)
local spells = dr.active_spells()
assert(#spells == 2)
assert(spells[1].name == 'Khri Sagacity' and spells[1].remaining == 12)
assert(spells[2].name == 'See the Wind' and spells[2].remaining == nil)
assert(dr.prepared_spell() == 'Ethereal Shield')
local known = dr.known_abilities()
assert(known.observed and known.Moonblade and known.Vanish)
assert(known.feats[1] == 'Sorcerous Patterns')
)lua", &error), qPrintable(error));
    }

    void persistsScriptVarsAcrossEngines() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        QString error;
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Brachius");
            QVERIFY2(engine.run(R"lua(
assert(dr.vars.set('repair', { pending = true, tickets = 15,
                               shields = { 'battle-worn shield' } }))
assert(dr.vars.set('simple', 'hello'))
)lua", &error), qPrintable(error));
        }
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Brachius");
            QVERIFY2(engine.run(R"lua(
local repair = dr.vars.get('repair')
assert(repair.pending == true and repair.tickets == 15)
assert(repair.shields[1] == 'battle-worn shield')
assert(dr.vars.get('simple') == 'hello')
assert(dr.vars.get('missing') == nil)
assert(dr.vars.set('simple', nil))
assert(dr.vars.get('simple') == nil)
)lua", &error), qPrintable(error));
        }
        // Character isolation: another character sees nothing.
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Tirax");
            QVERIFY2(engine.run(
                "assert(dr.vars.get('repair') == nil)", &error),
                qPrintable(error));
        }
    }

    void migratesLegacySharedScriptVarsFile() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        // Seed the legacy shared-file shape (pre 2026-08-30): one JSON
        // document with a section per character.
        {
            QFile legacy(QDir(directory.path())
                             .filePath("script-vars.json"));
            QVERIFY(legacy.open(QIODevice::WriteOnly));
            legacy.write(R"({
  "Brachius": { "ct_warhorn": { "last": 5 }, "old_key": "keep" },
  "Tirax": { "tithe_timer": 123 }
})");
        }
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        QString error;
        // Reads fall back to the legacy section before any write.
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Brachius");
            QVERIFY2(engine.run(R"lua(
assert(dr.vars.get('ct_warhorn').last == 5)
assert(dr.vars.get('old_key') == 'keep')
assert(dr.vars.set('new_key', 'fresh'))
)lua", &error), qPrintable(error));
        }
        // The write created the per-character file carrying legacy state
        // plus the new key; a delete there must stay deleted (no legacy
        // resurrection) while other characters still migrate lazily.
        QVERIFY(QFileInfo::exists(QDir(directory.path())
                                      .filePath("script-vars-Brachius.json")));
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Brachius");
            QVERIFY2(engine.run(R"lua(
assert(dr.vars.get('new_key') == 'fresh')
assert(dr.vars.get('old_key') == 'keep')
assert(dr.vars.set('old_key', nil))
assert(dr.vars.get('old_key') == nil)
)lua", &error), qPrintable(error));
        }
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Brachius");
            QVERIFY2(engine.run(
                "assert(dr.vars.get('old_key') == nil)", &error),
                qPrintable(error));
        }
        {
            GrayEngine::LuaEngine engine(&router, &state);
            engine.setScriptVarsDirectory(directory.path(), "Tirax");
            QVERIFY2(engine.run(
                "assert(dr.vars.get('tithe_timer') == 123)", &error),
                qPrintable(error));
        }
    }

    void readsGearThroughProviderAndRunsStopHooks() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        engine.setGearProvider([]() {
            GrayEngine::GearConfigurationParseResult result;
            result.ok = true;
            result.configuration.adjustableTongs = true;
            GrayEngine::GearConfigurationItem item;
            item.description = "glaes war sword";
            item.adjective = "war";
            item.noun = "sword";
            item.category = "weapon";
            GrayEngine::GearConfigurationItem tool;
            tool.description = "awl with a sturdy osage handle";
            tool.noun = "awl";
            tool.category = "tool";
            tool.belt = "tailor's belt";
            tool.repairOverride = "never";
            result.configuration.items << item << tool;
            GrayEngine::GearConfigurationBelt belt;
            belt.name = "tailor's belt";
            result.configuration.belts << belt;
            GrayEngine::GearConfigurationBelt typed;
            typed.name = "white bourde carpenter's belt";
            typed.adjective = "carp";
            typed.noun = "belt";
            result.configuration.belts << typed;
            return result;
        });
        QString error;
        QVERIFY2(engine.run(R"lua(
local gear = dr.gear.list()
assert(gear.adjustable_tongs == true)
assert(#gear.items == 2)
assert(gear.items[1].adjective == 'war' and gear.items[1].noun == 'sword')
assert(gear.items[2].belt == "tailor's belt")
assert(gear.items[2].repair == 'never')
assert(#gear.belts == 2 and gear.belts[1].name == "tailor's belt")
assert(gear.belts[1].reference == gear.belts[1].name)
assert(gear.belts[2].adjective == "carp" and gear.belts[2].noun == "belt")
assert(gear.belts[2].reference == "carp belt")
dr.on_stop(function() dr.send('stow left') end)
)lua", &error), qPrintable(error));
        // The script finished; its stop hook must have queued the send.
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("stow left"));
    }

    void loadsSharedLibrariesBeforeScripts() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            QFile library(directory.path() + "/10-items.lua");
            QVERIFY(library.open(QIODevice::WriteOnly));
            library.write("items = { greeting = function() return 'hi' end }");
        }
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        engine.setLibraryDirectory(directory.path());
        QString error;
        QVERIFY2(engine.run("assert(items.greeting() == 'hi')", &error),
                 qPrintable(error));
    }

    void exposesSessionApiAndQueuesScriptCommands() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setPromptVisible(true);
        state.setVital("health", "100");
        state.setRoundtime(0);
        state.setRoomTitle("The Crossing");
        state.setRoomNumber("2030044");
        state.setRoomDescription("A flowered path.");
        state.setRoomObjects("a sturdy white bridge");
        state.setRoomPlayers("a traveler");
        state.setRoomExits("east");
        state.setRoomExtra("A river rushes nearby.");
        state.setStatus("stunned", "false");
        state.setCombatText("You swing at a goblin.");
        state.setInventory(QStringList() << "a leather pack" << "a steel sword");
        state.setContainer(QStringList() << "a red gem pouch");

        GrayEngine::LuaEngine engine(&router, &state);
        QSignalSpy output(&engine, &GrayEngine::LuaEngine::scriptOutput);
        QString error;
        QVERIFY2(engine.run("assert(dr.field('prompt_visible')); assert(dr.vital('health') == '100'); assert(dr.field('roundtime_ms') == 0); local room = dr.field('room'); assert(room.title == 'The Crossing'); assert(room.number == '2030044'); assert(room.description == 'A flowered path.'); assert(room.objects == 'a sturdy white bridge'); assert(room.players == 'a traveler'); assert(room.exits == 'east'); assert(room.extra == 'A river rushes nearby.'); assert(dr.status('stunned') == 'false'); assert(dr.field('combat_text') == 'You swing at a goblin.'); local inv = dr.state().inventory.items; assert(#inv == 2 and inv[1].display_name == 'a leather pack'); local cont = dr.state().container.items; assert(#cont == 1 and cont[1].display_name == 'a red gem pouch'); assert(dr.inventory_contains('sword')); assert(not dr.inventory_contains('shield')); assert(dr.container_contains('red gem')); assert(not dr.container_contains('blue gem')); dr.log('room', room.title, room.exits); dr.send('look')", &error), qPrintable(error));

        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
        QCOMPARE(output.count(), 1);
        QCOMPARE(output.takeFirst().at(0).toString(), QString("room\tThe Crossing\teast"));
    }

    // Strict snapshot reads (2026-08-13): a typo errors naming the field,
    // a declared-but-absent value reads nil, snapshots are read-only, and
    // dr.field/dr.schema validate against the same declaration.
    void rejectsUnknownStateFieldsAndKeepsDeclaredAbsentAsNil() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setRoomNumber("10028");
        state.setInventory(QStringList() << QStringLiteral("a steel sword"));
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        const char* source = R"lua(
local function contains(text, needle)
  return string.find(tostring(text), needle, 1, true) ~= nil
end

local ok, err = pcall(function() return dr.state().room_number end)
assert(not ok, "typo read should error")
assert(contains(err, "unknown field 'room_number'"), tostring(err))
assert(contains(err, "dr.schema"), tostring(err))

local ok2, err2 = pcall(function() return dr.state().room.numbre end)
assert(not ok2 and contains(err2,
  "unknown field 'numbre' in dr.state().room; see dr.schema()"), tostring(err2))

local ok_nested, err_nested = pcall(function()
  return dr.state().inventory.items[1].nmae
end)
assert(not ok_nested and contains(err_nested,
  "unknown field 'nmae' in dr.state().inventory.items[]; see dr.schema()"),
  tostring(err_nested))

assert(dr.state().room.number == "10028")
assert(dr.field("room.number") == "10028")

-- Writing a MISSING field is a typo and errors; overwriting a present
-- key only edits the script's local snapshot copy and stays legal.
local ok3, err3 = pcall(function() dr.state().room.numbre = "1" end)
assert(not ok3 and contains(err3,
       "cannot set unknown field 'numbre' in dr.state().room snapshot"),
       tostring(err3))
local copy = dr.state()
copy.room.number = "override"
assert(copy.room.number == "override")
assert(dr.state().room.number == "10028", "engine state must be untouched")

local ok4, err4 = pcall(function() return dr.field("room.numbre") end)
assert(not ok4 and contains(err4, "unknown field 'numbre'"), tostring(err4))

local schema = dr.schema()
assert(schema.schema_version == 1)
local found = false
for _, path in ipairs(schema.paths) do
  if path == "room.number" then found = true end
end
assert(found, "schema paths must list room.number")
)lua";
        const bool strictOk = engine.run(QString::fromUtf8(source), &error);
        QVERIFY2(strictOk, qPrintable(error));
    }

    void reportsSyntaxAndRuntimeErrors() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("this is not valid Lua", &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!engine.run("error('script failure')", &error));
        QVERIFY(error.contains("script failure"));
    }

    void cachesBoundedNativeRegularExpressions() {
        GrayEngine::NativeMatcher matcher;
        GrayEngine::NativeMatchResult first = matcher.match(
            QStringLiteral("musk\\s+hog"), QStringLiteral("a musk hog"));
        QVERIFY(first.valid);
        QVERIFY(first.matched);
        QCOMPARE(matcher.cacheSize(), 1);
        GrayEngine::NativeMatchResult second = matcher.match(
            QStringLiteral("musk\\s+hog"), QStringLiteral("another musk hog"));
        QVERIFY(second.matched);
        QCOMPARE(matcher.cacheSize(), 1);
        GrayEngine::NativeMatchResult insensitive = matcher.match(
            QStringLiteral("musk\\s+hog"), QStringLiteral("MUSK HOG"), true);
        QVERIFY(insensitive.matched);
        QCOMPARE(matcher.cacheSize(), 2);
    }

    void exposesNativeMatchAndCapturesToLua() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString script = QStringLiteral(
            "assert(dr.match([[musk\\s+hog]], 'MUSK hog', true)); "
            "assert(not dr.match('goblin', 'musk hog')); "
            "local c = dr.captures([[Room Number:\\s*(\\d+)]], 'Room Number: 2030044'); "
            "assert(c and c[1] == 'Room Number: 2030044' and c[2] == '2030044')");
        QVERIFY2(engine.run(script, &error), qPrintable(error));
    }

    void rejectsInvalidAndAllowsZeroLengthDirectPatterns() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        QVERIFY(!engine.run("dr.match('(', 'text')", &error));
        QVERIFY(error.contains(QStringLiteral("invalid regular expression")));
        error.clear();
        QVERIFY2(engine.run("assert(dr.match('.*?', 'text'))", &error), qPrintable(error));
    }

    void reportsDirectNativeRegexExecutionLimits() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString input(256, QLatin1Char('a'));
        const QString script = QStringLiteral("dr.match([=[^(a+)+$]=], %1)")
                                   .arg(QStringLiteral("[=[%1!]=]").arg(input));

        QVERIFY(!engine.run(script, &error));
        QVERIFY(error.contains(QStringLiteral("match limit")));
    }

    void exposesStructuredBoundedHistoryToLua() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        engine.notifyText("OLD MATCH", false);
        engine.notifyText("middle", false);
        engine.notifyText("new match", false);
        QString error;

        const QString script = QStringLiteral(
            "local r=dr.history({maximum_lines=2,patterns={'match'},case_insensitive=true}); "
            "assert(r.reason=='complete'); assert(#r.lines==1 and r.lines[1]=='new match'); "
            "assert(r.maximum_lines==2 and r.available_line_count==3); "
            "assert(r.scanned_line_count==2 and not r.retention_truncated); "
            "local bad=dr.history({maximum_lines=1025}); "
            "assert(bad.reason=='invalid_request' and #bad.lines==0)");
        QVERIFY2(engine.run(script, &error), qPrintable(error));
    }

    void rejectsMalformedHistoryOptionsBeforeQuery() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("dr.history({patterns={4}})", &error));
        QVERIFY(error.contains(QStringLiteral("strings")));
        error.clear();
        QVERIFY(!engine.run("dr.history({case_insensitive='yes'})", &error));
        QVERIFY(error.contains(QStringLiteral("boolean")));
    }

    void exposesScriptLocalNamedResponseWatches() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString script = QStringLiteral(
            "assert(dr.watch.add('drop', {{pattern='^Never$'}, "
            "{pattern=[=[^your (?<item>.+) falls\\.$]=],case_insensitive=true}})); "
            "assert(dr.watch.get('drop').reason=='pending'); dr.wait_prompt(); "
            "local r=dr.watch.get('drop'); assert(r.reason=='match'); "
            "assert(r.pattern_index==2 and r.named.item=='steel sword'); "
            "assert(dr.watch.reset('drop')); assert(dr.watch.get('drop').reason=='pending'); "
            "assert(dr.watch.set('drop',true)); assert(dr.watch.get('drop').reason=='set'); "
            "assert(dr.watch.set('drop',false)); assert(dr.watch.get('drop').reason=='pending'); "
            "assert(dr.watch.remove('drop')); assert(dr.watch.get('drop')==nil); "
            "dr.send('watch-ok')");

        QVERIFY2(engine.run(script, &error), qPrintable(error));
        engine.notifyText(QByteArray("YOUR steel sword falls."), false);
        QVERIFY(engine.isRunning());
        engine.notifyPrompt();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QStringLiteral("watch-ok"));
    }

    void rejectsMalformedResponseWatchDefinitions() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("dr.watch.add('bad', {{case_insensitive=true}})", &error));
        QVERIFY(error.contains(QStringLiteral("pattern")));
        error.clear();
        QVERIFY(!engine.run("dr.watch.add('', 'x')", &error));
        QVERIFY(error.contains(QStringLiteral("name")));
        error.clear();
        QVERIFY(!engine.run("dr.watch.add('bad', 'x', {unknown=true})", &error));
        QVERIFY(error.contains(QStringLiteral("unsupported")));
        error.clear();
        QVERIFY(!engine.run("dr.watch.add('bad', string.rep('x', 257))", &error));
        QVERIFY(error.contains(QStringLiteral("at most 256 UTF-8 bytes")));
        error.clear();
        QVERIFY(!engine.run(
            "local p={} for i=1,64 do p[i]='x' end "
            "for i=1,9 do dr.watch.add('watch-'..i,p) end", &error));
        QVERIFY(error.contains(QStringLiteral("at most 512 active patterns")));
    }

    void clearsResponseWatchesAfterFailureAndStop() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("dr.watch.add('failed','x'); error('boom')", &error));
        QVERIFY(error.contains(QStringLiteral("boom")));
        error.clear();
        QVERIFY2(engine.run("assert(dr.watch.get('failed')==nil)", &error),
                 qPrintable(error));

        QVERIFY2(engine.run("dr.watch.add('stopped','x'); dr.wait_prompt()", &error),
                 qPrintable(error));
        engine.stop();
        QVERIFY2(engine.run("assert(dr.watch.get('stopped')==nil)", &error),
                 qPrintable(error));
    }

    void rejectsOversizedScriptLogPayloads() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QSignalSpy output(&engine, &GrayEngine::LuaEngine::scriptOutput);
        QString error;

        QVERIFY2(engine.run("dr.log(string.rep('x', 65536))", &error),
                 qPrintable(error));
        QCOMPARE(output.count(), 1);
        QCOMPARE(output.takeFirst().at(0).toString().toUtf8().size(), 65536);

        QVERIFY(!engine.run("dr.log(string.rep('x', 65537))", &error));
        QVERIFY(error.contains(QStringLiteral("dr.log output exceeds")));

        QStringList arguments;
        for (int index = 0; index < 65; ++index) arguments.append(QStringLiteral("'x'"));
        error.clear();
        QVERIFY(!engine.run(
            QStringLiteral("dr.log(%1)").arg(arguments.join(QLatin1Char(','))), &error));
        QVERIFY(error.contains(QStringLiteral("at most 64 arguments")));
    }

    void resumesAtPromptWithoutPolling() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_prompt(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyPrompt();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void commandRequiresTheSessionOwnedResponseBoundary() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY(!engine.run("dr.command('look')", &error));
        QVERIFY(error.contains(QStringLiteral("EngineSession response owner")));
        QVERIFY(!engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);
    }

    void resumesWhenRoundtimeEnds() {
        // Exact-endpoint contract (2026-08-19, user decision): the wait
        // ends AT the roundtime endpoint, Lich checkrt-style — the former
        // Warlock +1s margin is retired. The engine send layer's
        // rebuff re-send covers clock skew.
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setRoundtime(700);
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        QElapsedTimer elapsed;
        elapsed.start();

        QVERIFY2(engine.run("dr.wait_roundtime(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 1600);
        const qint64 waited = elapsed.elapsed();
        QVERIFY(waited >= 600);
        QVERIFY(waited < 1500);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenCastRoundtimeEnds() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        state.setCastRoundtime(1200);
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_prep(); dr.send('cast')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        state.setCastRoundtime(0);
        engine.notifyCastRoundtime(0);
        QCOMPARE(router.pendingCount(), 1);
        const auto cast = router.takeNext();
        QCOMPARE(cast.text, QString("cast"));
        engine.notifyCommandDispatched(cast.owner);
        engine.notifyPrompt();

        // No prep pending: wait_prep returns immediately.
        QVERIFY2(engine.run("dr.wait_prep(); dr.send('done')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("done"));
    }

    void exposesCharacterName() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        // No character configured: empty string, never nil.
        QVERIFY2(engine.run("assert(dr.character() == '')", &error),
                 qPrintable(error));

        engine.setScriptVarsDirectory(QString(), QStringLiteral("Braxa"));
        QVERIFY2(engine.run("assert(dr.character() == 'Braxa')", &error),
                 qPrintable(error));
    }

    void resumesWhenRoomSnapshotUpdates() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_room(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        state.setRoomTitle("A Flowered Path");
        engine.notifyRoom();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenInventoryAndContainerSnapshotsUpdate() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_inventory(); dr.wait_container(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyInventory();
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyContainer();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void inventoryWaitFallsBackToPrompt() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_inventory(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyPrompt();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void containerWaitFallsBackToPrompt() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_container(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyPrompt();
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenCombatUpdates() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_combat(); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyCombat("A goblin swings at you.");
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenTheRequestedVitalUpdates() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_vital('health'); dr.send('look')", &error), qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyVital("mana", "80");
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyVital("health", "90");
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenRawTextContainsTheRequestedPhrase() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_text('You are stunned'); dr.send('look')", &error),
                 qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyText(QByteArray("The blow lands."), false);
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyText(QByteArray("You are STUNNED."), true);
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenRawTextPhraseSpansUpdates() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_text('You are stunned'); dr.send('look')", &error),
                 qPrintable(error));
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyText(QByteArray("You are "), false);
        QVERIFY(engine.isRunning());
        QCOMPARE(router.pendingCount(), 0);

        engine.notifyText(QByteArray("STUNNED."), true);
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void resumesWhenNativeRegexSpansRawTextUpdates() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_regex([[You\\s+are\\s+(STUNNED|WEBBED)]], true); dr.send('look')", &error),
                 qPrintable(error));
        engine.notifyText(QByteArray("You "), false);
        QVERIFY(engine.isRunning());
        engine.notifyText(QByteArray("ARE stunned."), true);
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void returnsStructuredOrderedNativeRegexResultFromNormalizedText() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString script = QStringLiteral(
            "local r = dr.wait_regex({[[never]], [[You get (?<item>.+)\\.]]}, "
            "  {case_insensitive=true, scope='buffer'}); "
            "assert(r.reason == 'match' and r.pattern_index == 2); "
            "assert(r.match == 'You GET a sword.' and r.captures[2] == 'a sword'); "
            "assert(r.named.item == 'a sword' and r.start_sequence < r.end_sequence); "
            "dr.send('structured')");

        QVERIFY2(engine.run(script, &error), qPrintable(error));
        engine.notifyText(QByteArray("<span class=\"bold\">You GET </span>"), false);
        QVERIFY(engine.isRunning());
        engine.notifyText(QByteArray("a sword."), false);
        QCOMPARE(router.takeNext().text, QString("structured"));
    }

    void returnsStructuredNativeRegexExecutionFailure() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString script = QStringLiteral(
            "local r=dr.wait_regex([=[^(a+)+$]=]); "
            "assert(r.reason=='regex_error'); "
            "assert(r.regex_failure=='match_limit'); "
            "assert(string.find(r.error,'match limit')); "
            "dr.send('regex-limited')");

        QVERIFY2(engine.run(script, &error), qPrintable(error));
        engine.notifyText(
            (QString(256, QLatin1Char('a')) + QLatin1Char('!')).toUtf8(), false);
        QCOMPARE(router.pendingCount(), 1);
        QCOMPARE(router.takeNext().text, QStringLiteral("regex-limited"));
    }

    void returnsPromptDisconnectAndTimeoutReasons() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run(
            "local r=dr.wait_regex('never',{complete_on_prompt=true}); "
            "assert(r.reason=='prompt'); dr.send('prompt-result')", &error), qPrintable(error));
        engine.notifyPrompt();
        const auto promptResult = router.takeNext();
        QCOMPARE(promptResult.text, QString("prompt-result"));
        engine.notifyCommandDispatched(promptResult.owner);
        engine.notifyPrompt();

        QVERIFY2(engine.run(
            "local r=dr.wait_regex('never'); assert(r.reason=='disconnected'); "
            "dr.send('disconnect-result')", &error), qPrintable(error));
        engine.notifyDisconnected();
        const auto disconnectResult = router.takeNext();
        QCOMPARE(disconnectResult.text, QString("disconnect-result"));
        engine.notifyCommandDispatched(disconnectResult.owner);
        engine.notifyPrompt();

        QVERIFY2(engine.run(
            "local r=dr.wait_regex('never',{timeout_ms=10}); assert(r.reason=='timeout'); "
            "dr.send('timeout-result')", &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(router.pendingCount(), 1, 1000);
        QCOMPARE(router.takeNext().text, QString("timeout-result"));
    }

    void runsLuaScriptFile() {
        QTemporaryFile file;
        QVERIFY(file.open());
        file.write("dr.send('look')");
        file.flush();

        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        QVERIFY2(engine.runFile(file.fileName(), &error), qPrintable(error));
        QCOMPARE(router.takeNext().text, QString("look"));
    }

    void stopsSuspendedScriptAndAllowsReplacement() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;

        QVERIFY2(engine.run("dr.wait_prompt(); dr.send('stale')", &error), qPrintable(error));
        QVERIFY(engine.isRunning());
        engine.stop();
        QVERIFY(!engine.isRunning());

        QVERIFY2(engine.run("dr.send('replacement')", &error), qPrintable(error));
        QCOMPARE(router.takeNext().text, QString("replacement"));
    }
};

QTEST_MAIN(EngineLuaTest)
#include "tst_engine_lua.moc"
