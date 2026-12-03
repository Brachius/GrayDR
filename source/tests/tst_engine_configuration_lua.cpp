#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <memory>
#include <vector>

#include "configurationservice.h"
#include "luaengine.h"
#include "sessionstate.h"

using namespace GrayEngine;

namespace {

class LuaConfigurationStub final : public ConfigurationService {
public:
    ConfigurationReloadResult reload() override { return {}; }
    ConfigurationScopeSnapshot snapshot(const QString &scopeId, QString *) override {
        ++snapshotCalls;
        ConfigurationScopeSnapshot result;
        if (!exposeFields) return result;
        result.scopeId = scopeId;
        ConfigurationFieldSchema info;
        info.id = QStringLiteral("hunting_info");
        info.sectionId = QStringLiteral("combat");
        info.sectionLabel = QStringLiteral("Combat");
        info.label = QStringLiteral("Hunting info");
        info.type = ConfigurationFieldType::Structured;
        info.valueSchema = QJsonObject{
            {QStringLiteral("type"), QStringLiteral("array")},
            {QStringLiteral("items"), QJsonObject{
                {QStringLiteral("type"), QStringLiteral("string")},
                {QStringLiteral("refers"), QStringLiteral("skill")}}}};
        ConfigurationFieldSchema room;
        room.id = QStringLiteral("safe_room");
        room.sectionId = QStringLiteral("character");
        room.sectionLabel = QStringLiteral("Character");
        room.label = QStringLiteral("Safe room");
        room.type = ConfigurationFieldType::Integer;
        room.refers = QStringLiteral("room");
        room.required = true;
        room.scope = ConfigurationFieldScope::CharacterOnly;
        result.fields = {info, room};
        return result;
    }
    bool exposeFields = false;
    QList<ConfigurationValidationIssue> validate(
            const QString &, quint64,
            const QList<ConfigurationEdit> &) override { return {}; }
    ConfigurationCommitResult commit(
            const QString &, quint64,
            const QList<ConfigurationEdit> &) override { return {}; }

    ConfigurationLookupResult lookup(
            const QString &scopeId, const QString &fieldId) override {
        ++lookupCalls;
        lastScope = scopeId;
        lastField = fieldId;
        if (fieldId == QStringLiteral("missing.field")) {
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::UnknownField);
        }
        if (fieldId == QStringLiteral("failure.field")) {
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::Unavailable,
                    QStringLiteral("C:\\private\\engine.yaml: secret"));
        }
        if (fieldId == QStringLiteral("training_abilities")) {
            // The live 2026-10-07 shape: the running GrayDR's schema predates
            // a manifest hot-drop, so the saved row fails its enum check.
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::InvalidValue,
                    QStringLiteral("Training abilities is not a supported choice."));
        }
        if (fieldId == QStringLiteral("malformed.field")) {
            ConfigurationLookupResult result;
            result.value = QVariant::fromValue(QByteArrayLiteral("not-public"));
            result.revision = 7;
            return result;
        }
        if (fieldId == QStringLiteral("unsafe_double.field")) {
            ConfigurationLookupResult result;
            result.value = std::ldexp(1.0, 63);
            result.revision = 7;
            return result;
        }

        ConfigurationLookupResult result;
        result.revision = 7;
        result.sourceLabel = QStringLiteral("Global");
        if (fieldId == QStringLiteral("combat.auto_loot"))
            result.value = scopeId.endsWith(QStringLiteral("Luxur")) ? false : true;
        else if (fieldId == QStringLiteral("combat.retreat_health"))
            result.value = 42;
        else if (fieldId == QStringLiteral("character.title"))
            result.value = QStringLiteral("Scout");
        else if (fieldId == QStringLiteral("combat.strategy"))
            result.value = QStringLiteral("balanced");
        else if (fieldId == QStringLiteral("new_script.options")) {
            QVariantMap nested;
            nested.insert(QStringLiteral("enabled"), true);
            nested.insert(QStringLiteral("threshold"), 12.5);
            nested.insert(QStringLiteral("modes"),
                          QStringList{QStringLiteral("safe"),
                                      QStringLiteral("fast")});
            result.value = nested;
        }
        else if (fieldId == QStringLiteral("magic.buff_configuration")) {
            QVariantMap spell;
            spell.insert(QStringLiteral("name"),
                         QStringLiteral("Synthetic Ward"));
            spell.insert(QStringLiteral("mana"), 5);
            QVariantMap sets;
            sets.insert(QStringLiteral("default"), QVariantList{spell});
            QVariantMap configuration;
            configuration.insert(QStringLiteral("guild"),
                                 QStringLiteral("Synthetic Guild"));
            configuration.insert(QStringLiteral("sets"), sets);
            result.value = configuration;
        }
        else if (fieldId == QStringLiteral("magic.training")) {
            QVariantMap spell;
            spell.insert(QStringLiteral("name"),
                         QStringLiteral("Synthetic Ward"));
            spell.insert(QStringLiteral("abbrev"), QStringLiteral("syn"));
            spell.insert(QStringLiteral("mana"), 5);
            QVariantMap spells;
            spells.insert(QStringLiteral("Utility"), spell);
            QVariantMap configuration;
            configuration.insert(QStringLiteral("room"), 999001);
            configuration.insert(QStringLiteral("spells"), spells);
            result.value = configuration;
        }
        else if (fieldId == QStringLiteral("skinning")) {
            // Mirrors the live engine.yaml shape that silently disabled
            // skinning (2026-08-23): a YAML null inside an otherwise valid
            // map (dissect_priority: null → invalid QVariant).
            QVariantMap configuration;
            configuration.insert(QStringLiteral("skin"), true);
            configuration.insert(QStringLiteral("tie_bundle"), true);
            configuration.insert(QStringLiteral("dissect_priority"),
                                 QVariant());
            result.value = configuration;
        }
        else
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::UnknownField);
        return result;
    }

    QStringList huntIds(const QString &characterId) const override {
        return characterId == QStringLiteral("Luxur")
            ? QStringList{QStringLiteral("first-aid")} : QStringList();
    }

    int lookupCalls = 0;
    int snapshotCalls = 0;
    QString lastScope;
    QString lastField;
};

} // namespace

class EngineConfigurationLuaTest : public QObject {
    Q_OBJECT

private slots:
    void getReturnsTypedEffectiveValuesForCharacterScope();
    void failuresExposeStableCodesWithoutDiagnostics();
    void argumentsAreStrictAndBoundedBeforeServiceAccess();
    void malformedNativeValuesFailClosed();
    void nullMapEntriesReadAsAbsentNotAsFailure();
    void openNestedConfigurationIsReturnedWithoutRegistration();
    void projectedActivityConfigurationSupportsAnUnknownCharacter();
    void discoversActivityFilesWhenLibrariesLoad();
    void masterTrainOptionsReachLuaWithoutNativeFields();
    void sixtyFourCharactersRetainNoConfigurationCopies();
    void namedHuntSelectionChangesTheLookupScope();
    void fieldsExposeSchemaMetadataOnly();
    void rejectedSettingsAreAHardStopForTheCombatLibraries();
};

// 2026-10-07 (Alaint): a saved training_abilities row the running GrayDR
// rejected read back as nil, and the hunt ran for an hour with no training
// abilities and no message. The combat libraries' one reader now stops the
// script, naming the setting and the reason; an absent setting and a
// missing service still read as nil.
void EngineConfigurationLuaTest::rejectedSettingsAreAHardStopForTheCombatLibraries() {
    const QString libraryDirectory = QFINDTESTDATA(
            "../deploy/common/scripts/lib");
    QVERIFY2(!libraryDirectory.isEmpty(), "could not locate packaged Lua libraries");

    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    lua.setScriptVarsDirectory(QString(), QStringLiteral("Luxur"));
    lua.setLibraryDirectory(libraryDirectory);
    QString error;
    QVERIFY2(lua.run(R"lua(
local ok, err = pcall(dr.combat_state.read_setting, 'training_abilities')
assert(not ok, 'a rejected setting must stop the script')
err = tostring(err)
assert(string.find(err, "FATAL: the setting 'training_abilities' could not be read (invalid_value)", 1, true), err)
assert(string.find(err, 'restart GrayDR', 1, true), err)
assert(dr.combat_state.read_setting('missing.field') == nil)
assert(dr.combat_state.read_setting('failure.field') == nil)
assert(dr.combat_state.read_setting('combat.retreat_health') == 42)
)lua", &error), qPrintable(error));

    LuaEngine unbound(nullptr, &state);
    unbound.setConfigurationService(nullptr, QString());
    unbound.setScriptVarsDirectory(QString(), QStringLiteral("Luxur"));
    unbound.setLibraryDirectory(libraryDirectory);
    QVERIFY2(unbound.run(
        "assert(dr.combat_state.read_setting('training_abilities') == nil)",
        &error), qPrintable(error));
}

// dr.settings.fields() (2026-09-28): the configuration checks read every
// setting's metadata (page, label, type, refers tags, nested schema) and
// nothing else: no values, no file paths.
void EngineConfigurationLuaTest::fieldsExposeSchemaMetadataOnly() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    service.exposeFields = true;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
local fields = assert(dr.settings.fields())
assert(#fields == 2, 'two fields, got ' .. #fields)
local info, room = fields[1], fields[2]
assert(info.id == 'hunting_info' and info.section_label == 'Combat')
assert(info.label == 'Hunting info' and info.type == 'structured')
assert(info.refers == nil and info.required == false)
assert(type(info.schema) == 'table' and info.schema.type == 'array')
assert(info.schema.items.refers == 'skill')
assert(room.id == 'safe_room' and room.refers == 'room')
assert(room.type == 'integer' and room.scope == 'character')
assert(room.required == true and room.schema == nil)
for _, field in ipairs(fields) do
  for key in pairs(field) do
    assert(key ~= 'value' and key ~= 'path' and key ~= 'default',
           'metadata only, found ' .. key)
  end
end
)lua", &error), qPrintable(error));

    LuaConfigurationStub bare;
    LuaEngine unbound(nullptr, &state);
    unbound.setConfigurationService(nullptr, QString());
    QVERIFY2(unbound.run(
        "local fields, why = dr.settings.fields(); "
        "assert(fields == nil and why == 'unavailable')", &error),
        qPrintable(error));
}

void EngineConfigurationLuaTest::namedHuntSelectionChangesTheLookupScope() {
    // dr.settings.activate_hunt(name) routes every later get through the
    // hunt scope; deactivate_hunt returns to the character. A name the
    // character does not have is refused, never silently the main hunt.
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(dr.settings.active_hunt() == nil)
local hunts = dr.settings.hunts()
assert(#hunts == 1 and hunts[1] == 'first-aid')
local rejected, why = dr.settings.activate_hunt('nope')
assert(rejected == nil and why == 'unknown_hunt')
assert(dr.settings.active_hunt() == nil)
assert(dr.settings.activate_hunt('first-aid') == true)
assert(dr.settings.active_hunt() == 'first-aid')
assert(dr.settings.get('combat.retreat_health') == 42)
)lua", &error), qPrintable(error));
    QCOMPARE(service.lastScope, QStringLiteral("character:Luxur/hunt:first-aid"));
    QVERIFY2(lua.run(R"lua(
assert(dr.settings.deactivate_hunt() == true)
assert(dr.settings.active_hunt() == nil)
assert(dr.settings.get('combat.retreat_health') == 42)
)lua", &error), qPrintable(error));
    QCOMPARE(service.lastScope, QStringLiteral("character:Luxur"));

    // Re-binding the character clears any selection.
    QVERIFY2(lua.run("assert(dr.settings.activate_hunt('first-aid') == true)",
                     &error), qPrintable(error));
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QVERIFY2(lua.run("assert(dr.settings.active_hunt() == nil)", &error),
             qPrintable(error));
}

void EngineConfigurationLuaTest::getReturnsTypedEffectiveValuesForCharacterScope() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(type(dr.settings) == 'table')
local loot, loot_error = dr.settings.get('combat.auto_loot')
local health, health_error = dr.settings.get('combat.retreat_health')
local title, title_error = dr.settings.get('character.title')
local strategy, strategy_error = dr.settings.get('combat.strategy')
assert(loot == false and loot_error == nil and type(loot) == 'boolean')
assert(health == 42 and health_error == nil and type(health) == 'number')
assert(title == 'Scout' and title_error == nil and type(title) == 'string')
assert(strategy == 'balanced' and strategy_error == nil)
assert(dr.settings.set == nil and dr.settings.all == nil)
)lua", &error), qPrintable(error));
    QCOMPARE(service.lookupCalls, 4);
    QCOMPARE(service.snapshotCalls, 0);
    QCOMPARE(service.lastScope, QStringLiteral("character:Luxur"));
    QCOMPARE(service.lastField, QStringLiteral("combat.strategy"));
}

void EngineConfigurationLuaTest::failuresExposeStableCodesWithoutDiagnostics() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
local missing, missing_error = dr.settings.get('missing.field')
assert(missing == nil and missing_error == 'unknown_setting')
local failed, failure = dr.settings.get('failure.field')
assert(failed == nil and failure == 'unavailable')
assert(not failure:find('private', 1, true))
)lua", &error), qPrintable(error));

    LuaEngine unavailable(nullptr, &state);
    QVERIFY2(unavailable.run(
            "local value, failure=dr.settings.get('combat.auto_loot'); "
            "assert(value==nil and failure=='unavailable')", &error),
            qPrintable(error));
}

void EngineConfigurationLuaTest::argumentsAreStrictAndBoundedBeforeServiceAccess() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;

    QVERIFY(!lua.run("dr.settings.get(42)", &error));
    QVERIFY(error.contains(QStringLiteral("must be a string")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.settings.get(string.char(255))", &error));
    QVERIFY(error.contains(QStringLiteral("valid UTF-8")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.settings.get(string.rep('x',129))", &error));
    QVERIFY(error.contains(QStringLiteral("bound")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.settings.get(' combat.auto_loot')", &error));
    QVERIFY(error.contains(QStringLiteral("invalid")));
    QCOMPARE(service.lookupCalls, 0);
}

void EngineConfigurationLuaTest::malformedNativeValuesFailClosed() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(
            "local value, failure=dr.settings.get('malformed.field'); "
            "assert(value==nil and failure=='invalid_value')", &error),
            qPrintable(error));
    QVERIFY2(lua.run(
            "local value, failure=dr.settings.get('unsafe_double.field'); "
            "assert(value==nil and failure=='invalid_value')", &error),
            qPrintable(error));
}

void EngineConfigurationLuaTest::nullMapEntriesReadAsAbsentNotAsFailure() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
local skinning, failure = dr.settings.get('skinning')
assert(failure == nil, 'null map entry must not fail the whole read')
assert(type(skinning) == 'table')
assert(skinning.skin == true)
assert(skinning.tie_bundle == true)
assert(skinning.dissect_priority == nil)
)lua", &error), qPrintable(error));
}

void EngineConfigurationLuaTest::openNestedConfigurationIsReturnedWithoutRegistration() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service, QStringLiteral("character:Luxur"));
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(dr.config == dr.settings)
local options, failure = dr.config.get('new_script.options')
assert(failure == nil and type(options) == 'table')
assert(options.enabled == true)
assert(options.threshold == 12.5)
assert(#options.modes == 2 and options.modes[1] == 'safe'
       and options.modes[2] == 'fast')
)lua", &error), qPrintable(error));
    QCOMPARE(service.lookupCalls, 1);
    QCOMPARE(service.lastField, QStringLiteral("new_script.options"));
}

void EngineConfigurationLuaTest::projectedActivityConfigurationSupportsAnUnknownCharacter() {
    const QString libraryDirectory = QFINDTESTDATA(
            "../deploy/common/scripts/lib");
    QVERIFY2(!libraryDirectory.isEmpty(), "could not locate packaged Lua libraries");

    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaConfigurationStub service;
    lua.setConfigurationService(&service,
                                QStringLiteral("character:SyntheticUnknown"));
    lua.setScriptVarsDirectory(QString(), QStringLiteral("SyntheticUnknown"));
    lua.setLibraryDirectory(libraryDirectory);
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(dr.character() == 'SyntheticUnknown')
assert(dr_buff_config.SyntheticUnknown == nil)
assert(dr_magic_training_config.SyntheticUnknown == nil)

local buffs, buff_source = dr.configuration.buff_configuration()
assert(buff_source == 'settings' and buffs.guild == 'Synthetic Guild')
assert(buffs.sets.default[1].name == 'Synthetic Ward')
buffs.guild = 'mutated local copy'
buffs.sets.default[1].name = 'mutated local spell'
local fresh_buffs, fresh_source = dr.configuration.buff_configuration()
assert(fresh_source == 'settings' and fresh_buffs.guild == 'Synthetic Guild')
assert(fresh_buffs.sets.default[1].name == 'Synthetic Ward')

local training, training_source = dr.configuration.magic_training()
assert(training_source == 'settings' and training.room == 999001)
assert(training.spells.Utility.abbrev == 'syn')
)lua", &error), qPrintable(error));
    // 2026-08-22: guild no longer reads character.guild from settings
    // (live INFO owns it). 2026-08-23: every apply_magic_cast_settings
    // also reads the one consolidated magic.runestone_storage setting,
    // which is now the final lookup. 2026-10-04: one fewer, the
    // call-diagnostics library (and its diagnostics.enabled read at load)
    // is gone.
    QCOMPARE(service.lookupCalls, 24);
    QCOMPARE(service.lastScope, QStringLiteral("character:SyntheticUnknown"));
    QCOMPARE(service.lastField, QStringLiteral("magic.runestone_storage"));
}

void EngineConfigurationLuaTest::discoversActivityFilesWhenLibrariesLoad() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QDir root(temporary.path());
    QVERIFY(root.mkpath(QStringLiteral("scripts/lib")));
    QVERIFY(root.mkpath(QStringLiteral("scripts/activities")));
    for (const QString &name : {QStringLiteral("zeta.lua"),
                                QStringLiteral("alpha.lua"),
                                QStringLiteral("alpha-data.lua"),
                                QStringLiteral("zeta-f2p.lua")}) {
        QFile file(root.filePath(QStringLiteral("scripts/activities/") + name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const QString activityLibrary = QFINDTESTDATA(
            "../deploy/common/scripts/lib/56-activities.lua");
    QVERIFY2(!activityLibrary.isEmpty(), "could not locate activity library");
    QVERIFY(QFile::copy(activityLibrary, root.filePath(
            QStringLiteral("scripts/lib/56-activities.lua"))));

    SessionState state;
    LuaEngine lua(nullptr, &state);
    lua.setLibraryDirectory(root.filePath(QStringLiteral("scripts/lib")));
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(dr.paths.scripts:sub(-7) == 'scripts')
assert(#dr.paths.activity_files == 2)
assert(dr.paths.activity_files[1] == 'alpha.lua')
assert(dr.paths.activity_files[2] == 'zeta.lua')
assert(dr.activities.exists('alpha'))
assert(dr.activities.exists('zeta'))
)lua", &error), qPrintable(error));
}

void EngineConfigurationLuaTest::masterTrainOptionsReachLuaWithoutNativeFields() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    lua.setMasterTrainProvider([]() {
        MasterTrainConfigurationParseResult result;
        result.ok = true;
        result.configuration.extra.insert(
                QStringLiteral("continue_on_error"), true);
        MasterTrainActivity row;
        row.activity = QStringLiteral("new-activity");
        row.extra.insert(QStringLiteral("enabled"), true);
        row.extra.insert(QStringLiteral("thresholds"), QJsonObject{
            {QStringLiteral("low"), 4}, {QStringLiteral("high"), 17}});
        MasterTrainInvocation hook;
        hook.activity = QStringLiteral("buffs");
        hook.extra.insert(QStringLiteral("retry_count"), 3);
        row.before.append(hook);
        result.configuration.plan.append(row);
        return result;
    });
    QString error;
    QVERIFY2(lua.run(R"lua(
local config, failure = dr.master_train.configuration()
assert(failure == nil and config.continue_on_error == true)
assert(config.plan[1].activity == 'new-activity')
assert(config.plan[1].enabled == true)
assert(config.plan[1].thresholds.low == 4)
assert(config.plan[1].thresholds.high == 17)
assert(config.plan[1].before[1].activity == 'buffs')
assert(config.plan[1].before[1].retry_count == 3)
)lua", &error), qPrintable(error));
}

void EngineConfigurationLuaTest::sixtyFourCharactersRetainNoConfigurationCopies() {
    LuaConfigurationStub service;
    std::vector<std::unique_ptr<SessionState>> states;
    std::vector<std::unique_ptr<LuaEngine>> engines;
    states.reserve(64);
    engines.reserve(64);
    // Measure from a warmed-up steady state: the first loop pays one-time
    // interpreter costs (string-table capacity, chunk interning) whose
    // timing shifts whenever the registration surface changes. The
    // retention claim - repeated reads cache nothing - is about the
    // second run.
    const char* readLoop = R"lua(
for index=1,100 do
  local value, failure=dr.settings.get('combat.retreat_health')
  assert(value==42 and failure==nil)
end
collectgarbage('collect')
)lua";
    quint64 baselineBytes = 0;
    for (int index = 0; index < 64; ++index) {
        states.emplace_back(new SessionState);
        engines.emplace_back(new LuaEngine(nullptr, states.back().get()));
        engines.back()->setConfigurationService(
                &service,
                QStringLiteral("character:Character%1").arg(index));
        QString error;
        QVERIFY2(engines.back()->run(readLoop, &error), qPrintable(error));
        baselineBytes += engines.back()->luaMemoryBytes();
        QVERIFY2(engines.back()->run(readLoop, &error), qPrintable(error));
    }
    QCOMPARE(service.lookupCalls, 12800);
    QCOMPARE(service.snapshotCalls, 0);
    quint64 afterBytes = 0;
    for (const auto &engine : engines)
        afterBytes += engine->luaMemoryBytes();
    QVERIFY2(afterBytes <= baselineBytes + 64 * 2048,
             qPrintable(QStringLiteral("baseline=%1 after=%2")
                        .arg(baselineBytes).arg(afterBytes)));
    qInfo("configuration-lua-evidence|lua_states=64|reads=6400|baseline_bytes=%llu|after_bytes=%llu|delta_bytes=%lld|snapshot_calls=0",
          static_cast<unsigned long long>(baselineBytes),
          static_cast<unsigned long long>(afterBytes),
          static_cast<long long>(afterBytes) - static_cast<long long>(baselineBytes));
}

QTEST_APPLESS_MAIN(EngineConfigurationLuaTest)

#include "tst_engine_configuration_lua.moc"
