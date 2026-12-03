#include <QtTest>

#include <QFile>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>

#include <algorithm>

#include "userconfigurationservice.h"
#include "userconfigurationschema.h"

using namespace GrayEngine;

namespace {

void writeFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate),
             qPrintable(file.errorString()));
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

ConfigurationFieldSchema field(
        const QString &id, ConfigurationFieldType type,
        const QVariant &defaultValue) {
    ConfigurationFieldSchema result;
    result.id = id;
    result.sectionId = id.section(QLatin1Char('.'), 0, 0);
    result.sectionLabel = result.sectionId;
    result.label = id;
    result.type = type;
    result.defaultValue = defaultValue;
    result.minimum = 0;
    result.maximum = 100;
    result.maximumUtf8Bytes = 16;
    return result;
}

QList<ConfigurationFieldSchema> schema() {
    ConfigurationFieldSchema health = field(
            QStringLiteral("combat.retreat_health"),
            ConfigurationFieldType::Integer, 35);
    health.minimum = 1;
    health.maximum = 90;

    ConfigurationFieldSchema loot = field(
            QStringLiteral("combat.auto_loot"),
            ConfigurationFieldType::Boolean, true);

    ConfigurationFieldSchema strategy = field(
            QStringLiteral("combat.strategy"),
            ConfigurationFieldType::Choice, QStringLiteral("balanced"));
    strategy.choices = {
        {QStringLiteral("balanced"), QStringLiteral("Balanced")},
        {QStringLiteral("ranged"), QStringLiteral("Ranged")}
    };

    ConfigurationFieldSchema title = field(
            QStringLiteral("character.title"),
            ConfigurationFieldType::Text, QStringLiteral("Standard"));
    return {health, loot, strategy, title};
}

QByteArray validYaml() {
    return QByteArray(
            "schema_version: 1\n"
            "global:\n"
            "  combat:\n"
            "    retreat_health: 42\n"
            "    auto_loot: true\n"
            "    strategy: balanced\n"
            "characters:\n"
            "  Luxur:\n"
            "    combat:\n"
            "      auto_loot: false\n"
            "    character:\n"
            "      title: Scout\n");
}

} // namespace

class EngineUserConfigurationServiceTest : public QObject {
    Q_OBJECT

private slots:
    void refersTagsLoadAndPreviewDocumentWritesNothing();
    void loadsGlobalAndCharacterScopesWithInheritance();
    void directLookupsReturnTypedEffectiveValues();
    void optionalRegisteredFieldWithoutValueIsAbsent();
    void quarantinesInvalidFieldWithoutBlankingConfiguration();
    void validatesTypedEditsWithoutWriting();
    void decimalFieldsValidateAndRoundTrip();
    void commitsNestedValuesAndRestartsFromDisk();
    void removingCharacterOverrideRestoresInheritedValue();
    void staleRevisionConflictsWithoutWriting();
    void externalWindowChangeRebasesAndMergesBothSaves();
    void preservesUnregisteredDocumentBranches();
    void readsUnregisteredNestedValuesWithCharacterOverlay();
    void registeredMappingFieldReplacesGlobalMappingLikeLich();
    void keepsUnregisteredObjectsAsNamedStructuredFields();
    void presentsPreservedLegacyFieldsWithoutInventingCombatOwnership();
    void preservedCombatDefaultsRemainInheritedAndCarryGuildMetadata();
    void malformedHandEditReturnsSafeLocation();
    void invalidSchemaDefinitionsFailClosed();
    void repeatedCharacterSnapshotsRetainNoScopeRegistry();
    void repeatedDirectLookupsRetainNoScopeRegistry();
    void builtInActivitiesLoadTypedCharacterValues();
    void externalStudioMetadataAddsFriendlyFieldsWithoutCodeChanges();
    void scriptManifestsCoverCombatHuntingAndCraftingShapesWithoutCodeChanges();
    void packagedScriptManifestsFormAValidFriendlySchema();
    void migratesConsolidatedPouchesMoneyTarantulaAndObservedIdentity();
    void studioCleanupDropsDeadCopiesAndMovesBeltsToGear();
    void perSpellRitualFocusMovesToTheOneMagicSetting();
    void platinumMoneySettingsRoundUpToWholePlatinum();
    void petCommandAfterCastFoldsIntoTheAfterList();
    void migratesACopyOfTheLiveProfileWhenProvided();
    void namedHuntLayerResolvesOverCharacterAndSaves();
    void namedHuntListEditsAndDocumentShapeAreValidated();
    void builtInConnectionFieldsAreOptInCharacterSettings();
};

void EngineUserConfigurationServiceTest::builtInConnectionFieldsAreOptInCharacterSettings() {
    // Automatic reconnect (2026-09-12): three Character-page fields, off
    // by default, right after the traveler fields.
    const QList<ConfigurationFieldSchema> fields = builtInUserConfigurationSchema();
    int citizenship = -1;
    int autoReconnect = -1;
    int grace = -1;
    int attempts = -1;
    for (int index = 0; index < fields.size(); ++index) {
        const QString id = fields.at(index).id;
        if (id == QStringLiteral("traveler.citizenship")) citizenship = index;
        if (id == QStringLiteral("connection.auto_reconnect")) autoReconnect = index;
        if (id == QStringLiteral("connection.reconnect_grace_seconds")) grace = index;
        if (id == QStringLiteral("connection.reconnect_max_attempts")) attempts = index;
    }
    QVERIFY(citizenship >= 0);
    // The Shard thief password field (2026-09-13) sits between Citizenship
    // and the connection group.
    QCOMPARE(fields.at(citizenship + 1).id,
             QStringLiteral("traveler.shard_thief_password"));
    QCOMPARE(autoReconnect, citizenship + 2);
    QCOMPARE(grace, citizenship + 3);
    QCOMPARE(attempts, citizenship + 4);

    const ConfigurationFieldSchema& on = fields.at(autoReconnect);
    QCOMPARE(on.sectionId, QStringLiteral("character"));
    QCOMPARE(on.type, ConfigurationFieldType::Boolean);
    QCOMPARE(on.scope, ConfigurationFieldScope::CharacterOnly);
    QCOMPARE(on.defaultValue.toBool(), false);
    QVERIFY(on.fieldOrder > fields.at(citizenship).fieldOrder);

    const ConfigurationFieldSchema& graceField = fields.at(grace);
    QCOMPARE(graceField.sectionId, QStringLiteral("character"));
    QCOMPARE(graceField.type, ConfigurationFieldType::Integer);
    QCOMPARE(graceField.scope, ConfigurationFieldScope::CharacterOnly);
    QCOMPARE(graceField.defaultValue.toLongLong(), qint64(45));
    QCOMPARE(graceField.minimum, qint64(0));

    const ConfigurationFieldSchema& attemptsField = fields.at(attempts);
    QCOMPARE(attemptsField.sectionId, QStringLiteral("character"));
    QCOMPARE(attemptsField.type, ConfigurationFieldType::Integer);
    QCOMPARE(attemptsField.scope, ConfigurationFieldScope::CharacterOnly);
    QCOMPARE(attemptsField.defaultValue.toLongLong(), qint64(5));
    QCOMPARE(attemptsField.minimum, qint64(0));

    // Defaults resolve for a character with no override; a character
    // override is read back typed.
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "characters:\n"
            "  Luxur:\n"
            "    connection: {auto_reconnect: true, reconnect_grace_seconds: 60}\n"));
    UserConfigurationService service(path, fields);
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    const QString luxur = QStringLiteral("character:Luxur");
    const QString other = QStringLiteral("character:Other");
    QCOMPARE(service.lookup(luxur, QStringLiteral("connection.auto_reconnect"))
                     .value.toBool(), true);
    QCOMPARE(service.lookup(luxur, QStringLiteral("connection.reconnect_grace_seconds"))
                     .value.toLongLong(), qint64(60));
    QCOMPARE(service.lookup(luxur, QStringLiteral("connection.reconnect_max_attempts"))
                     .value.toLongLong(), qint64(5));
    QCOMPARE(service.lookup(other, QStringLiteral("connection.auto_reconnect"))
                     .value.toBool(), false);
    QCOMPARE(service.lookup(other, QStringLiteral("connection.reconnect_grace_seconds"))
                     .value.toLongLong(), qint64(45));
}

// Configuration check support (2026-09-28): manifest `refers` /
// `keys_refer` tags land on the field schema (nested tags stay inside the
// value schema), and previewDocument returns the document as a commit
// would leave it, for the Studio's Save check, without touching disk.
void EngineUserConfigurationServiceTest::refersTagsLoadAndPreviewDocumentWritesNothing() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString scripts = temporary.filePath(QStringLiteral("scripts"));
    QVERIFY(QDir().mkpath(QDir(scripts).filePath(QStringLiteral("activities"))));
    writeFile(QDir(scripts).filePath(QStringLiteral("combat-trainer.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: combat-trainer, label: Combat Trainer, section_order: 100}\n"
            "fields:\n"
            "  - id: dance_skill\n"
            "    label: Dance skill\n"
            "    type: text\n"
            "    scope: both\n"
            "    refers: weapon_skill\n"
            "  - id: weapon_training\n"
            "    label: Weapon training\n"
            "    type: map\n"
            "    scope: both\n"
            "    keys_refer: weapon_skill\n"
            "    values: {type: any, refers: gear_item}\n"));
    QString error;
    const auto fields = userConfigurationSchema(QString(), scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    // The schema also carries the native (C++-declared) fields; find ours.
    ConfigurationFieldSchema dance;
    ConfigurationFieldSchema training;
    for (const ConfigurationFieldSchema &field : fields) {
        if (field.id == QStringLiteral("dance_skill")) dance = field;
        if (field.id == QStringLiteral("weapon_training")) training = field;
    }
    QCOMPARE(dance.id, QStringLiteral("dance_skill"));
    QCOMPARE(dance.refers, QStringLiteral("weapon_skill"));
    QVERIFY(dance.keysRefer.isEmpty());
    QCOMPARE(training.keysRefer, QStringLiteral("weapon_skill"));
    QCOMPARE(training.valueSchema.value(QStringLiteral("values")).toObject()
                 .value(QStringLiteral("refers")).toString(),
             QStringLiteral("gear_item"));

    const QString configuration = temporary.filePath(QStringLiteral("engine.yaml"));
    const QByteArray original(
        "schema_version: 1\n"
        "global:\n"
        "  dance_skill: Brawling\n"
        "characters:\n"
        "  Brachius:\n"
        "    weapon_training:\n"
        "      Bow: nisha shortbow\n");
    writeFile(configuration, original);
    UserConfigurationService service(configuration, fields);
    const auto loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    // reload() itself may normalize the file (native migrations); the
    // preview must leave THAT on disk untouched.
    const QByteArray onDisk = readFile(configuration);

    QJsonObject preview = service.previewDocument(
        QStringLiteral("global"),
        {ConfigurationEdit(QStringLiteral("dance_skill"),
                           QStringLiteral("Staves"), false)});
    preview = service.previewDocument(
        QStringLiteral("character:Brachius"),
        {ConfigurationEdit(QStringLiteral("dance_skill"),
                           QStringLiteral("Bow"), false)},
        &preview);
    QCOMPARE(preview.value(QStringLiteral("global")).toObject()
                 .value(QStringLiteral("dance_skill")).toString(),
             QStringLiteral("Staves"));
    const QJsonObject brachius = preview.value(QStringLiteral("characters"))
        .toObject().value(QStringLiteral("Brachius")).toObject();
    QCOMPARE(brachius.value(QStringLiteral("dance_skill")).toString(),
             QStringLiteral("Bow"));
    QCOMPARE(brachius.value(QStringLiteral("weapon_training")).toObject()
                 .value(QStringLiteral("Bow")).toString(),
             QStringLiteral("nisha shortbow"));
    // Nothing was written, and the live lookups are unchanged.
    QCOMPARE(readFile(configuration), onDisk);
    QCOMPARE(service.lookup(QStringLiteral("global"),
                            QStringLiteral("dance_skill")).value.toString(),
             QStringLiteral("Brawling"));
}

void EngineUserConfigurationServiceTest::namedHuntLayerResolvesOverCharacterAndSaves() {
    // Named hunts (user decision 2026-09-08): a hunt is a third, innermost
    // settings layer under characters.<id>.hunts.<hunt>. Any field may
    // carry a per-hunt value; the character's effective value is what a
    // hunt inherits, with the same schema-aware merge rules.
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString scripts = temporary.filePath(QStringLiteral("scripts"));
    QVERIFY(QDir().mkpath(QDir(scripts).filePath(QStringLiteral("activities"))));
    writeFile(QDir(scripts).filePath(QStringLiteral("combat-trainer.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: combat-trainer, label: Combat Trainer, section_order: 100}\n"
            "fields:\n"
            "  - id: use_weak_attacks\n"
            "    label: Weak attacks\n"
            "    type: boolean\n"
            "    scope: both\n"
            "    default: false\n"
            "  - id: skinning\n"
            "    label: Skinning\n"
            "    type: map\n"
            "    scope: both\n"
            "    values: {type: any}\n"
            "  - id: options\n"
            "    label: Options\n"
            "    type: object\n"
            "    scope: both\n"
            "    properties:\n"
            "      a: {type: integer, label: A}\n"
            "      b: {type: integer, label: B}\n"));
    QString error;
    const auto fields = userConfigurationSchema(QString(), scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const QString configuration = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(configuration, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  use_weak_attacks: false\n"
        "  skinning:\n"
        "    skin: true\n"
        "    dissect: true\n"
        "  options:\n"
        "    a: 1\n"
        "    b: 2\n"
        "characters:\n"
        "  Brachius:\n"
        "    skinning:\n"
        "      skin: true\n"
        "    options:\n"
        "      b: 3\n"
        "    hunts:\n"
        "      first-aid:\n"
        "        use_weak_attacks: true\n"
        "        skinning:\n"
        "          dissect: true\n"
        "        options:\n"
        "          a: 9\n"
        "        hunt_only_setting: 5\n"
        "      empty: {}\n"));
    UserConfigurationService service(configuration, fields);
    const auto loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));

    QCOMPARE(service.huntIds(QStringLiteral("Brachius")),
             QStringList({QStringLiteral("empty"), QStringLiteral("first-aid")}));
    QVERIFY(service.huntIds(QStringLiteral("Nobody")).isEmpty());
    const QString firstAid = ConfigurationService::huntScopeId(
        QStringLiteral("Brachius"), QStringLiteral("first-aid"));
    QCOMPARE(firstAid, QStringLiteral("character:Brachius/hunt:first-aid"));
    const QString empty = ConfigurationService::huntScopeId(
        QStringLiteral("Brachius"), QStringLiteral("empty"));

    // Scalar: hunt value over the global one; the character scope is untouched.
    auto weak = service.lookup(firstAid, QStringLiteral("use_weak_attacks"));
    QVERIFY2(weak.ok(), qPrintable(weak.diagnostic));
    QVERIFY(weak.value.toBool());
    QVERIFY(weak.hasLocalOverride);
    QCOMPARE(weak.sourceLabel, QStringLiteral("Brachius / first-aid"));
    weak = service.lookup(QStringLiteral("character:Brachius"),
                          QStringLiteral("use_weak_attacks"));
    QVERIFY(weak.ok());
    QVERIFY(!weak.value.toBool());
    QVERIFY(!weak.hasLocalOverride);
    // An empty hunt is exactly the character.
    weak = service.lookup(empty, QStringLiteral("use_weak_attacks"));
    QVERIFY(weak.ok());
    QVERIFY(!weak.value.toBool());
    QVERIFY(!weak.hasLocalOverride);
    QCOMPARE(weak.sourceLabel, QStringLiteral("Global setting"));

    // map: the hunt's mapping REPLACES the character's (Lich top-level merge).
    auto skinning = service.lookup(firstAid, QStringLiteral("skinning"));
    QVERIFY2(skinning.ok(), qPrintable(skinning.diagnostic));
    QCOMPARE(skinning.value.toMap().size(), 1);
    QVERIFY(skinning.value.toMap().value(QStringLiteral("dissect")).toBool());
    skinning = service.lookup(empty, QStringLiteral("skinning"));
    QVERIFY(skinning.ok());
    QCOMPARE(skinning.value.toMap().size(), 1);
    QVERIFY(skinning.value.toMap().contains(QStringLiteral("skin")));

    // object: properties inherit one by one through all three layers.
    auto options = service.lookup(firstAid, QStringLiteral("options"));
    QVERIFY2(options.ok(), qPrintable(options.diagnostic));
    QCOMPARE(options.value.toMap().value(QStringLiteral("a")).toInt(), 9);
    QCOMPARE(options.value.toMap().value(QStringLiteral("b")).toInt(), 3);
    options = service.lookup(empty, QStringLiteral("options"));
    QVERIFY(options.ok());
    QCOMPARE(options.value.toMap().value(QStringLiteral("a")).toInt(), 1);
    QCOMPARE(options.value.toMap().value(QStringLiteral("b")).toInt(), 3);

    // A key that exists only inside a hunt is still a field (open-ended
    // and registered) and reads through the layer chain.
    auto huntOnly = service.lookup(firstAid, QStringLiteral("hunt_only_setting"));
    QVERIFY2(huntOnly.ok(), qPrintable(huntOnly.diagnostic));
    QCOMPARE(huntOnly.value.toInt(), 5);
    QVERIFY(!service.lookup(QStringLiteral("character:Brachius"),
                            QStringLiteral("hunt_only_setting")).ok());

    // Unknown hunt = unknown scope, never a silent fallback to the main hunt.
    const auto missing = service.lookup(
        ConfigurationService::huntScopeId(QStringLiteral("Brachius"),
                                          QStringLiteral("nope")),
        QStringLiteral("use_weak_attacks"));
    QCOMPARE(missing.error, ConfigurationReadError::UnknownScope);

    // The Studio sees the same values, with the character as "inherited".
    const ConfigurationScopeSnapshot snapshot = service.snapshot(firstAid, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(snapshot.scopeLabel, QStringLiteral("Brachius / first-aid"));
    const auto weakValue = snapshot.values.value(QStringLiteral("use_weak_attacks"));
    QVERIFY(weakValue.hasLocalOverride);
    QVERIFY(weakValue.effectiveValue.toBool());
    QVERIFY(!weakValue.inheritedValue.toBool());
    QCOMPARE(weakValue.inheritedSourceLabel, QStringLiteral("Global setting"));
    const auto optionsValue = snapshot.values.value(QStringLiteral("options"));
    QCOMPARE(optionsValue.effectiveValue.toMap().value(QStringLiteral("a")).toInt(), 9);
    QCOMPARE(optionsValue.inheritedValue.toMap().value(QStringLiteral("a")).toInt(), 1);
    QCOMPARE(optionsValue.inheritedValue.toMap().value(QStringLiteral("b")).toInt(), 3);
    QCOMPARE(optionsValue.inheritedSourceLabel, QStringLiteral("Brachius"));
    QVERIFY(snapshot.values.contains(QStringLiteral("hunt_only_setting")));

    // Saving into a hunt writes under hunts.<name> and leaves the
    // character alone; dropping a hunt value falls back to the character.
    const auto committed = service.commit(empty, snapshot.revision, {
        ConfigurationEdit(QStringLiteral("use_weak_attacks"), true, false)});
    QVERIFY2(committed.committed, qPrintable(committed.error));
    const auto cleared = service.commit(firstAid, committed.revision, {
        ConfigurationEdit(QStringLiteral("use_weak_attacks"), QVariant(), true)});
    QVERIFY2(cleared.committed, qPrintable(cleared.error));
    QVERIFY(service.lookup(empty, QStringLiteral("use_weak_attacks")).value.toBool());
    QVERIFY(!service.lookup(firstAid, QStringLiteral("use_weak_attacks")).value.toBool());
    QVERIFY(!service.lookup(QStringLiteral("character:Brachius"),
                            QStringLiteral("use_weak_attacks")).hasLocalOverride);
    const QString text = QString::fromUtf8(readFile(configuration));
    QVERIFY2(text.contains(QStringLiteral("hunts:")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("empty:")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("first-aid:")), qPrintable(text));

    // Copy on create (Brachius 2026-09-24): a NEW hunt is a full copy of the
    // character's effective combat-trainer settings, written under the hunt,
    // so a later change to the main hunt does not reach it.
    QVERIFY2(service.createHunt(QStringLiteral("Brachius"), QStringLiteral("copied"), &error),
             qPrintable(error));
    const QString copied = ConfigurationService::huntScopeId(
        QStringLiteral("Brachius"), QStringLiteral("copied"));
    auto copiedWeak = service.lookup(copied, QStringLiteral("use_weak_attacks"));
    QVERIFY2(copiedWeak.ok(), qPrintable(copiedWeak.diagnostic));
    QVERIFY(copiedWeak.hasLocalOverride);
    QVERIFY(!copiedWeak.value.toBool());
    auto copiedOptions = service.lookup(copied, QStringLiteral("options"));
    QVERIFY(copiedOptions.ok() && copiedOptions.hasLocalOverride);
    QCOMPARE(copiedOptions.value.toMap().value(QStringLiteral("a")).toInt(), 1);
    QCOMPARE(copiedOptions.value.toMap().value(QStringLiteral("b")).toInt(), 3);
    // Main changes afterwards; the copy keeps its own value.
    const auto mainChanged = service.commit(QStringLiteral("character:Brachius"),
        service.revision(), { ConfigurationEdit(QStringLiteral("use_weak_attacks"), true, false) });
    QVERIFY2(mainChanged.committed, qPrintable(mainChanged.error));
    QVERIFY(service.lookup(QStringLiteral("character:Brachius"), QStringLiteral("use_weak_attacks")).value.toBool());
    QVERIFY(!service.lookup(copied, QStringLiteral("use_weak_attacks")).value.toBool());
}


void EngineUserConfigurationServiceTest::namedHuntListEditsAndDocumentShapeAreValidated() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString configuration = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(configuration, validYaml());
    UserConfigurationService service(configuration, schema());
    QVERIFY(service.reload().loaded);

    QString error;
    QVERIFY2(service.createHunt(QStringLiteral("Luxur"),
                                QStringLiteral("first-aid"), &error),
             qPrintable(error));
    QVERIFY(!service.createHunt(QStringLiteral("Luxur"),
                                QStringLiteral("first-aid"), &error));
    QVERIFY(error.contains(QStringLiteral("already exists")));
    QVERIFY(!service.createHunt(QStringLiteral("Luxur"),
                                QStringLiteral("bad.name"), &error));
    QVERIFY(!service.createHunt(QStringLiteral("Luxur"),
                                QStringLiteral("a b"), &error));
    QCOMPARE(service.huntIds(QStringLiteral("Luxur")),
             QStringList{QStringLiteral("first-aid")});
    // An empty hunt behaves as the character and is a valid scope.
    const auto lookup = service.lookup(
        ConfigurationService::huntScopeId(QStringLiteral("Luxur"),
                                          QStringLiteral("first-aid")),
        QStringLiteral("combat.auto_loot"));
    QVERIFY2(lookup.ok(), qPrintable(lookup.diagnostic));
    QVERIFY(!lookup.value.toBool());

    QVERIFY2(service.renameHunt(QStringLiteral("Luxur"),
                                QStringLiteral("first-aid"),
                                QStringLiteral("boxes"), &error),
             qPrintable(error));
    QCOMPARE(service.huntIds(QStringLiteral("Luxur")),
             QStringList{QStringLiteral("boxes")});
    QVERIFY(!service.renameHunt(QStringLiteral("Luxur"),
                                QStringLiteral("gone"),
                                QStringLiteral("x"), &error));
    QVERIFY2(service.removeHunt(QStringLiteral("Luxur"),
                                QStringLiteral("boxes"), &error),
             qPrintable(error));
    QVERIFY(service.huntIds(QStringLiteral("Luxur")).isEmpty());
    QVERIFY(!QString::fromUtf8(readFile(configuration))
                 .contains(QStringLiteral("hunts")));

    // The document gate rejects a malformed hunts branch outright.
    writeFile(configuration, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Luxur:\n"
        "    hunts:\n"
        "      bad.name: {}\n"));
    const auto rejected = service.reload();
    QVERIFY(!rejected.loaded);
    QVERIFY2(rejected.error.contains(QStringLiteral("hunt name")),
             qPrintable(rejected.error));
    writeFile(configuration, QByteArray(
        "schema_version: 1\n"
        "characters:\n"
        "  Luxur:\n"
        "    hunts:\n"
        "      - first-aid\n"));
    const auto rejectedList = service.reload();
    QVERIFY(!rejectedList.loaded);
    QVERIFY2(rejectedList.error.contains(QStringLiteral("hunts")),
             qPrintable(rejectedList.error));
}

void EngineUserConfigurationServiceTest::migratesConsolidatedPouchesMoneyTarantulaAndObservedIdentity() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  safe_room: 205004\n"
        "  runestone_storage: backpack\n"
        "  activities:\n"
        "    gem_pouch_adjective: red\n"
        "    gem_pouch_noun: pouch\n"
        "    safe_room: {withdraw_amount: 4000}\n"
        "  workorders: {cash_on_hand: 200000}\n"
        "  crafting: {forge_private_forge_cost: 5000}\n"
        "characters:\n"
        "  Jang:\n"
        "    character: {guild: Trader, circle: 200}\n"
        "    picking_box_source: lootbelt\n"
        "    use_lockpick_ring: true\n"
        "    lockpick_dismantle: salvage\n"
        "    pick:\n"
        "      picking_box_sources: lootbelt\n"
        "      use_glance: false\n"
        "      pick_quick_threshold: 2\n"
        "      disarm_quick_threshold: 0\n"
        "      trap_blacklist: [naphtha-soaked fuse, concussion]\n"
        "    activities:\n"
        "      pick_pick_quick_threshold: 2\n"
        "      pick_disarm_quick_threshold: 0\n"
        "      safe_room: 2032019\n"
        "      tarantula_enabled: true\n"
        "      tarantula_debug: true\n"
        "      tarantula_hunt_stop_skills: [Outdoorsmanship, Perception]\n"
        "      tarantula_hunt_stop_threshold: 30\n"
        "    master_train:\n"
        "      plan:\n"
        "        - {activity: hunt}\n"
        "    magic:\n"
        "      buff_configuration:\n"
        "        sets:\n"
        "          default:\n"
        "            - {name: Athleticism, mana: 20}\n"
        "          magic_training:\n"
        "            cast_before: [utility_train]\n"
        "            buffs:\n"
        "              - {name: Ethereal Fissure, mana: 44}\n"));

    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult reload = service.reload();
    QVERIFY2(reload.loaded, qPrintable(reload.error));

    // Buff sets (2026-09-30): a bare list becomes { buffs: [...] }; a set
    // already in the object shape is left alone.
    {
        const QJsonObject sets = QJsonValue::fromVariant(service.lookup(
            QStringLiteral("character:Jang"),
            QStringLiteral("magic.buff_configuration")).value).toObject()
                .value(QStringLiteral("sets")).toObject();
        const QJsonObject wrapped = sets.value(QStringLiteral("default")).toObject();
        QCOMPARE(wrapped.value(QStringLiteral("buffs")).toArray().size(), 1);
        QCOMPARE(wrapped.value(QStringLiteral("buffs")).toArray().first()
                     .toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Athleticism"));
        const QJsonObject kept = sets.value(QStringLiteral("magic_training")).toObject();
        QCOMPARE(kept.value(QStringLiteral("cast_before")).toArray().size(), 1);
        QCOMPARE(kept.value(QStringLiteral("buffs")).toArray().size(), 1);
    }

    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("gem_pouch_adjective")).value.toString(),
        QStringLiteral("red"));
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("gem_pouch_noun")).value.toString(),
        QStringLiteral("pouch"));
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("workorders.cash_on_hand_platinum")).value.toDouble(),
        20.0);
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("crafting.forge_private_forge_cost_platinum"))
            .value.toDouble(), 0.5);
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("safe_room")).value.toLongLong(), qint64(2032019));
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("activities.safe_room.withdraw_platinum"))
            .value.toDouble(), 0.4);
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("magic.runestone_storage")).value.toString(),
        QStringLiteral("backpack"));
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("activities.pick_box_sources")).value.toString(),
        QStringLiteral("lootbelt"));
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("activities.pick_use_lockpick_ring")).value.toBool(),
        true);
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("activities.pick_use_glance")).value.toBool(), false);
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("activities.pick_dismantle_type")).value.toString(),
        QStringLiteral("salvage"));
    QCOMPARE(service.lookup(QStringLiteral("character:Jang"),
        QStringLiteral("activities.pick_trap_blacklist")).value.toString(),
        QStringLiteral("naphtha-soaked fuse; concussion"));

    const QJsonArray plan = QJsonValue::fromVariant(service.lookup(
        QStringLiteral("character:Jang"),
        QStringLiteral("master_train.plan")).value).toArray();
    QCOMPARE(plan.size(), 1);
    const QJsonObject hunt = plan.first().toObject();
    QVERIFY(hunt.value(QStringLiteral("tarantula")).toBool());
    QCOMPARE(hunt.value(QStringLiteral("tarantula_stop")).toObject()
        .value(QStringLiteral("threshold")).toInt(), 30);
    QCOMPARE(hunt.value(QStringLiteral("tarantula_stop")).toObject()
        .value(QStringLiteral("skills")).toArray().size(), 2);

    const QByteArray migrated = readFile(path);
    QVERIFY(!migrated.contains("activities.gem_pouch_adjective"));
    QVERIFY(migrated.contains("safe_room: 2032019"));
    QVERIFY(!migrated.contains("cash_on_hand:"));
    QVERIFY(!migrated.contains("forge_private_forge_cost:"));
    QVERIFY(!migrated.contains("withdraw_amount:"));
    QVERIFY(!migrated.contains("tarantula_enabled:"));
    QVERIFY(!migrated.contains("tarantula_debug:"));
    QVERIFY(!migrated.contains("tarantula_hunt_stop_"));
    QVERIFY(!migrated.contains("guild:"));
    QVERIFY(!migrated.contains("circle:"));
    QVERIFY(!migrated.contains("picking_box_source:"));
    QVERIFY(!migrated.contains("\n    use_lockpick_ring:"));
    QVERIFY(!migrated.contains("\n    lockpick_dismantle:"));
    QVERIFY(!migrated.contains("    pick:"));
    QVERIFY(!migrated.contains("quick_threshold:"));
}

// One Ritual focus per character (Brachius 2026-10-06): each buff, training
// spell and healing spell used to carry its own focus. The first one found
// becomes magic.ritual_focus when that is empty; every per-spell copy goes.
void EngineUserConfigurationServiceTest::perSpellRitualFocusMovesToTheOneMagicSetting() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global: {}\n"
        "characters:\n"
        "  Alaint:\n"
        "    magic:\n"
        "      buff_configuration:\n"
        "        sets:\n"
        "          default:\n"
        "            buffs:\n"
        "              - {name: Heal, mana: 33}\n"
        "              - {name: Perseverance of Peri, mana: 650, focus: {adjective: platinum, noun: owl, worn: true}}\n"
        "          medic_plant:\n"
        "            buffs:\n"
        "              - {name: Embrace of the Vela, mana: 2000, focus: {adjective: platinum, noun: owl, worn: true}}\n"
        "  Tirax:\n"
        "    magic:\n"
        "      buff_configuration:\n"
        "        sets: {buff_om: {buffs: [{name: Persistence of Mana, mana: 700, focus: {noun: triquetra, worn: true}}]}}\n"
        "  Draegoth:\n"
        "    magic:\n"
        "      ritual_focus: {adjective: silver, noun: rod, carried: sheathed, tied_to: belt}\n"
        "      training:\n"
        "        spells: {Utility: {name: Read the Ripples, mana: 300, focus: bone rod, tied_focus: belt}}\n"));

    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult reload = service.reload();
    QVERIFY2(reload.loaded, qPrintable(reload.error));

    const QByteArray migrated = readFile(path);
    // Every "focus" left in the file is a ritual_focus.
    QVERIFY2(migrated.count("focus") == migrated.count("ritual_focus"),
             migrated.constData());
    QVERIFY(migrated.contains("name: Heal"));
    QVERIFY(migrated.contains("mana: 2000"));
    // Alaint and Tirax get their one item; Draegoth's own master wins and
    // loses the one-package "kept" choice (always worn now).
    QCOMPARE(migrated.count("ritual_focus"), 3);
    QCOMPARE(migrated.count("noun: owl"), 1);
    QVERIFY(migrated.contains("adjective: platinum"));
    QVERIFY(migrated.contains("noun: triquetra"));
    QVERIFY(migrated.contains("noun: rod"));
    QVERIFY(!migrated.contains("carried"));
    QVERIFY(!migrated.contains("tied_to"));
    QVERIFY(!migrated.contains("bone"));
}

// Money is whole platinum (Brachius 2026-10-06): 0.5 and 0.4 saved from the old
// defaults round up to 1; whole values stay as they are.
void EngineUserConfigurationServiceTest::platinumMoneySettingsRoundUpToWholePlatinum() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global: {}\n"
        "characters:\n"
        "  Matza:\n"
        "    workorders: {cash_on_hand_platinum: 0.5}\n"
        "    activities: {safe_room_healing: {guild: Bard, withdraw_platinum: 0.4}}\n"
        "  Tirax:\n"
        "    workorders: {cash_on_hand_platinum: 20}\n"));

    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult reload = service.reload();
    QVERIFY2(reload.loaded, qPrintable(reload.error));

    const QByteArray migrated = readFile(path);
    QVERIFY2(!migrated.contains("0.5") && !migrated.contains("0.4"), migrated.constData());
    QVERIFY(migrated.contains("cash_on_hand_platinum: 1"));
    QVERIFY(migrated.contains("withdraw_platinum: 1"));
    QVERIFY(migrated.contains("cash_on_hand_platinum: 20"));
}

// "Command after cast" is gone (Brachius 2026-10-07): a saved pet order becomes
// an after-list line "command <order>" and the row names the pet it waited
// for, in character and hunt layers, buff rows and offensive-spell rows.
void EngineUserConfigurationServiceTest::petCommandAfterCastFoldsIntoTheAfterList() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global: {}\n"
        "characters:\n"
        "  Alaint:\n"
        "    offensive_spells:\n"
        "      - {name: Lethargy, mana: 10}\n"
        "    magic:\n"
        "      buff_configuration:\n"
        "        sets:\n"
        "          default:\n"
        "            buffs:\n"
        "              - {name: Vigor, mana: 34, pet_type: warrior, cast: cast warrior, command: warrior to behavior aggressive, after: [bob]}\n"
        "    hunts:\n"
        "      first_aid:\n"
        "        offensive_spells:\n"
        "          - {name: Guardian Spirit, mana: 25, command: warrior to behavior aggressive}\n"));

    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult reload = service.reload();
    QVERIFY2(reload.loaded, qPrintable(reload.error));

    const QByteArray migrated = readFile(path);
    QVERIFY2(!migrated.contains("command: warrior"), migrated.constData());
    QCOMPARE(migrated.count("- command warrior to behavior aggressive"), 2);
    // The buff row keeps its own after line and its own pet; the hunt's
    // Guardian Spirit row gains the pet the old field waited for.
    QVERIFY(migrated.contains("- bob"));
    QCOMPARE(migrated.count("pet_type: warrior"), 2);
    QVERIFY(migrated.contains("name: Lethargy"));
}

// Studio cleanup (Brachius 2026-10-04): dead keys go, a duplicate's value is
// carried only when the kept field has none, and each Crafting-page belt
// hands its short typed name to the Gear belt its tools are tied to before
// the Crafting-page tool lists and belts are dropped.
void EngineUserConfigurationServiceTest::studioCleanupDropsDeadCopiesAndMovesBeltsToGear() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  hometown: Crossing\n"
        "  sort_auto_head: true\n"
        "  theurgy_supply_container: backpack\n"
        "  diagnostics: {enabled: true}\n"
        "  cambrinth: armband\n"
        "  cambrinth_cap: 32\n"
        "  cambrinth_invoke_exact_amount: false\n"
        "  cambrinth_items: [{name: null, cap: null, stored: null}]\n"
        "  cambrinth_num_charges: 4\n"
        "  combat_trainer_buffs_force_cambrinth: true\n"
        "  prep_scaling_factor: 0.85\n"
        "characters:\n"
        "  Alaint:\n"
        "    hometown: Shard\n"
        "    sort_auto_head: true\n"
        "    character: {home_town: Shard}\n"
        "    diagnostics: {enabled: false}\n"
        "    safety_exit_when_stunned: true\n"
        "    empath_healing: {hs: [50, 49], vh: [50, 49]}\n"
        "    empath_vitality_threshold: 80\n"
        "    hunts:\n"
        "      firstaid: {empath_vitality_threshold: 95, dance_threshold: 2}\n"
        "      empty: {}\n"
        "    waggle_sets: {default: {Heal: {mana: 33, cambrinth: [33, 33]}}}\n"
        "    stop_hunting_if_bleeding: true\n"
        "    magic:\n"
        "      cambrinth: cambrinth prism\n"
        "      cambrinth_cap: 108\n"
        "      cambrinth_invoke_exact_amount: true\n"
        "      buff_configuration: {sets: {default: {buffs: [{name: Heal, mana: 33}]}}}\n"
        "    workorders: {override_store: true, repair_own_tools: true}\n"
        "    activities:\n"
        "      burgle_lockpick_container: lockpick wristband\n"
        "      pick_lockpick_container: lockpick wristband\n"
        "      theurgy_supply_container: backpack\n"
        "      flint_lighter: blade\n"
        "      pick_hindering_gear: small shield; parry stick\n"
        "      first_aid_textbook: textbook\n"
        "      first_aid_textbook_type: treatise\n"
        "      first_aid_instrument: false\n"
        "      locksmithing: {lockpick_container: lockpick wristband, sell_loot: false}\n"
        "    crafting:\n"
        "      crafting_container: backpack\n"
        "      forging_tools: [forging hammer, articulated tongs]\n"
        "      shaping_tools: [carving knife]\n"
        "      forging_belt: {name: forger's belt, items: [forging hammer, articulated tongs]}\n"
        "      engineering_belt: {name: carp belt, items: [carving knife, tapered rasp]}\n"
        "      outfitting_belt: {name: tailor's belt, items: [sewing needles, scissors]}\n"
        "      alchemy_belt: {}\n"
        "    gear:\n"
        "      items:\n"
        "        - {description: forging hammer with a cloth grip, adjective: forging, noun: hammer, category: tool, belt: rugged forger's belt}\n"
        "        - {description: articulated tongs, adjective: articulated, noun: tongs, category: tool, belt: rugged forger's belt}\n"
        "        - {description: carving knife, adjective: carving, noun: knife, category: tool, belt: white bourde carpenter's belt}\n"
        "        - {description: tapered rasp, adjective: tapered, noun: rasp, category: tool, belt: white bourde carpenter's belt}\n"
        "        - {description: clockwork scissors, adjective: clockwork, noun: scissors, category: tool, belt: tailor's belt}\n"
        "        - {description: thin sewing needles, adjective: sewing, noun: needles, category: tool, belt: tailor.belt}\n"
        "        - {description: knitting needles, adjective: knitting, noun: needles, category: tool}\n"
        "      belts:\n"
        "        - {name: rugged forger's belt}\n"
        "        - {name: white bourde carpenter's belt}\n"
        "        - {name: tailor's belt}\n"
        "        - {name: tailor.belt}\n"
        "  Tirax:\n"
        "    theurgy_supply_container: haversack\n"
        "    activities:\n"
        "      theurgy_supply_container: backpack\n"
        "      burgle_lockpick_container: lockpick ring\n"));

    UserConfigurationService service(path, schema());
    const ConfigurationReloadResult reload = service.reload();
    QVERIFY2(reload.loaded, qPrintable(reload.error));

    const QByteArray migrated = readFile(path);
    QVERIFY2(!migrated.contains("hometown:"), migrated.constData());
    QVERIFY(migrated.contains("home_town: Shard"));
    QVERIFY(!migrated.contains("sort_auto_head"));
    QVERIFY(!migrated.contains("override_store"));
    QVERIFY(migrated.contains("repair_own_tools: true"));
    QVERIFY(!migrated.contains("burgle_lockpick_container"));
    QVERIFY(!migrated.contains("forging_tools"));
    QVERIFY(!migrated.contains("shaping_tools"));
    QVERIFY(!migrated.contains("_belt:"));
    QVERIFY(migrated.contains("crafting_container: backpack"));
    QVERIFY(!migrated.contains("tailor.belt"));
    // The second pass: the diagnostics switch, the dead leftovers and the
    // top-level cambrinth duplicates go; the Magic page's cambrinth fields
    // and the settings that only LOOK similar stay.
    QVERIFY(!migrated.contains("diagnostics"));
    QVERIFY(!migrated.contains("safety_exit_when_stunned"));
    QVERIFY(!migrated.contains("pick_hindering_gear"));
    QVERIFY(!migrated.contains("first_aid_textbook:"));
    QVERIFY(!migrated.contains("first_aid_instrument"));
    QVERIFY(!migrated.contains("armband"));
    QVERIFY(!migrated.contains("cambrinth_items"));
    QVERIFY(!migrated.contains("cambrinth_num_charges"));
    QVERIFY(!migrated.contains("buffs_force_cambrinth"));
    // The old copy of the buff sets goes; the Buffs page's sets stay.
    QVERIFY(!migrated.contains("waggle_sets"));
    // The hunt's in-combat Empath healing settings go, from the character
    // and from inside a hunt layer; the layer and its other values stay.
    QVERIFY(!migrated.contains("empath_healing"));
    QVERIFY(!migrated.contains("empath_vitality_threshold"));
    QVERIFY(migrated.contains("dance_threshold: 2"));
    QVERIFY(migrated.contains("firstaid"));
    QVERIFY(migrated.contains("empty"));
    QVERIFY(migrated.contains("buff_configuration"));
    QVERIFY(migrated.contains("name: Heal"));
    QVERIFY(migrated.contains("first_aid_textbook_type: treatise"));
    QVERIFY(migrated.contains("stop_hunting_if_bleeding: true"));
    QCOMPARE(service.lookup(QStringLiteral("global"),
        QStringLiteral("prep_scaling_factor")).value.toDouble(), 0.85);
    QCOMPARE(service.lookup(QStringLiteral("character:Alaint"),
        QStringLiteral("magic.cambrinth")).value.toString(),
        QStringLiteral("cambrinth prism"));
    QCOMPARE(service.lookup(QStringLiteral("character:Alaint"),
        QStringLiteral("magic.cambrinth_cap")).value.toInt(), 108);
    QCOMPARE(service.lookup(QStringLiteral("character:Alaint"),
        QStringLiteral("magic.cambrinth_invoke_exact_amount")).value.toBool(),
        true);
    // The kept lockpick field keeps its value; the nested copy is gone but
    // its neighbours stay.
    QCOMPARE(service.lookup(QStringLiteral("character:Alaint"),
        QStringLiteral("activities.pick_lockpick_container")).value.toString(),
        QStringLiteral("lockpick wristband"));
    const QVariantMap locksmithing = service.lookup(
        QStringLiteral("character:Alaint"),
        QStringLiteral("activities.locksmithing")).value.toMap();
    QVERIFY(!locksmithing.contains(QStringLiteral("lockpick_container")));
    QVERIFY(locksmithing.contains(QStringLiteral("sell_loot")));
    // A copy with a value and no kept value is carried over...
    QCOMPARE(service.lookup(QStringLiteral("character:Alaint"),
        QStringLiteral("flint_lighter")).value.toString(),
        QStringLiteral("blade"));
    QCOMPARE(service.lookup(QStringLiteral("character:Tirax"),
        QStringLiteral("activities.pick_lockpick_container")).value.toString(),
        QStringLiteral("lockpick ring"));
    // ...one that only repeats the shared value is simply dropped (the one
    // "backpack" left in the file is the shared value itself)...
    QCOMPARE(migrated.count("theurgy_supply_container: backpack"), 1);
    // ...and the kept field's own value always wins.
    QCOMPARE(service.lookup(QStringLiteral("character:Tirax"),
        QStringLiteral("theurgy_supply_container")).value.toString(),
        QStringLiteral("haversack"));

    const GearConfigurationParseResult gear =
        service.gearConfiguration(QStringLiteral("Alaint"));
    QVERIFY2(gear.ok, qPrintable(gear.error));
    QCOMPARE(gear.configuration.belts.size(), 3);
    QHash<QString, QString> typed;
    for (const GearConfigurationBelt &belt : gear.configuration.belts)
        typed.insert(belt.name, belt.reference());
    QCOMPARE(typed.value(QStringLiteral("rugged forger's belt")),
             QStringLiteral("forger's belt"));
    QCOMPARE(typed.value(QStringLiteral("white bourde carpenter's belt")),
             QStringLiteral("carp belt"));
    QCOMPARE(typed.value(QStringLiteral("tailor's belt")),
             QStringLiteral("tailor's belt"));
    // The misspelled belt on the needles row is the tailor's belt.
    for (const GearConfigurationItem &item : gear.configuration.items) {
        if (item.adjective == QStringLiteral("sewing"))
            QCOMPARE(item.belt, QStringLiteral("tailor's belt"));
        if (item.adjective == QStringLiteral("knitting"))
            QVERIFY(item.belt.isEmpty());
    }

    // A second load changes nothing.
    QVERIFY(service.reload().loaded);
    QCOMPARE(readFile(path), migrated);
}

// Never ship a settings conversion that has not read the real file
// (2026-10-04). Skipped unless GRAYDR_PROFILE_COPY names a COPY of
// engine.yaml; the converted copy is left beside it for comparison.
void EngineUserConfigurationServiceTest::migratesACopyOfTheLiveProfileWhenProvided() {
    const QString source = QString::fromLocal8Bit(
        qgetenv("GRAYDR_PROFILE_COPY"));
    if (source.isEmpty()) QSKIP("GRAYDR_PROFILE_COPY is not set");
    const QString path = source + QStringLiteral(".migrated.yaml");
    QFile::remove(path);
    QVERIFY(QFile::copy(source, path));
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY2(!metadata.isEmpty(), "packaged configuration metadata not found");
    QString schemaError;
    const auto fields = userConfigurationSchema(
        metadata, QFileInfo(metadata).dir().path(), &schemaError);
    QVERIFY2(schemaError.isEmpty(), qPrintable(schemaError));
    UserConfigurationService service(path, fields);
    const ConfigurationReloadResult first = service.reload();
    QVERIFY2(first.loaded, qPrintable(first.error));
    const QByteArray migrated = readFile(path);
    const ConfigurationReloadResult second = service.reload();
    QVERIFY2(second.loaded, qPrintable(second.error));
    QCOMPARE(readFile(path), migrated);
}

void EngineUserConfigurationServiceTest::packagedScriptManifestsFormAValidFriendlySchema() {
    const QString metadata = QFINDTESTDATA(
        "../deploy/common/scripts/configuration-studio.yaml");
    QVERIFY2(!metadata.isEmpty(), "packaged configuration metadata not found");
    const QString scripts = QFileInfo(metadata).dir().path();
    QString error;
    const auto fields = userConfigurationSchema(metadata, scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(fields.size() > builtInUserConfigurationSchema().size());
    QSet<QString> ids;
    QHash<QString, ConfigurationFieldSchema> byId;
    for (const auto& field : fields) {
        QVERIFY2(!ids.contains(field.id), qPrintable(
            QStringLiteral("duplicate packaged setting id: %1").arg(field.id)));
        ids.insert(field.id);
        byId.insert(field.id, field);
        QVERIFY(!field.label.trimmed().isEmpty());
        QVERIFY(!field.sectionLabel.trimmed().isEmpty());
        QVERIFY2(!field.label.contains(QStringLiteral("copper"),
                                       Qt::CaseInsensitive),
                 qPrintable(field.id));
        if (field.sectionId == QStringLiteral("locksmithing")) {
            QVERIFY2(!field.helpText.trimmed().isEmpty(), qPrintable(field.id));
            QVERIFY2(field.helpText != QStringLiteral(
                "Disarm and pick configured lockbox sources."),
                qPrintable(field.id));
        }
    }
    QVERIFY(ids.contains(QStringLiteral("magic.training")));
    QVERIFY(ids.contains(QStringLiteral("gear_sets")));
    QVERIFY(ids.contains(QStringLiteral("activities.pick_trap_blacklist")));
    QVERIFY(!ids.contains(QStringLiteral("activities.pick_pick_quick_threshold")));
    QVERIFY(!ids.contains(QStringLiteral("activities.pick_disarm_quick_threshold")));
    QVERIFY(!ids.contains(QStringLiteral("cast_only_to_train")));
    QVERIFY(!ids.contains(QStringLiteral("runestone_storage")));
    QVERIFY(ids.contains(QStringLiteral("magic.runestone_storage")));
    const QJsonObject workorderDifficulty = byId.value(QStringLiteral(
        "workorders.diff")).valueSchema;
    const QJsonObject workorderDifficultyProperties = workorderDifficulty
        .value(QStringLiteral("properties")).toObject();
    QCOMPARE(workorderDifficultyProperties.value(QStringLiteral("default"))
        .toObject().value(QStringLiteral("default")).toString(),
        QStringLiteral("challenging"));
    const QJsonObject trainingAbilities = byId.value(QStringLiteral(
        "training_abilities")).valueSchema;
    QCOMPARE(trainingAbilities.value(QStringLiteral("type")).toString(),
             QStringLiteral("array"));
    const QJsonObject trainingAbilityName = trainingAbilities
        .value(QStringLiteral("items")).toObject()
        .value(QStringLiteral("properties")).toObject()
        .value(QStringLiteral("name")).toObject();
    QCOMPARE(trainingAbilityName.value(QStringLiteral("type")).toString(),
             QStringLiteral("enum"));
    QVERIFY(trainingAbilityName.value(QStringLiteral("choices")).toArray()
        .contains(QStringLiteral("Charged Maneuver")));
    const QString combatRuntime = QString::fromUtf8(readFile(QDir(scripts)
        .filePath(QStringLiteral("lib/64-combat-processes.lua"))));
    const QRegularExpression abilityBlockExpression(QStringLiteral(
        "processes\\.TRAINING_ABILITY_NAMES\\s*=\\s*\\{([\\s\\S]*?)\\n\\}"));
    const QRegularExpressionMatch abilityBlock =
        abilityBlockExpression.match(combatRuntime);
    QVERIFY(abilityBlock.hasMatch());
    QStringList runtimeAbilityNames;
    const QRegularExpression quotedName(QStringLiteral("\"([^\"]+)\""));
    auto nameMatch = quotedName.globalMatch(abilityBlock.captured(1));
    while (nameMatch.hasNext())
        runtimeAbilityNames.append(nameMatch.next().captured(1));
    QStringList manifestAbilityNames;
    for (const QJsonValue &choice : trainingAbilityName
            .value(QStringLiteral("choices")).toArray())
        manifestAbilityNames.append(choice.toString());
    QCOMPARE(manifestAbilityNames, runtimeAbilityNames);
    QCOMPARE(byId.value(QStringLiteral("gem_pouch_adjective")).sectionId,
             QStringLiteral("gem-pouches"));
    QCOMPARE(byId.value(QStringLiteral("gem_pouch_noun")).sectionId,
             QStringLiteral("gem-pouches"));
    QCOMPARE(byId.value(QStringLiteral("activities.pick_box_pouch_adjective"))
        .sectionId, QStringLiteral("gem-pouches"));
    QVERIFY(!ids.contains(QStringLiteral("activities.gem_pouch_adjective")));
    QVERIFY(!ids.contains(QStringLiteral("activities.gem_pouch_noun")));
    QVERIFY(!ids.contains(QStringLiteral("activities.burgle_can_use_bin")));
    QCOMPARE(byId.value(QStringLiteral("activities.burgle_pawn_room"))
        .defaultValue.toInt(), 0);
    QCOMPARE(byId.value(QStringLiteral("activities.burgle_bin_room"))
        .defaultValue.toInt(), 0);
    QVERIFY(!ids.contains(QStringLiteral("activities.tarantula_enabled")));
    QVERIFY(!ids.contains(QStringLiteral("activities.tarantula_debug")));
    QVERIFY(!ids.contains(QStringLiteral("activities.tarantula_hunt_stop_skills")));
    QVERIFY(!ids.contains(QStringLiteral("activities.tarantula_hunt_stop_threshold")));
    QVERIFY(!ids.contains(QStringLiteral("character.guild")));
    QVERIFY(!ids.contains(QStringLiteral("character.circle")));
    QVERIFY(!ids.contains(QStringLiteral("workorders.cash_on_hand")));
    QVERIFY(!ids.contains(QStringLiteral("crafting.forge_private_forge_cost")));
    QVERIFY(!ids.contains(QStringLiteral("activities.safe_room.withdraw_amount")));
    QVERIFY(ids.contains(QStringLiteral("workorders.cash_on_hand_platinum")));
    // Whole platinum only (Brachius 2026-10-06).
    QCOMPARE(byId.value(QStringLiteral("workorders.cash_on_hand_platinum"))
        .type, ConfigurationFieldType::Integer);
    QCOMPARE(byId.value(QStringLiteral("workorders.cash_on_hand_platinum"))
        .defaultValue.toInt(), 1);
    QVERIFY(ids.contains(QStringLiteral(
        "crafting.forge_private_forge_cost_platinum")));
    const QJsonObject safeRoomProperties = byId.value(QStringLiteral(
        "activities.safe_room_healing")).valueSchema
            .value(QStringLiteral("properties")).toObject();
    QVERIFY(safeRoomProperties.contains(QStringLiteral("withdraw_platinum")));
    QVERIFY(!safeRoomProperties.contains(QStringLiteral("withdraw_amount")));
}

void EngineUserConfigurationServiceTest::scriptManifestsCoverCombatHuntingAndCraftingShapesWithoutCodeChanges() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString scripts = temporary.filePath(QStringLiteral("scripts"));
    QVERIFY(QDir().mkpath(QDir(scripts).filePath(QStringLiteral("activities"))));

    writeFile(QDir(scripts).filePath(QStringLiteral("combat-trainer.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: combat-trainer, label: Combat Trainer, section_order: 100}\n"
            "fields:\n"
            "  - id: combat_trainer\n"
            "    type: object\n"
            "    scope: both\n"
            "    properties:\n"
            "      enabled: {type: boolean, label: Enabled, default: true}\n"
            "      gear_sets:\n"
            "        type: map\n"
            "        label: Gear sets\n"
            "        values:\n"
            "          type: array\n"
            "          items:\n"
            "            type: object\n"
            "            properties:\n"
            "              noun: {type: string, required: true}\n"
            "              hands: {type: integer, minimum: 1, maximum: 2}\n"));
    writeFile(QDir(scripts).filePath(QStringLiteral("hunting-buddy.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: hunting-buddy, label: Hunting Buddy, section_order: 110}\n"
            "fields:\n"
            "  - id: hunting_info\n"
            "    type: array\n"
            "    scope: both\n"
            "    items:\n"
            "      type: object\n"
            "      properties:\n"
            "        zone: {type: string, required: true}\n"
            "        rooms: {type: array, items: {type: integer}}\n"
            "        tactics: {type: array, items: {type: string}}\n"));
    writeFile(QDir(scripts).filePath(QStringLiteral("workorders.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: workorders, label: Workorders, section_order: 120}\n"
            "fields:\n"
            "  - id: workorders\n"
            "    type: object\n"
            "    scope: both\n"
            "    properties:\n"
            "      disciplines:\n"
            "        type: map\n"
            "        values:\n"
            "          type: object\n"
            "          properties:\n"
            "            enabled: {type: boolean}\n"
            "            recipes:\n"
            "              type: map\n"
            "              values:\n"
            "                type: object\n"
            "                properties:\n"
            "                  quantity: {type: integer, minimum: 1}\n"
            "                  materials: {type: array, items: {type: string}}\n"));

    QString error;
    const auto fields = userConfigurationSchema(QString(), scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const int builtIns = builtInUserConfigurationSchema().size();
    QCOMPARE(fields.size(), builtIns + 3);
    QCOMPARE(fields.at(builtIns).type, ConfigurationFieldType::Structured);
    QCOMPARE(fields.at(builtIns).valueSchema.value(QStringLiteral("type")).toString(),
             QStringLiteral("object"));

    const QString configuration = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(configuration, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  combat_trainer:\n"
        "    enabled: true\n"
        "    gear_sets:\n"
        "      sword:\n"
        "        - {noun: broadsword, hands: 1}\n"
        "  hunting_info:\n"
        "    - {zone: gryphons, rooms: [101, 102], tactics: [bob, weave]}\n"
        "  workorders:\n"
        "    disciplines:\n"
        "      forging:\n"
        "        enabled: true\n"
        "        recipes:\n"
        "          shovel: {quantity: 3, materials: [steel, wood]}\n"
        "characters:\n"
        "  Luxur: {}\n"));
    UserConfigurationService service(configuration, fields);
    const auto loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    const ConfigurationLookupResult combatLookup = service.lookup(
        QStringLiteral("character:Luxur"),
        QStringLiteral("combat_trainer"));
    QVERIFY2(combatLookup.ok(), qPrintable(combatLookup.diagnostic));
    const QVariantMap combat = combatLookup.value.toMap();
    QVERIFY(combat.contains(QStringLiteral("gear_sets")));
    QVERIFY(!combat.value(QStringLiteral("gear_sets")).toMap()
             .value(QStringLiteral("sword")).toList().isEmpty());
    QCOMPARE(combat.value(QStringLiteral("gear_sets")).toMap()
             .value(QStringLiteral("sword")).toList().first().toMap()
             .value(QStringLiteral("noun")).toString(), QStringLiteral("broadsword"));
    const QVariantList hunts = service.lookup(
        QStringLiteral("character:Luxur"),
        QStringLiteral("hunting_info")).value.toList();
    QCOMPARE(hunts.first().toMap().value(QStringLiteral("rooms"))
             .toList().size(), 2);

    QVariantList brokenHunts = hunts;
    QVariantMap brokenZone = brokenHunts.first().toMap();
    brokenZone.insert(QStringLiteral("rooms"),
                      QVariantList{QStringLiteral("not-a-room")});
    brokenHunts[0] = brokenZone;
    const auto issues = service.validate(QStringLiteral("character:Luxur"),
        service.revision(), {ConfigurationEdit{
            QStringLiteral("hunting_info"), brokenHunts, false}});
    QCOMPARE(issues.size(), 1);
    QCOMPARE(issues.first().code, QStringLiteral("invalid_type"));
}

void EngineUserConfigurationServiceTest::builtInActivitiesLoadTypedCharacterValues() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "characters:\n"
            "  Tirax:\n"
            "    character: {home_town: Shard, f2p: true}\n"
            "    safe_room: 2032019\n"
            "    activities:\n"
            "      pouch_adjective: suede\n"
            "      burgle_room: 2102001\n"
            "      burgle_use_lockpick_ring: false\n"
            "      burgle_max_priority_mindstate: 18\n"
            "      burgle_stealth_inside: false\n"
            "      burgle_item_whitelist: memory orb; jewelry box\n"
            "      f2p_banker_name: Luxur\n"
            "      f2p_banker_room: 2015401\n"
            "      pick_room: 2032019\n"
            "      pick_box_sources: backpack; lootbag\n"
            "      pick_lockpick_container: lockpick wristcuff\n"
            "      pick_box_pouch_adjective: dotted\n"
            "      pick_stop_on_mindlock: true\n"
            "      pick_too_hard_threshold: 99\n"));
    UserConfigurationService service(path, builtInUserConfigurationSchema());
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));

    const QString scope = QStringLiteral("character:Tirax");
    QCOMPARE(service.lookup(scope, QStringLiteral("character.home_town"))
                     .value.toString(), QStringLiteral("Shard"));
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("character.subscription_tier"))
                     .value.toString(), QStringLiteral("f2p"));
    QCOMPARE(service.lookup(scope, QStringLiteral("character.f2p")).error,
             ConfigurationReadError::UnknownField);
    QCOMPARE(service.lookup(scope, QStringLiteral("safe_room"))
                     .value.toLongLong(), qint64(2032019));
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("activities.pouch_adjective"))
                     .value.toString(), QStringLiteral("suede"));
    // A saved single burgle room comes back as a list of one (2026-11-05).
    const QVariantList burgleRooms = service.lookup(
            scope, QStringLiteral("activities.burgle_room")).value.toList();
    QCOMPARE(burgleRooms.size(), 1);
    QCOMPARE(burgleRooms.first().toLongLong(), qint64(2102001));
    QCOMPARE(service.lookup(
                 scope, QStringLiteral("activities.burgle_use_lockpick_ring"))
                 .value.toBool(), false);
    QCOMPARE(service.lookup(
                 QStringLiteral("character:Other"),
                 QStringLiteral("activities.burgle_use_lockpick_ring"))
                 .value.toBool(), true);
    QCOMPARE(service.lookup(
                 scope,
                 QStringLiteral("activities.burgle_max_priority_mindstate"))
                 .value.toLongLong(), qint64(18));
    QCOMPARE(service.lookup(
                 QStringLiteral("character:Other"),
                 QStringLiteral("activities.burgle_max_priority_mindstate"))
                 .value.toLongLong(), qint64(26));
    QCOMPARE(service.lookup(
                 scope, QStringLiteral("activities.burgle_stealth_inside"))
                 .value.toBool(), false);
    QCOMPARE(service.lookup(
                 QStringLiteral("character:Other"),
                 QStringLiteral("activities.burgle_stealth_inside"))
                 .value.toBool(), true);
    QCOMPARE(service.lookup(scope, QStringLiteral("activities.f2p_banker_name"))
                     .value.toString(), QStringLiteral("Luxur"));
    QCOMPARE(service.lookup(scope, QStringLiteral("activities.f2p_banker_room"))
                     .value.toLongLong(), qint64(2015401));
    QCOMPARE(service.lookup(scope, QStringLiteral("activities.pick_room"))
                     .value.toLongLong(), qint64(2032019));
    QCOMPARE(service.lookup(scope, QStringLiteral("activities.pick_box_sources"))
                     .value.toString(), QStringLiteral("backpack; lootbag"));
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("activities.pick_lockpick_container"))
                     .value.toString(), QStringLiteral("lockpick wristcuff"));
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("activities.pick_box_pouch_adjective"))
                     .value.toString(), QStringLiteral("dotted"));
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("activities.pick_stop_on_mindlock"))
                     .value.toBool(), true);
    QCOMPARE(service.lookup(scope,
                            QStringLiteral("activities.pick_too_hard_threshold"))
                     .value.toLongLong(), qint64(99));
}

void EngineUserConfigurationServiceTest::externalStudioMetadataAddsFriendlyFieldsWithoutCodeChanges() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString metadata = temporary.filePath(
            QStringLiteral("configuration-studio.yaml"));
    writeFile(metadata, QByteArray(
            "schema_version: 1\n"
            "fields:\n"
            "  - id: new_script.enabled\n"
            "    section: new-script\n"
            "    section_label: New Script\n"
            "    section_order: 90\n"
            "    field_order: 10\n"
            "    label: Enable new script\n"
            "    help: Runs the new script when selected.\n"
            "    type: boolean\n"
            "    scope: character\n"
            "    default: false\n"
            "  - id: new_script.mode\n"
            "    section: new-script\n"
            "    section_label: New Script\n"
            "    label: Mode\n"
            "    type: choice\n"
            "    choices:\n"
            "      - {value: safe, label: Safe}\n"
            "      - fast\n"
            "    default: safe\n"));

    QString error;
    const auto fields = userConfigurationSchema(metadata, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const int builtInCount = builtInUserConfigurationSchema().size();
    QCOMPARE(fields.size(), builtInCount + 2);
    QCOMPARE(fields.at(builtInCount).id, QStringLiteral("new_script.enabled"));
    QCOMPARE(fields.at(builtInCount).type, ConfigurationFieldType::Boolean);
    QCOMPARE(fields.at(builtInCount).scope,
             ConfigurationFieldScope::CharacterOnly);
    QCOMPARE(fields.last().choices.size(), 2);
    QCOMPARE(fields.last().choices.last().value, QStringLiteral("fast"));
}

void EngineUserConfigurationServiceTest::loadsGlobalAndCharacterScopesWithInheritance() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());

    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    QVERIFY(loaded.revision >= quint64(1));

    QString error;
    const ConfigurationScopeSnapshot global = service.snapshot(
            QStringLiteral("global"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(global.scopeLabel, QStringLiteral("Global"));
    QCOMPARE(global.fields.size(), 4);
    QCOMPARE(global.values.value(QStringLiteral("combat.retreat_health"))
             .effectiveValue.toInt(), 42);
    QVERIFY(global.values.value(QStringLiteral("combat.retreat_health"))
            .hasLocalOverride);

    const ConfigurationScopeSnapshot luxur = service.snapshot(
            QStringLiteral("character:Luxur"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(luxur.scopeLabel, QStringLiteral("Luxur"));
    QCOMPARE(luxur.values.value(QStringLiteral("combat.retreat_health"))
             .effectiveValue.toInt(), 42);
    QCOMPARE(luxur.values.value(QStringLiteral("combat.retreat_health"))
             .sourceLabel, QStringLiteral("Global setting"));
    QCOMPARE(luxur.values.value(QStringLiteral("combat.auto_loot"))
             .effectiveValue.toBool(), false);
    QVERIFY(luxur.values.value(QStringLiteral("combat.auto_loot"))
            .hasLocalOverride);
    QCOMPARE(luxur.values.value(QStringLiteral("character.title"))
             .effectiveValue.toString(), QStringLiteral("Scout"));
}

void EngineUserConfigurationServiceTest::directLookupsReturnTypedEffectiveValues() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    const ConfigurationLookupResult local = service.lookup(
            QStringLiteral("character:Luxur"),
            QStringLiteral("combat.auto_loot"));
    QVERIFY(local.ok());
    QCOMPARE(local.value.type(), QVariant::Bool);
    QCOMPARE(local.value.toBool(), false);
    QVERIFY(local.hasLocalOverride);
    QCOMPARE(local.sourceLabel, QStringLiteral("Luxur"));
    QCOMPARE(local.revision, service.revision());

    const ConfigurationLookupResult inherited = service.lookup(
            QStringLiteral("character:Other"),
            QStringLiteral("combat.retreat_health"));
    QVERIFY(inherited.ok());
    QCOMPARE(inherited.value.toInt(), 42);
    QVERIFY(!inherited.hasLocalOverride);
    QCOMPARE(inherited.sourceLabel, QStringLiteral("Global setting"));

    const ConfigurationLookupResult builtIn = service.lookup(
            QStringLiteral("character:Other"),
            QStringLiteral("character.title"));
    QVERIFY(builtIn.ok());
    QCOMPARE(builtIn.value.toString(), QStringLiteral("Standard"));
    QCOMPARE(builtIn.sourceLabel, QStringLiteral("Default"));

    QCOMPARE(service.lookup(QStringLiteral("character:Luxur"),
                            QStringLiteral("missing.field")).error,
             ConfigurationReadError::UnknownField);
    QCOMPARE(service.lookup(QStringLiteral("party:Luxur"),
                            QStringLiteral("combat.auto_loot")).error,
             ConfigurationReadError::UnknownScope);

    UserConfigurationService unavailable(path, schema());
    QCOMPARE(unavailable.lookup(QStringLiteral("character:Luxur"),
                                QStringLiteral("combat.auto_loot")).error,
             ConfigurationReadError::Unavailable);
}

void EngineUserConfigurationServiceTest::optionalRegisteredFieldWithoutValueIsAbsent() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray("schema_version: 1\n"));

    ConfigurationFieldSchema optional = field(
            QStringLiteral("magic.buff_configuration"),
            ConfigurationFieldType::Structured, QVariant());
    optional.hasDefault = false;
    optional.valueSchema = QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")}
    };

    UserConfigurationService service(path, {optional});
    QVERIFY(service.reload().loaded);
    QCOMPARE(service.lookup(QStringLiteral("global"), optional.id).error,
             ConfigurationReadError::UnknownField);
    QCOMPARE(service.lookup(QStringLiteral("character:Brachius"),
                            optional.id).error,
             ConfigurationReadError::UnknownField);
}

void EngineUserConfigurationServiceTest::quarantinesInvalidFieldWithoutBlankingConfiguration() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "global: {combat: {retreat_health: fast}}\n"));
    const ConfigurationReloadResult loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));
    const auto invalid = service.lookup(
            QStringLiteral("global"),
            QStringLiteral("combat.retreat_health"));
    QCOMPARE(invalid.error, ConfigurationReadError::InvalidValue);
    QVERIFY(invalid.diagnostic.contains(QStringLiteral("whole number")));

    QString error;
    const auto snapshot = service.snapshot(QStringLiteral("global"), &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(snapshot.values.value(QStringLiteral("combat.retreat_health"))
             .effectiveValue.toString(), QStringLiteral("fast"));
}

void EngineUserConfigurationServiceTest::validatesTypedEditsWithoutWriting() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    const QByteArray before = readFile(path);

    QList<ConfigurationEdit> edits = {
        {QStringLiteral("combat.retreat_health"), 99, false},
        {QStringLiteral("character.title"), QString(32, QLatin1Char('x')), false},
        {QStringLiteral("missing.setting"), true, false}
    };
    const auto issues = service.validate(
            QStringLiteral("character:Luxur"), service.revision(), edits);
    QCOMPARE(issues.size(), 3);
    QCOMPARE(issues.at(0).fieldId, QStringLiteral("combat.retreat_health"));
    QCOMPARE(issues.at(1).fieldId, QStringLiteral("character.title"));
    QCOMPARE(issues.at(2).code, QStringLiteral("unknown_field"));
    QCOMPARE(readFile(path), before);
}

void EngineUserConfigurationServiceTest::decimalFieldsValidateAndRoundTrip() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  crafting:\n"
        "    forge_private_forge_cost_platinum: 0.5\n"));

    // A price, so still decimal (money settings themselves are whole
    // platinum since 2026-10-06).
    ConfigurationFieldSchema decimal = field(
        QStringLiteral("crafting.forge_private_forge_cost_platinum"),
        ConfigurationFieldType::Number, 0.5);
    decimal.valueSchema = QJsonObject{
        {QStringLiteral("type"), QStringLiteral("number")},
        {QStringLiteral("minimum"), 0.25},
        {QStringLiteral("maximum"), 20.5}
    };
    UserConfigurationService service(path, {decimal});
    QVERIFY(service.reload().loaded);
    const auto initial = service.lookup(QStringLiteral("global"), decimal.id);
    QVERIFY(initial.ok());
    QCOMPARE(initial.value.type(), QVariant::Double);
    QCOMPARE(initial.value.toDouble(), 0.5);

    QCOMPARE(service.validate(QStringLiteral("global"), service.revision(),
        {{decimal.id, 20.25, false}}).size(), 0);
    const auto belowMinimum = service.validate(
        QStringLiteral("global"), service.revision(),
        {{decimal.id, 0.2, false}});
    QCOMPARE(belowMinimum.size(), 1);
    QCOMPARE(belowMinimum.first().code, QStringLiteral("out_of_range"));
    const auto textValue = service.validate(
        QStringLiteral("global"), service.revision(),
        {{decimal.id, QStringLiteral("0.5"), false}});
    QCOMPARE(textValue.size(), 1);
    QCOMPARE(textValue.first().code, QStringLiteral("invalid_type"));

    const auto committed = service.commit(
        QStringLiteral("global"), service.revision(),
        {{decimal.id, 20.25, false}});
    QVERIFY2(committed.committed, qPrintable(committed.error));
    UserConfigurationService restarted(path, {decimal});
    QVERIFY(restarted.reload().loaded);
    QCOMPARE(restarted.lookup(QStringLiteral("global"), decimal.id)
        .value.toDouble(), 20.25);
}

void EngineUserConfigurationServiceTest::commitsNestedValuesAndRestartsFromDisk() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    ConfigurationCommitResult result = service.commit(
            QStringLiteral("global"), service.revision(),
            {{QStringLiteral("combat.retreat_health"), 55, false}});
    QVERIFY2(result.committed, qPrintable(result.error));
    result = service.commit(
            QStringLiteral("character:Luxur"), service.revision(),
            {{QStringLiteral("character.title"), QStringLiteral("Hunter"), false}});
    QVERIFY2(result.committed, qPrintable(result.error));

    UserConfigurationService restarted(path, schema());
    QVERIFY(restarted.reload().loaded);
    QString error;
    const auto global = restarted.snapshot(QStringLiteral("global"), &error);
    QCOMPARE(global.values.value(QStringLiteral("combat.retreat_health"))
             .effectiveValue.toInt(), 55);
    const auto luxur = restarted.snapshot(QStringLiteral("character:Luxur"), &error);
    QCOMPARE(luxur.values.value(QStringLiteral("character.title"))
             .effectiveValue.toString(), QStringLiteral("Hunter"));
}

void EngineUserConfigurationServiceTest::removingCharacterOverrideRestoresInheritedValue() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    const auto result = service.commit(
            QStringLiteral("character:Luxur"), service.revision(),
            {{QStringLiteral("combat.auto_loot"), QVariant(), true}});
    QVERIFY2(result.committed, qPrintable(result.error));
    QString error;
    const auto luxur = service.snapshot(QStringLiteral("character:Luxur"), &error);
    QCOMPARE(luxur.values.value(QStringLiteral("combat.auto_loot"))
             .effectiveValue.toBool(), true);
    QVERIFY(!luxur.values.value(QStringLiteral("combat.auto_loot"))
            .hasLocalOverride);

    const auto parsed = UserYamlAdapter::parse(readFile(path), path);
    QVERIFY(parsed.ok);
    const QJsonObject luxurRoot = parsed.document.value(QStringLiteral("characters"))
            .toObject().value(QStringLiteral("Luxur")).toObject();
    QVERIFY(!luxurRoot.value(QStringLiteral("combat")).toObject()
            .contains(QStringLiteral("auto_loot")));
}

void EngineUserConfigurationServiceTest::staleRevisionConflictsWithoutWriting() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);
    const QByteArray before = readFile(path);

    const auto result = service.commit(
            QStringLiteral("global"), service.revision() + 1,
            {{QStringLiteral("combat.auto_loot"), false, false}});
    QVERIFY(!result.committed);
    QVERIFY(result.conflict);
    QCOMPARE(readFile(path), before);
}

void EngineUserConfigurationServiceTest::externalWindowChangeRebasesAndMergesBothSaves() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService first(path, schema());
    UserConfigurationService second(path, schema());
    QVERIFY(first.reload().loaded);
    QVERIFY(second.reload().loaded);

    const auto firstSave = first.commit(
        QStringLiteral("global"), first.revision(),
        {{QStringLiteral("combat.retreat_health"), 55, false}});
    QVERIFY(firstSave.committed);

    // The second window's save no longer demands a manual reload: the
    // commit rebases onto the first window's on-disk save and keeps both.
    const auto staleExternalSave = second.commit(
        QStringLiteral("global"), second.revision(),
        {{QStringLiteral("combat.auto_loot"), false, false}});
    QVERIFY2(staleExternalSave.committed,
             qPrintable(staleExternalSave.error));
    QVERIFY(!staleExternalSave.conflict);

    UserConfigurationService verify(path, schema());
    QVERIFY(verify.reload().loaded);
    QCOMPARE(verify.lookup(QStringLiteral("global"),
        QStringLiteral("combat.retreat_health")).value.toInt(), 55);
    QCOMPARE(verify.lookup(QStringLiteral("global"),
        QStringLiteral("combat.auto_loot")).value.toBool(), false);
}

void EngineUserConfigurationServiceTest::preservesUnregisteredDocumentBranches() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "global:\n"
            "  combat: {retreat_health: 40}\n"
            "  future: {setting: retained}\n"
            "presets:\n"
            "  careful: {note: keep-me}\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    const auto result = service.commit(
            QStringLiteral("global"), service.revision(),
            {{QStringLiteral("combat.retreat_health"), 50, false}});
    QVERIFY(result.committed);
    const auto parsed = UserYamlAdapter::parse(readFile(path), path);
    QVERIFY(parsed.ok);
    QCOMPARE(parsed.document.value(QStringLiteral("presets")).toObject()
             .value(QStringLiteral("careful")).toObject()
             .value(QStringLiteral("note")).toString(), QStringLiteral("keep-me"));
    QCOMPARE(parsed.document.value(QStringLiteral("global")).toObject()
             .value(QStringLiteral("future")).toObject()
             .value(QStringLiteral("setting")).toString(), QStringLiteral("retained"));
}

void EngineUserConfigurationServiceTest::readsUnregisteredNestedValuesWithCharacterOverlay() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "global:\n"
            "  new_script:\n"
            "    enabled: true\n"
            "    options: [safe, fast]\n"
            "characters:\n"
            "  Luxur:\n"
            "    new_script:\n"
            "      enabled: false\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    const auto local = service.lookup(
            QStringLiteral("character:Luxur"),
            QStringLiteral("new_script.enabled"));
    QVERIFY(local.ok());
    QCOMPARE(local.value, QVariant(false));
    QVERIFY(local.hasLocalOverride);

    const auto inherited = service.lookup(
            QStringLiteral("character:Luxur"),
            QStringLiteral("new_script.options"));
    QVERIFY(inherited.ok());
    QCOMPARE(inherited.value.toList().size(), 2);
    QCOMPARE(inherited.value.toList().at(0).toString(), QStringLiteral("safe"));
    QVERIFY(!inherited.hasLocalOverride);

    const auto branch = service.lookup(
            QStringLiteral("character:Luxur"), QStringLiteral("new_script"));
    QVERIFY(branch.ok());
    // Mapping branches merge recursively so a local flag does not erase
    // unrelated global defaults for the same script.
    QCOMPARE(branch.value.toMap().value(QStringLiteral("enabled")),
             QVariant(false));
    QCOMPARE(branch.value.toMap().value(QStringLiteral("options"))
             .toList().size(), 2);

    QCOMPARE(service.lookup(QStringLiteral("character:Luxur"),
                            QStringLiteral("new_script.missing")).error,
             ConfigurationReadError::UnknownField);
}

void EngineUserConfigurationServiceTest::registeredMappingFieldReplacesGlobalMappingLikeLich() {
    // Live 2026-09-01: Brachius's Lich profile set `charged_maneuvers: {}`
    // (none). The port merged that empty mapping with the global default
    // list, so the Bow entry came back and the trainer switched his dual
    // load off every hunt. Lich merges profile files at the top level
    // (setup_files.rb): a character's mapping REPLACES the base one.
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString scripts = temporary.filePath(QStringLiteral("scripts"));
    QVERIFY(QDir().mkpath(QDir(scripts).filePath(QStringLiteral("activities"))));
    writeFile(QDir(scripts).filePath(QStringLiteral("combat-trainer.manifest.yaml")),
        QByteArray(
            "manifest_version: 1\n"
            "script: {id: combat-trainer, label: Combat Trainer, section_order: 100}\n"
            "fields:\n"
            "  - id: charged_maneuvers\n"
            "    label: Charged maneuvers\n"
            "    type: map\n"
            "    scope: both\n"
            "    values: {type: any}\n"));
    QString error;
    const auto fields = userConfigurationSchema(QString(), scripts, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const QString configuration = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(configuration, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  charged_maneuvers:\n"
        "    Bow: powershot\n"
        "    Brawling: palmstrike\n"
        "characters:\n"
        "  Brachius:\n"
        "    charged_maneuvers: {}\n"
        "  Dehaka:\n"
        "    charged_maneuvers:\n"
        "      Brawling: palmstrike\n"
        "  Tirax: {}\n"));
    UserConfigurationService service(configuration, fields);
    const auto loaded = service.reload();
    QVERIFY2(loaded.loaded, qPrintable(loaded.error));

    // Empty character mapping = none; nothing leaks in from global.
    const auto brachius = service.lookup(
        QStringLiteral("character:Brachius"), QStringLiteral("charged_maneuvers"));
    QVERIFY2(brachius.ok(), qPrintable(brachius.diagnostic));
    QVERIFY(brachius.hasLocalOverride);
    QVERIFY(brachius.value.toMap().isEmpty());

    // Partial character mapping = exactly that mapping (Bow is gone).
    const auto dehaka = service.lookup(
        QStringLiteral("character:Dehaka"), QStringLiteral("charged_maneuvers"));
    QVERIFY2(dehaka.ok(), qPrintable(dehaka.diagnostic));
    QCOMPARE(dehaka.value.toMap().size(), 1);
    QVERIFY(!dehaka.value.toMap().contains(QStringLiteral("Bow")));

    // No character mapping = the global one, unchanged.
    const auto tirax = service.lookup(
        QStringLiteral("character:Tirax"), QStringLiteral("charged_maneuvers"));
    QVERIFY2(tirax.ok(), qPrintable(tirax.diagnostic));
    QVERIFY(!tirax.hasLocalOverride);
    QCOMPARE(tirax.value.toMap().size(), 2);

    // The Studio sees the same values the scripts get.
    const ConfigurationScopeSnapshot snapshot = service.snapshot(
        QStringLiteral("character:Brachius"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto studioValue = snapshot.values.value(QStringLiteral("charged_maneuvers"));
    QVERIFY(studioValue.hasLocalOverride);
    QVERIFY(studioValue.effectiveValue.toMap().isEmpty());
    QCOMPARE(studioValue.sourceLabel, QStringLiteral("Brachius"));
}

void EngineUserConfigurationServiceTest::keepsUnregisteredObjectsAsNamedStructuredFields() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "characters:\n"
            "  Brachius:\n"
            "    new_buff_data:\n"
            "      Claws of the Cougar:\n"
            "        mana: 20\n"
            "        cambrinth: [20, 20, 20, 20]\n"));
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    QString error;
    const ConfigurationScopeSnapshot snapshot = service.snapshot(
        QStringLiteral("character:Brachius"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto root = std::find_if(
        snapshot.fields.constBegin(), snapshot.fields.constEnd(),
        [](const ConfigurationFieldSchema& candidate) {
            return candidate.id == QStringLiteral("new_buff_data");
        });
    QVERIFY(root != snapshot.fields.constEnd());
    QCOMPARE(root->type, ConfigurationFieldType::Structured);
    QCOMPARE(root->label, QStringLiteral("New buff data"));
    QVERIFY(std::none_of(
        snapshot.fields.constBegin(), snapshot.fields.constEnd(),
        [](const ConfigurationFieldSchema& candidate) {
            return candidate.id.startsWith(QStringLiteral("new_buff_data."));
        }));
    const QVariantMap spells = snapshot.values.value(
        QStringLiteral("new_buff_data")).effectiveValue.toMap();
    QCOMPARE(spells.value(QStringLiteral("Claws of the Cougar"))
             .toMap().value(QStringLiteral("mana")).toInt(), 20);
}

void EngineUserConfigurationServiceTest::presentsPreservedLegacyFieldsWithoutInventingCombatOwnership() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
            "schema_version: 1\n"
            "characters:\n"
            "  Brachius:\n"
            "    mystery_setting: retained\n"
            "    mystery_ratio: 0.5\n"
            "    activities:\n"
            "      legacy_pouch: backpack\n"
            "    magic:\n"
            "      cambrinth: belt buckle\n"
            "      cambrinth_cap: 100\n"
            "    hometown: Shard\n"
            "    osrel_mana_threshold: 40\n"
            "    weapon_training: {Bow: shortbow}\n"));
    QList<ConfigurationFieldSchema> testSchema = schema();
    testSchema.append(field(QStringLiteral("activities.known"),
                            ConfigurationFieldType::Text, QString()));
    UserConfigurationService service(path, testSchema);
    QVERIFY(service.reload().loaded);

    QString error;
    const ConfigurationScopeSnapshot snapshot = service.snapshot(
        QStringLiteral("character:Brachius"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto find = [&snapshot](const QString& id) {
        return std::find_if(snapshot.fields.constBegin(), snapshot.fields.constEnd(),
            [&id](const ConfigurationFieldSchema& candidate) {
                return candidate.id == id;
            });
    };

    const auto mystery = find(QStringLiteral("mystery_setting"));
    QVERIFY(mystery != snapshot.fields.constEnd());
    QCOMPARE(mystery->sectionLabel, QStringLiteral("Character"));
    QCOMPARE(mystery->label, QStringLiteral("Mystery setting"));
    QVERIFY(mystery->helpText.contains(QStringLiteral("Legacy YAML setting")));

    const auto ratio = find(QStringLiteral("mystery_ratio"));
    QVERIFY(ratio != snapshot.fields.constEnd());
    QCOMPARE(ratio->type, ConfigurationFieldType::Number);
    QCOMPARE(ratio->valueSchema.value(QStringLiteral("type")).toString(),
             QStringLiteral("number"));
    QCOMPARE(snapshot.values.value(QStringLiteral("mystery_ratio"))
             .effectiveValue.toDouble(), 0.5);

    const auto pouch = find(QStringLiteral("activities.legacy_pouch"));
    QVERIFY(pouch != snapshot.fields.constEnd());
    QCOMPARE(pouch->label, QStringLiteral("Legacy pouch"));
    QVERIFY(!pouch->label.contains(QStringLiteral("Activities")));
    QVERIFY(!pouch->helpText.isEmpty());

    QVERIFY(find(QStringLiteral("hometown")) == snapshot.fields.constEnd());
    QVERIFY(find(QStringLiteral("magic")) == snapshot.fields.constEnd());
    QCOMPARE(find(QStringLiteral("osrel_mana_threshold"))->sectionLabel,
             QStringLiteral("Buffs"));
    QCOMPARE(find(QStringLiteral("osrel_mana_threshold"))->applicableGuilds,
             QStringList{QStringLiteral("Cleric")});
    const auto weapons = find(QStringLiteral("weapon_training"));
    QCOMPARE(weapons->sectionLabel, QStringLiteral("Combat"));
    QCOMPARE(weapons->fieldOrder, 10);
}

void EngineUserConfigurationServiceTest::preservedCombatDefaultsRemainInheritedAndCarryGuildMetadata() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray(
        "schema_version: 1\n"
        "global:\n"
        "  cycle_armors_time: 125\n"
        "  aura_frequency: 60\n"
        "  paladin_use_badge: true\n"
        "  battle_cry_cooldown: 90\n"
        "  warhorn: warhorn\n"
        "  egg: egg\n"
        "  summoned_weapons: []\n"
        "  last_rites: false\n"
        "characters:\n"
        "  Jang:\n"
        "    character: {guild: Trader}\n"));
    UserConfigurationService service(path, builtInUserConfigurationSchema());
    QVERIFY(service.reload().loaded);

    const ConfigurationLookupResult value = service.lookup(
        QStringLiteral("character:Jang"), QStringLiteral("cycle_armors_time"));
    QVERIFY(value.ok());
    QCOMPARE(value.value.toInt(), 125);
    QVERIFY(!value.hasLocalOverride);
    QVERIFY(!readFile(path).contains("    cycle_armors_time:"));

    QString error;
    const ConfigurationScopeSnapshot snapshot = service.snapshot(
        QStringLiteral("character:Jang"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto find = [&snapshot](const QString& id) {
        return std::find_if(snapshot.fields.constBegin(), snapshot.fields.constEnd(),
            [&id](const ConfigurationFieldSchema& field) { return field.id == id; });
    };
    const auto cycle = find(QStringLiteral("cycle_armors_time"));
    QVERIFY(cycle != snapshot.fields.constEnd());
    QCOMPARE(cycle->sectionLabel, QStringLiteral("Combat"));
    QCOMPARE(cycle->scope, ConfigurationFieldScope::GlobalAndCharacter);
    QVERIFY(!snapshot.values.value(cycle->id).hasLocalOverride);
    QCOMPARE(snapshot.values.value(cycle->id).inheritedValue.toInt(), 125);

    const auto trader = find(QStringLiteral("aura_frequency"));
    QVERIFY(trader != snapshot.fields.constEnd());
    QCOMPARE(trader->applicableGuilds, QStringList{QStringLiteral("Trader")});
    const auto paladin = find(QStringLiteral("paladin_use_badge"));
    QVERIFY(paladin != snapshot.fields.constEnd());
    QCOMPARE(paladin->applicableGuilds, QStringList{QStringLiteral("Paladin")});
    const auto cries = find(QStringLiteral("battle_cry_cooldown"));
    QVERIFY(cries != snapshot.fields.constEnd());
    QCOMPARE(cries->applicableGuilds,
             (QStringList{QStringLiteral("Barbarian"), QStringLiteral("Bard")}));
    QCOMPARE(find(QStringLiteral("warhorn"))->applicableGuilds,
             QStringList{QStringLiteral("Barbarian")});
    QVERIFY(find(QStringLiteral("egg"))->applicableGuilds.isEmpty());
    QVERIFY(find(QStringLiteral("summoned_weapons"))->applicableGuilds.isEmpty());
    QCOMPARE(find(QStringLiteral("last_rites"))->applicableGuilds,
             QStringList{QStringLiteral("Cleric")});
}

void EngineUserConfigurationServiceTest::malformedHandEditReturnsSafeLocation() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, QByteArray("schema_version: 1\n global: broken\n"));
    UserConfigurationService service(path, schema());

    const ConfigurationReloadResult result = service.reload();
    QVERIFY(!result.loaded);
    QVERIFY(result.error.contains(QStringLiteral("engine.yaml")));
    QVERIFY(result.line > 0);
    QVERIFY(result.column > 0);
    QVERIFY(!service.hasActiveDocument());
}

void EngineUserConfigurationServiceTest::invalidSchemaDefinitionsFailClosed() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    auto duplicate = schema();
    duplicate.append(duplicate.first());
    UserConfigurationService service(path, duplicate);

    const ConfigurationReloadResult result = service.reload();
    QVERIFY(!result.loaded);
    QVERIFY(result.error.contains(QStringLiteral("Duplicate"), Qt::CaseInsensitive));
    QVERIFY(!service.hasActiveDocument());

    auto overlapping = schema();
    overlapping.append(field(
            QStringLiteral("combat"), ConfigurationFieldType::Boolean, true));
    UserConfigurationService overlappingService(path, overlapping);
    const ConfigurationReloadResult overlappingResult =
            overlappingService.reload();
    QVERIFY(!overlappingResult.loaded);
    QVERIFY(overlappingResult.error.contains(
            QStringLiteral("overlap"), Qt::CaseInsensitive));
    QVERIFY(!overlappingService.hasActiveDocument());
}

void EngineUserConfigurationServiceTest::repeatedCharacterSnapshotsRetainNoScopeRegistry() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    for (int index = 0; index < 64; ++index) {
        QString error;
        const auto snapshot = service.snapshot(
                QStringLiteral("character:Character%1").arg(index), &error);
        QVERIFY(error.isEmpty());
        QCOMPARE(snapshot.fields.size(), 4);
    }
    QCOMPARE(service.retainedScopeCount(), 0);
    QVERIFY(sizeof(UserConfigurationService) <= 512);
}

void EngineUserConfigurationServiceTest::repeatedDirectLookupsRetainNoScopeRegistry() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("engine.yaml"));
    writeFile(path, validYaml());
    UserConfigurationService service(path, schema());
    QVERIFY(service.reload().loaded);

    for (int character = 0; character < 64; ++character) {
        const QString scope = QStringLiteral("character:Character%1")
                .arg(character);
        for (int read = 0; read < 100; ++read) {
            const ConfigurationLookupResult result = service.lookup(
                    scope, QStringLiteral("combat.retreat_health"));
            QVERIFY(result.ok());
            QCOMPARE(result.value.toInt(), 42);
        }
    }
    QCOMPARE(service.retainedScopeCount(), 0);
}

QTEST_APPLESS_MAIN(EngineUserConfigurationServiceTest)

#include "tst_engine_user_configuration_service.moc"
