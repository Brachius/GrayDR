#include <QtTest>

#include <QFile>
#include <QMap>
#include <QTemporaryDir>

#include "mastertrainconfiguration.h"

using namespace GrayEngine;

class EngineMasterTrainTest : public QObject {
    Q_OBJECT

private slots:
    void compactRowsRoundTrip();
    void detailedRowsPreserveOrderAndHooks();
    void rejectsLegacyAndMalformedNames();
    void rejectsOversizedPlan();
    void catalogListsEveryRunnableActivity();
    void catalogDiscoversActivityFilesAtRuntime();
    void activityManifestAddsOptionsWithoutCatalogCode();
    void packagedActivitiesAndOptionsAreDiscoveredWithoutCatalogCode();
    void arbitraryOptionsSurviveRoundTrip();
};

void EngineMasterTrainTest::activityManifestAddsOptionsWithoutCatalogCode() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile script(directory.filePath(QStringLiteral("combat-trainer.lua")));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.close();
    QFile manifest(directory.filePath(
        QStringLiteral("combat-trainer.manifest.yaml")));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    const QByteArray yaml(
        "manifest_version: 1\n"
        "script: {id: combat-trainer, label: Combat Trainer}\n"
        "activity:\n"
        "  label: Combat Trainer\n"
        "  description: Train combat from a script-owned manifest.\n"
        "  argument_choices: [safe, aggressive]\n"
        "master_train:\n"
        "  options:\n"
        "    type: object\n"
        "    properties:\n"
        "      hunting:\n"
        "        type: object\n"
        "        properties:\n"
        "          zones: {type: array, items: {type: string}}\n"
        "      gear_sets:\n"
        "        type: map\n"
        "        values: {type: array, items: {type: string}}\n");
    QCOMPARE(manifest.write(yaml), qint64(yaml.size()));
    manifest.close();

    QString error;
    const auto catalog = masterTrainActivityCatalog(
        directory.path(), QString(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    int found = 0;
    for (const auto &definition : catalog) {
        if (definition.activity != QStringLiteral("combat-trainer")) continue;
        ++found;
        QCOMPARE(definition.label, QStringLiteral("Combat Trainer"));
        QCOMPARE(definition.argumentChoices,
                 QStringList({QStringLiteral("safe"),
                              QStringLiteral("aggressive")}));
        QCOMPARE(definition.optionsSchema.value(
                     QStringLiteral("type")).toString(),
                 QStringLiteral("object"));
        QVERIFY(definition.optionsSchema.value(
                    QStringLiteral("properties")).toObject()
                .contains(QStringLiteral("gear_sets")));
    }
    QCOMPARE(found, 1);
}

void EngineMasterTrainTest::packagedActivitiesAndOptionsAreDiscoveredWithoutCatalogCode() {
    const QString directory = QFINDTESTDATA(
        "../deploy/common/scripts/activities");
    QVERIFY2(!directory.isEmpty(), "packaged activity directory is missing");
    QString error;
    const auto catalog = masterTrainActivityCatalog(directory, QString(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    QMap<QString, MasterTrainActivityDefinition> definitions;
    for (const auto &definition : catalog) {
        QVERIFY2(!definitions.contains(definition.activity),
                 qPrintable(QStringLiteral("duplicate activity %1")
                                .arg(definition.activity)));
        definitions.insert(definition.activity, definition);
    }
    for (const QString &name : {
             QStringLiteral("hospital-heal"), QStringLiteral("medic-plant"),
             QStringLiteral("tendme"), QStringLiteral("utility-train"),
             QStringLiteral("ward-train"), QStringLiteral("theurgy")}) {
        QVERIFY2(definitions.contains(name), qPrintable(name));
    }
    QVERIFY(!definitions.contains(QStringLiteral("combat-trainer")));
    QVERIFY(!definitions.contains(QStringLiteral("hunting-buddy")));
    QVERIFY(definitions.contains(QStringLiteral("workorders")));

    const auto workorders = definitions.value(QStringLiteral("workorders"));
    QCOMPARE(workorders.argumentChoices,
             (QStringList{QStringLiteral("blacksmithing"),
                          QStringLiteral("armorsmithing"),
                          QStringLiteral("weaponsmithing"),
                          QStringLiteral("tailoring"),
                          QStringLiteral("shaping"),
                          QStringLiteral("carving"),
                          QStringLiteral("tinkering"),
                          QStringLiteral("remedies"),
                          QStringLiteral("artificing"),
                          QStringLiteral("repair"),
                          QStringLiteral("turnin"), QStringLiteral("continue")}));

    const QJsonObject athletics = definitions.value(
        QStringLiteral("athletics")).optionsSchema.value(
            QStringLiteral("properties")).toObject();
    QCOMPARE(athletics.value(QStringLiteral("sacrifice")).toObject()
                 .value(QStringLiteral("type")).toString(),
             QStringLiteral("boolean"));
    const auto performance = definitions.value(QStringLiteral("performance"));
    QCOMPARE(performance.argumentExample, QStringLiteral("31"));
    QCOMPARE(performance.argumentChoices.size(), 36);
    QVERIFY(performance.argumentChoices.contains(QStringLiteral("noclean")));
    QVERIFY(performance.argumentChoices.contains(QStringLiteral("checksong")));
    QVERIFY(performance.optionsSchema.value(QStringLiteral("properties"))
                .toObject().contains(QStringLiteral("sacrifice")));
    const QJsonObject utility = definitions.value(
        QStringLiteral("utility-train")).optionsSchema.value(
            QStringLiteral("properties")).toObject();
    QVERIFY(utility.contains(QStringLiteral("sacrifice_arcana")));
    QVERIFY(utility.contains(QStringLiteral("require_gear_set")));
    QCOMPARE(utility.value(QStringLiteral("sacrifice_arcana")).toObject()
                 .value(QStringLiteral("label")).toString(),
             QStringLiteral("Sacrifice Arcana after training"));
}

void EngineMasterTrainTest::compactRowsRoundTrip() {
    MasterTrainConfiguration configuration;
    configuration.loop = true;
    configuration.resume = true;
    MasterTrainActivity dropoff;
    dropoff.activity = QStringLiteral("repair-dropoff");
    configuration.plan.append(dropoff);
    MasterTrainActivity pickup;
    pickup.activity = QStringLiteral("repair-pickup");
    configuration.plan.append(pickup);

    const QJsonObject json = masterTrainConfigurationToJson(configuration);
    QVERIFY(json.value(QStringLiteral("loop")).toBool());
    QVERIFY(!json.contains(QStringLiteral("resume")));
    const QJsonArray plan = json.value(QStringLiteral("plan")).toArray();
    QVERIFY(plan.at(0).isString());
    QCOMPARE(plan.at(0).toString(), QStringLiteral("repair-dropoff"));

    const MasterTrainConfigurationParseResult parsed =
        parseMasterTrainConfiguration(json);
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QVERIFY(parsed.configuration == configuration);
}

void EngineMasterTrainTest::detailedRowsPreserveOrderAndHooks() {
    MasterTrainActivity row;
    row.activity = QStringLiteral("athletics");
    row.arguments = QStringLiteral("climb practice");
    row.room = QStringLiteral("2014100");
    row.before << MasterTrainInvocation{QStringLiteral("sell-loot"),
                                        QStringLiteral("vault")}
               << MasterTrainInvocation{QStringLiteral("burgle"), QString()}
               << MasterTrainInvocation{QStringLiteral("pouch-appraisal"),
                                        QString()};
    row.after << MasterTrainInvocation{QStringLiteral("repair-pickup"),
                                       QStringLiteral("tickets")};
    MasterTrainConfiguration configuration;
    configuration.plan.append(row);

    const MasterTrainConfigurationParseResult parsed =
        parseMasterTrainConfiguration(
            masterTrainConfigurationToJson(configuration));
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QVERIFY(parsed.configuration == configuration);
    QCOMPARE(parsed.configuration.plan.first().before.first().activity,
             QStringLiteral("sell-loot"));
    QCOMPARE(parsed.configuration.plan.first().before.first().arguments,
             QStringLiteral("vault"));

    // Old string hooks remain valid and become invocations with blank args.
    QJsonObject legacyRow;
    legacyRow.insert(QStringLiteral("activity"), QStringLiteral("athletics"));
    legacyRow.insert(QStringLiteral("before"),
                     QJsonArray{QStringLiteral("sell-loot")});
    QJsonObject legacy;
    legacy.insert(QStringLiteral("plan"), QJsonArray{legacyRow});
    const auto legacyParsed = parseMasterTrainConfiguration(legacy);
    QVERIFY2(legacyParsed.ok, qPrintable(legacyParsed.error));
    QCOMPARE(legacyParsed.configuration.plan.first().before.first().activity,
             QStringLiteral("sell-loot"));
    QVERIFY(legacyParsed.configuration.plan.first().before.first().arguments.isEmpty());
}

void EngineMasterTrainTest::arbitraryOptionsSurviveRoundTrip() {
    QJsonObject hook;
    hook.insert(QStringLiteral("activity"), QStringLiteral("buffs"));
    hook.insert(QStringLiteral("args"), QStringLiteral("default force"));
    hook.insert(QStringLiteral("retry_count"), 3);
    hook.insert(QStringLiteral("flags"),
                QJsonArray{QStringLiteral("quiet"), QStringLiteral("strict")});

    QJsonObject row;
    row.insert(QStringLiteral("activity"), QStringLiteral("new-activity"));
    row.insert(QStringLiteral("enabled"), true);
    row.insert(QStringLiteral("thresholds"), QJsonObject{
        {QStringLiteral("low"), 4}, {QStringLiteral("high"), 17}});
    row.insert(QStringLiteral("before"), QJsonArray{hook});

    QJsonObject source;
    source.insert(QStringLiteral("continue_on_error"), true);
    source.insert(QStringLiteral("plan"), QJsonArray{row});

    const auto parsed = parseMasterTrainConfiguration(source);
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QCOMPARE(parsed.configuration.extra.value(
                     QStringLiteral("continue_on_error")).toBool(), true);
    QCOMPARE(parsed.configuration.plan.first().extra.value(
                     QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(parsed.configuration.plan.first().before.first().extra.value(
                     QStringLiteral("retry_count")).toInt(), 3);

    const QJsonObject emitted = masterTrainConfigurationToJson(
            parsed.configuration);
    QCOMPARE(emitted, source);
}

void EngineMasterTrainTest::catalogListsEveryRunnableActivity() {
    const auto catalog = masterTrainActivityCatalog();
    QStringList names;
    for (const auto& definition : catalog) {
        QVERIFY(!definition.description.isEmpty());
        names.append(definition.activity);
    }
    names.sort();
    QCOMPARE(names, QStringList({QStringLiteral("athletics"),
        QStringLiteral("buffs"), QStringLiteral("burgle"),
        QStringLiteral("performance"), QStringLiteral("pick"),
        QStringLiteral("pouch-appraisal"),
        QStringLiteral("repair-dropoff"),
        QStringLiteral("repair-pickup"), QStringLiteral("sell-loot"),
        QStringLiteral("trader-perc")}));

    auto find = [&catalog](const QString &name) {
        for (const auto &definition : catalog)
            if (definition.activity == name) return definition;
        return MasterTrainActivityDefinition{};
    };
    const auto pick = find(QStringLiteral("pick"));
    QVERIFY(pick.argumentChoices.contains(QStringLiteral("blind")));
    QCOMPARE(pick.customArgumentPrefix, QStringLiteral("source="));
    const auto buffs = find(QStringLiteral("buffs"));
    QVERIFY(!buffs.customArgumentPrompt.isEmpty());
}

void EngineMasterTrainTest::catalogDiscoversActivityFilesAtRuntime() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile discovered(directory.filePath(QStringLiteral("brand-new.lua")));
    QVERIFY(discovered.open(QIODevice::WriteOnly));
    discovered.close();
    QFile ignored(directory.filePath(QStringLiteral("Not Canonical.lua")));
    QVERIFY(ignored.open(QIODevice::WriteOnly));
    ignored.close();
    QFile dataModule(directory.filePath(QStringLiteral("brand-new-data.lua")));
    QVERIFY(dataModule.open(QIODevice::WriteOnly));
    dataModule.close();

    const QString metadataPath = directory.filePath(
            QStringLiteral("configuration-studio.yaml"));
    QFile metadata(metadataPath);
    QVERIFY(metadata.open(QIODevice::WriteOnly));
    const QByteArray metadataYaml(
            "schema_version: 1\n"
            "fields: []\n"
            "activities:\n"
            "  - id: brand-new\n"
            "    label: Brand new trainer\n"
            "    description: Trains the new thing.\n"
            "    argument_help: Choose a mode.\n"
            "    argument_choices: [safe, fast]\n"
            "    custom_argument_prompt: Named profile\n");
    QCOMPARE(metadata.write(metadataYaml), qint64(metadataYaml.size()));
    metadata.close();

    QString error;
    const auto catalog = masterTrainActivityCatalog(
            directory.path(), metadataPath, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    int found = 0;
    for (const auto &definition : catalog) {
        if (definition.activity != QStringLiteral("brand-new")) continue;
        ++found;
        QCOMPARE(definition.label, QStringLiteral("Brand new trainer"));
        QCOMPARE(definition.description, QStringLiteral("Trains the new thing."));
        QCOMPARE(definition.argumentChoices,
                 QStringList({QStringLiteral("safe"), QStringLiteral("fast")}));
        QCOMPARE(definition.customArgumentPrompt,
                 QStringLiteral("Named profile"));
    }
    QCOMPARE(found, 1);
}

void EngineMasterTrainTest::rejectsLegacyAndMalformedNames() {
    QJsonObject json;
    QJsonArray plan;
    plan.append(QStringLiteral("appraise_pouches"));
    json.insert(QStringLiteral("plan"), plan);
    const MasterTrainConfigurationParseResult parsed =
        parseMasterTrainConfiguration(json);
    QVERIFY(!parsed.ok);
    QVERIFY(parsed.error.contains(QStringLiteral("hyphens")));
}

void EngineMasterTrainTest::rejectsOversizedPlan() {
    QJsonObject json;
    QJsonArray plan;
    for (int index = 0; index < 257; ++index)
        plan.append(QStringLiteral("repair-dropoff"));
    json.insert(QStringLiteral("plan"), plan);
    const MasterTrainConfigurationParseResult parsed =
        parseMasterTrainConfiguration(json);
    QVERIFY(!parsed.ok);
    QVERIFY(parsed.error.contains(QStringLiteral("too large")));
}

QTEST_APPLESS_MAIN(EngineMasterTrainTest)
#include "tst_engine_master_train.moc"
