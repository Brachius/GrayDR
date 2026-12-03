#include <QtTest/QtTest>
#include <QTemporaryFile>

#include "runtimecoordinator.h"
#include "characterruntime.h"
#include "enginesession.h"
#include "commandrouter.h"
#include "luaengine.h"
#include "headlessconnection.h"
#include "gamedataservice.h"
#include "configurationservice.h"
#include "travelgraph.h"
#include "travelsession.h"

namespace {

class RuntimeGameDataStub final : public GrayEngine::GameDataService {
public:
    GrayEngine::GameDataPackInfo packInfo() const override {
        GrayEngine::GameDataPackInfo info;
        info.schemaVersion = 2;
        info.generation = 1;
        info.sourceSha256 = QByteArray(64, 'a');
        info.spellCount = 1;
        return info;
    }

    GrayEngine::SpellLookupResult lookupSpell(
            const GrayEngine::SpellLookupQuery &) override {
        ++lookupCalls;
        GrayEngine::SpellLookupResult result;
        result.packGeneration = 1;
        result.found = true;
        result.spell.name = QStringLiteral("Runtime Spell");
        return result;
    }

    GrayEngine::SpellPageResult findSpells(
            const GrayEngine::SpellPageQuery &) override {
        GrayEngine::SpellPageResult result;
        result.packGeneration = 1;
        return result;
    }

    GrayEngine::RecipePageResult findRecipes(
            const GrayEngine::RecipePageQuery &) override {
        GrayEngine::RecipePageResult result;
        result.packGeneration = 1;
        return result;
    }

    int lookupCalls = 0;
};

class RuntimeConfigurationStub final : public GrayEngine::ConfigurationService {
public:
    GrayEngine::ConfigurationReloadResult reload() override { return {}; }
    GrayEngine::ConfigurationScopeSnapshot snapshot(
            const QString &, QString *) override { return {}; }
    QList<GrayEngine::ConfigurationValidationIssue> validate(
            const QString &, quint64,
            const QList<GrayEngine::ConfigurationEdit> &) override { return {}; }
    GrayEngine::ConfigurationCommitResult commit(
            const QString &, quint64,
            const QList<GrayEngine::ConfigurationEdit> &) override { return {}; }
    GrayEngine::ConfigurationLookupResult lookup(
            const QString &scopeId, const QString &fieldId) override {
        ++lookupCalls;
        lastScope = scopeId;
        GrayEngine::ConfigurationLookupResult result;
        if (fieldId != QStringLiteral("combat.retreat_health")) {
            return GrayEngine::ConfigurationLookupResult::failure(
                    GrayEngine::ConfigurationReadError::UnknownField);
        }
        result.value = scopeId.mid(QStringLiteral("character:").size());
        result.revision = 1;
        return result;
    }

    int lookupCalls = 0;
    QString lastScope;
};

} // namespace

class EngineRuntimeTest : public QObject {
    Q_OBJECT

private slots:
    void learnsKnownAbilitiesFromEveryLichAbilityFormat() {
        GrayEngine::EngineSession session;

        session.notifyText("You recall the spells you have learned from your training.", false);
        session.notifyText("In the chapter entitled \"Analogous Patterns\", you have notes on the Manifest Force [maf] and Gauge Flow [gaf] spells.", false);
        session.notifyText("You have temporarily memorized the Tailwind [tw] spell.", false);
        session.notifyText("You recall proficiency with the magic feats of Sorcerous Patterns, Alternate Preparation and Augmentation Mastery.", false);
        session.notifyText("You can use SPELL STANCE [HELP] to view or modify your spellcasting preferences.", false);
        auto known = session.state()->knownAbilities();
        QVERIFY(known.observed);
        QVERIFY(known.abilities.contains(QStringLiteral("Manifest Force")));
        QVERIFY(known.abilities.contains(QStringLiteral("Gauge Flow")));
        QVERIFY(known.abilities.contains(QStringLiteral("Tailwind")));
        QVERIFY(known.feats.contains(QStringLiteral("Augmentation Mastery")));

        session.notifyText("You recall the spells you have learned from your training.", false);
        session.notifyText("<output class=\"mono\"/>", false);
        session.notifyText("     maf  Manifest Force                  Slot(s): 1   Min Prep: 1     Max Prep: 100", false);
        session.notifyText("      gaf  Gauge Flow                     Slot(s): 2   Min Prep: 5     Max Prep: 100", false);
        session.notifyText("You can use SPELL STANCE [HELP] to view or modify your spellcasting preferences.", false);
        known = session.state()->knownAbilities();
        QCOMPARE(known.abilities.size(), 2);
        QVERIFY(known.abilities.contains(QStringLiteral("Manifest Force")));

        session.notifyText("You know the Berserks: Avalanche, Drought.", false);
        session.notifyText("<popBold/>You know the Forms:<pushBold/> Monkey.", false);
        session.notifyText("<popBold/>You know the Masteries:<pushBold/> Juggernaut, Duelist.", false);
        session.notifyText("You recall that you have 0 training sessions remaining with the Guild.", false);
        known = session.state()->knownAbilities();
        QVERIFY(known.abilities.contains(QStringLiteral("Avalanche")));
        QVERIFY(known.abilities.contains(QStringLiteral("Monkey")));
        QVERIFY(known.feats.contains(QStringLiteral("Duelist")));

        session.notifyText("From the Subtlety tree, you know the following khri: Darken (Aug), Dampen (Util/Ward)", false);
        session.notifyText("From the Finesse tree, you know the following khri: Hasten (Util), Safe (Aug).", false);
        session.notifyText("You have 7 available slots.", false);
        known = session.state()->knownAbilities();
        QVERIFY(known.abilities.contains(QStringLiteral("Darken")));
        QVERIFY(known.abilities.contains(QStringLiteral("Safe")));
        QVERIFY(!known.abilities.contains(QStringLiteral("Darken (Aug)")));

        session.notifyDisconnected();
        QVERIFY(!session.state()->knownAbilities().observed);
        QVERIFY(session.state()->knownAbilities().abilities.isEmpty());
    }

    void wiresOneSharedTravelGraphIntoEveryCharacterRuntime() {
        GrayEngine::TravelGraph graph;
        for (qint64 id = 1; id <= 2; ++id) {
            GrayEngine::TravelRoom room;
            room.roomId = id;
            QVERIFY(graph.addRoom(room).accepted);
        }
        GrayEngine::TravelEdge edge;
        edge.fromRoomId = 1;
        edge.toRoomId = 2;
        edge.action.kind = GrayEngine::TravelActionKind::Direction;
        edge.action.direction = GrayEngine::TravelDirection::North;
        edge.cost.ms = 200;
        edge.cost.provenance = GrayEngine::TravelCostProvenance::Measured;
        QVERIFY(graph.addEdge(edge).accepted);

        GrayEngine::RuntimeCoordinator coordinator;
        // Applied to characters added before AND after the graph is set.
        GrayEngine::CharacterRuntime* early =
                coordinator.addCharacter(QStringLiteral("travel-early"));
        coordinator.setTravelGraph(&graph);
        GrayEngine::CharacterRuntime* late =
                coordinator.addCharacter(QStringLiteral("travel-late"));
        for (GrayEngine::CharacterRuntime* runtime : {early, late}) {
            QVERIFY(runtime != nullptr);
            GrayEngine::TravelSession* travel =
                    runtime->connection()->travelSession();
            QVERIFY(travel != nullptr);
            QString error;
            // The full Lua chain is wired: graph queries answer and the
            // movement call reaches this character's own conductor.
            QVERIFY2(runtime->lua()->run(QStringLiteral(R"lua(
local resolved = dr.travel.resolve({ room_id = 2 })
assert(resolved.resolved == true)
local idle = dr.travel.status()
assert(idle.active == false and idle.reason == 'not_started')
local blind = dr.travel.start({ room_id = 2 })
assert(blind.started == false and blind.reason == 'unknown_location')
)lua"), &error), qPrintable(error));
            // Feed a parser-shaped room identity, travel one step's worth
            // of start/cancel through the real per-character conductor.
            travel->onRoomNumber(QStringLiteral("1"));
            QVERIFY2(runtime->lua()->run(QStringLiteral(R"lua(
local began = dr.travel.start({ room_id = 2 })
assert(began.started == true and began.step_count == 1)
local active = dr.travel.status()
assert(active.active == true and active.destination == 2)
assert(dr.travel.cancel() == true)
assert(dr.travel.status().reason == 'cancelled')
)lua"), &error), qPrintable(error));
        }
    }

    void sharesOneGameDataServiceAcrossSixtyFourCharacterRuntimes() {
        RuntimeGameDataStub gameDataService;
        RuntimeConfigurationStub configurationService;
        GrayEngine::RuntimeCoordinator coordinator(
                &gameDataService, &configurationService);
        QCOMPARE(coordinator.gameDataService(), &gameDataService);
        QCOMPARE(coordinator.configurationService(), &configurationService);
        for (int index = 0; index < 64; ++index) {
            const QString characterId = QString("shared-data-%1").arg(index);
            GrayEngine::CharacterRuntime* runtime = coordinator.addCharacter(
                    characterId);
            QVERIFY(runtime != nullptr);
            QCOMPARE(runtime->gameDataService(), &gameDataService);
            QCOMPARE(runtime->configurationService(), &configurationService);
            QString error;
            const QByteArray script = QString(
                    "local spell, failure=dr.game_data.spell('Runtime Spell'); "
                    "assert(failure==nil and spell.name=='Runtime Spell'); "
                    "local setting, setting_failure="
                    "dr.settings.get('combat.retreat_health'); "
                    "assert(setting_failure==nil and setting=='%1')")
                    .arg(characterId).toUtf8();
            QVERIFY2(runtime->lua()->run(script.constData(), &error),
                     qPrintable(error));
        }
        QCOMPARE(coordinator.count(), 64);
        QCOMPARE(gameDataService.lookupCalls, 64);
        QCOMPARE(configurationService.lookupCalls, 64);
        QCOMPARE(configurationService.lastScope,
                 QStringLiteral("character:shared-data-63"));

        GrayEngine::RuntimeCoordinator withoutData;
        QVERIFY(withoutData.gameDataService() == nullptr);
        GrayEngine::CharacterRuntime* character =
                withoutData.addCharacter(QStringLiteral("no-data"));
        QVERIFY(character != nullptr);
        QVERIFY(character->gameDataService() == nullptr);
        QVERIFY(character->configurationService() == nullptr);
    }

    void supportsSixIndependentCharacterRuntimes() {
        GrayEngine::RuntimeCoordinator coordinator;
        for (int index = 1; index <= 6; ++index) {
            QVERIFY(coordinator.addCharacter(QString("character-%1").arg(index)) != nullptr);
        }

        QCOMPARE(coordinator.count(), 6);
        QVERIFY(coordinator.addCharacter("character-1") == coordinator.character("character-1"));

        coordinator.character("character-1")->state()->setVital("health", "100");
        coordinator.character("character-2")->state()->setVital("health", "80");
        QCOMPARE(coordinator.character("character-1")->state()->vital("health"), QString("100"));
        QCOMPARE(coordinator.character("character-2")->state()->vital("health"), QString("80"));

        QString error;
        QVERIFY2(coordinator.character("character-1")->lua()->run("dr.send('look')", &error), qPrintable(error));
        QVERIFY2(coordinator.character("character-2")->lua()->run("dr.send('north')", &error), qPrintable(error));
        QCOMPARE(coordinator.character("character-1")->router()->takeNext().text, QString("look"));
        QCOMPARE(coordinator.character("character-2")->router()->takeNext().text, QString("north"));
        QVERIFY(coordinator.character("character-1")->connection() !=
                coordinator.character("character-2")->connection());
    }

    void controlsScriptLifecycleByCharacterId() {
        GrayEngine::RuntimeCoordinator coordinator;
        QVERIFY(coordinator.addCharacter("character-1") != nullptr);

        QTemporaryFile script;
        QVERIFY(script.open());
        QVERIFY(script.write("dr.send('look')") > 0);
        script.close();

        QString error;
        QVERIFY2(coordinator.runScript("character-1", script.fileName(), &error),
                 qPrintable(error));
        QVERIFY(coordinator.scriptRunning("character-1"));
        const auto command = coordinator.character("character-1")
                ->router()->takeNext();
        QCOMPARE(command.text, QString("look"));
        coordinator.character("character-1")->lua()
                ->notifyCommandDispatched(command.owner);
        coordinator.character("character-1")->session()->notifyPrompt();
        QVERIFY(!coordinator.scriptRunning("character-1"));

        QVERIFY(script.open());
        QVERIFY(script.resize(0));
        QVERIFY(script.write("dr.wait_prompt(); dr.send('north')") > 0);
        script.close();
        QVERIFY2(coordinator.runScript("character-1", script.fileName(), &error),
                 qPrintable(error));
        QVERIFY(coordinator.scriptRunning("character-1"));
        coordinator.stopScript("character-1");
        QVERIFY(!coordinator.scriptRunning("character-1"));
        QVERIFY(!coordinator.character("character-1")->router()->hasPending());

        QVERIFY(!coordinator.runScript("missing", script.fileName(), &error));
        QVERIFY(error.contains("unknown character"));
    }
};

QTEST_MAIN(EngineRuntimeTest)
#include "tst_engine_runtime.moc"
