#include "mastertrainconfiguration.h"
#include "useryamladapter.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

namespace GrayEngine {

namespace {

constexpr int kMaximumPlanEntries = 256;
constexpr int kMaximumHooks = 32;
constexpr int kMaximumTextBytes = 512;

bool validOptionSchema(const QJsonObject &schema, const QString &path,
                       QString *error) {
    QString type = schema.value(QStringLiteral("type"))
            .toString().trimmed().toLower();
    if (type == QStringLiteral("list")) type = QStringLiteral("array");
    if (type == QStringLiteral("text")) type = QStringLiteral("string");
    if (type == QStringLiteral("choice")) type = QStringLiteral("enum");
    const QStringList supported = {
        QStringLiteral("boolean"), QStringLiteral("integer"),
        QStringLiteral("number"), QStringLiteral("string"),
        QStringLiteral("enum"), QStringLiteral("object"),
        QStringLiteral("array"), QStringLiteral("map"),
        QStringLiteral("any")};
    if (!supported.contains(type)) {
        if (error) *error = QStringLiteral("%1 has unsupported type '%2'")
                .arg(path, type);
        return false;
    }
    if (type == QStringLiteral("enum")
            && (!schema.value(QStringLiteral("choices")).isArray()
                || schema.value(QStringLiteral("choices")).toArray().isEmpty())) {
        if (error) *error = QStringLiteral("%1 needs choices").arg(path);
        return false;
    }
    if (type == QStringLiteral("object")) {
        const QJsonValue properties = schema.value(QStringLiteral("properties"));
        if (!properties.isObject()) {
            if (error) *error = QStringLiteral("%1.properties must be a mapping")
                    .arg(path);
            return false;
        }
        const QJsonObject object = properties.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            if (!it.value().isObject()
                    || !validOptionSchema(it.value().toObject(),
                        path + QLatin1Char('.') + it.key(), error))
                return false;
        }
    } else if (type == QStringLiteral("array")) {
        const QJsonValue items = schema.value(QStringLiteral("items"));
        if (!items.isObject()) {
            if (error) *error = QStringLiteral("%1.items must be a mapping")
                    .arg(path);
            return false;
        }
        return validOptionSchema(items.toObject(), path + QStringLiteral("[]"),
                                 error);
    } else if (type == QStringLiteral("map")) {
        QJsonValue values = schema.value(QStringLiteral("values"));
        if (values.isUndefined()) values = schema.value(
                QStringLiteral("additional_properties"));
        if (!values.isObject()) {
            if (error) *error = QStringLiteral("%1.values must be a mapping")
                    .arg(path);
            return false;
        }
        return validOptionSchema(values.toObject(), path + QStringLiteral(".*"),
                                 error);
    }
    return true;
}

bool readText(const QJsonObject &object, const char *key, QString *out,
              QString *error) {
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() || value.isNull()) {
        out->clear();
        return true;
    }
    if (!value.isString()) {
        *error = QStringLiteral("master-train '%1' must be text")
                     .arg(QLatin1String(key));
        return false;
    }
    const QString text = value.toString().trimmed();
    if (text.toUtf8().size() > kMaximumTextBytes) {
        *error = QStringLiteral("master-train '%1' is too long")
                     .arg(QLatin1String(key));
        return false;
    }
    *out = text;
    return true;
}

bool readInvocationList(const QJsonObject &object, const char *key,
                        QList<MasterTrainInvocation> *out, QString *error) {
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() || value.isNull()) return true;
    if (!value.isArray()) {
        *error = QStringLiteral("master-train '%1' must be a list")
                     .arg(QLatin1String(key));
        return false;
    }
    const QJsonArray values = value.toArray();
    if (values.size() > kMaximumHooks) {
        *error = QStringLiteral("master-train '%1' has too many activities")
                     .arg(QLatin1String(key));
        return false;
    }
    for (const QJsonValue &entry : values) {
        MasterTrainInvocation invocation;
        if (entry.isString()) {
            invocation.activity = entry.toString().trimmed();
        } else if (entry.isObject()) {
            const QJsonObject mapping = entry.toObject();
            invocation.extra = mapping;
            invocation.extra.remove(QStringLiteral("activity"));
            invocation.extra.remove(QStringLiteral("args"));
            if (!readText(mapping, "activity", &invocation.activity, error)
                    || !readText(mapping, "args", &invocation.arguments,
                                 error)) {
                return false;
            }
        } else {
            *error = QStringLiteral(
                "every master-train '%1' entry must be an activity or mapping")
                         .arg(QLatin1String(key));
            return false;
        }
        if (!isCanonicalActivityName(invocation.activity)) {
            *error = QStringLiteral(
                "every master-train '%1' entry needs a lowercase, hyphenated activity")
                         .arg(QLatin1String(key));
            return false;
        }
        out->append(invocation);
    }
    return true;
}

QJsonArray invocationListToJson(
        const QList<MasterTrainInvocation> &invocations) {
    QJsonArray result;
    for (const MasterTrainInvocation &invocation : invocations) {
        if (invocation.arguments.isEmpty() && invocation.extra.isEmpty()) {
            result.append(invocation.activity);
        } else {
            QJsonObject mapping = invocation.extra;
            mapping.insert(QStringLiteral("activity"), invocation.activity);
            if (invocation.arguments.isEmpty())
                mapping.remove(QStringLiteral("args"));
            else
                mapping.insert(QStringLiteral("args"), invocation.arguments);
            result.append(mapping);
        }
    }
    return result;
}

} // namespace

QList<MasterTrainActivityDefinition> masterTrainActivityCatalog(
        const QString &activitiesDirectory, const QString &metadataPath,
        QString *error) {
    if (error) error->clear();
    QList<MasterTrainActivityDefinition> catalog = {
        {QStringLiteral("athletics"), QStringLiteral("Athletics"),
         QStringLiteral("Train Athletics on the configured route."),
         QStringLiteral("Use max to train to mind lock, or name a route: wyvern, xalas, undergondola, or cliffs."),
         QStringLiteral("max"),
         {QStringLiteral("max"), QStringLiteral("wyvern"),
          QStringLiteral("xalas"), QStringLiteral("undergondola"),
          QStringLiteral("cliffs")}, QString(), QString()},
        {QStringLiteral("buffs"), QStringLiteral("Buffs"),
         QStringLiteral("Cast one configured buff set."),
         QStringLiteral("Choose list, force, or strict, and optionally name a configured buff set."),
         QStringLiteral("default force"),
         {QStringLiteral("list"), QStringLiteral("force"),
          QStringLiteral("strict")},
         QStringLiteral("Configured buff set name"), QString()},
        {QStringLiteral("burgle"), QStringLiteral("Burgle"),
         QStringLiteral("Run one configured Burgle caper."), QString(), QString(),
         {}, QString(), QString()},
        {QStringLiteral("pick"), QStringLiteral("Pick"),
         QStringLiteral("Open boxes using the configured picking setup."),
         QStringLiteral("Optional flags include refill, all, stand, debug, quick, normal, careful, blind, or source=container."),
         QStringLiteral("all"),
         {QStringLiteral("refill"), QStringLiteral("all"),
          QStringLiteral("stand"), QStringLiteral("debug"),
          QStringLiteral("quick"), QStringLiteral("normal"),
          QStringLiteral("careful"), QStringLiteral("blind")},
         QStringLiteral("Source container"), QStringLiteral("source=")},
        {QStringLiteral("pouch-appraisal"), QStringLiteral("Pouch appraisal"),
         QStringLiteral("Train Appraisal using staged gem pouches."), QString(), QString(),
         {}, QString(), QString()},
        {QStringLiteral("repair-dropoff"), QStringLiteral("Repair drop-off"),
         QStringLiteral("Leave configured gear with Ylono and keep the tickets."), QString(), QString(),
         {}, QString(), QString()},
        {QStringLiteral("repair-pickup"), QStringLiteral("Repair pickup"),
         QStringLiteral("Wait for and retrieve previously dropped-off gear."), QString(), QString(),
         {}, QString(), QString()},
        {QStringLiteral("sell-loot"), QStringLiteral("Sell loot"),
         QStringLiteral("Sell configured loot, gems, bundles, and manage money."),
         QStringLiteral("Use vault to run the F2P banker vault mode."),
         QStringLiteral("vault"), {QStringLiteral("vault")},
         QString(), QString()},
        {QStringLiteral("trader-perc"), QStringLiteral("Trader perception"),
         QStringLiteral("Train Trader Perception once."), QString(), QString(),
         {}, QString(), QString()}
    };

    // Performance is a core Master Train activity and its useful argument
    // picker should remain available even if an optional presentation
    // manifest is temporarily missing or malformed.
    QStringList performanceChoices;
    for (int mindstate = 1; mindstate <= 34; ++mindstate)
        performanceChoices.append(QString::number(mindstate));
    performanceChoices.append(QStringLiteral("noclean"));
    performanceChoices.append(QStringLiteral("checksong"));
    catalog.append(MasterTrainActivityDefinition{
        QStringLiteral("performance"), QStringLiteral("Performance"),
        QStringLiteral("Train Performance with the configured instrument."),
        QStringLiteral("Choose a mindstate goal from 1 to 34. noclean and checksong are also available."),
        QStringLiteral("31"), performanceChoices, QString(), QString()});

    if (!activitiesDirectory.isEmpty()) {
        QSet<QString> known;
        for (const MasterTrainActivityDefinition &definition : catalog)
            known.insert(definition.activity);
        const QStringList files = QDir(activitiesDirectory).entryList(
                QStringList() << QStringLiteral("*.lua"),
                QDir::Files | QDir::Readable, QDir::Name);
        for (const QString &file : files) {
            const QString activity = QFileInfo(file).completeBaseName();
            if (!isCanonicalActivityName(activity)
                    || activity.endsWith(QStringLiteral("-data"))
                    || activity.endsWith(QStringLiteral("-f2p"))
                    || known.contains(activity))
                continue;
            QString label = activity;
            label.replace(QLatin1Char('-'), QLatin1Char(' '));
            if (!label.isEmpty()) label[0] = label.at(0).toUpper();
            MasterTrainActivityDefinition definition;
            definition.activity = activity;
            definition.label = label;
            definition.description = QStringLiteral("Run the %1 activity.")
                    .arg(label);
            catalog.append(definition);
            known.insert(activity);
        }
    }

    // Optional presentation metadata enriches discovered activities without
    // controlling whether they can run. Bad metadata falls back to the safe
    // filename-derived entry and never disables script execution.
    if (!metadataPath.isEmpty() && QFileInfo::exists(metadataPath)) {
        QFile file(metadataPath);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error) *error = file.errorString();
            return catalog;
        }
        const UserYamlParseResult parsed = UserYamlAdapter::parse(
                file.readAll(), metadataPath);
        if (!parsed.ok) {
            if (error) *error = parsed.diagnostic.message;
            return catalog;
        }
        const QJsonValue metadata = parsed.document.value(
                QStringLiteral("activities"));
        if (!metadata.isUndefined() && !metadata.isArray()) {
            if (error) *error = QStringLiteral(
                    "configuration-studio activities must be a list");
            return catalog;
        }
        QList<MasterTrainActivityDefinition> updatedCatalog = catalog;
        for (const QJsonValue &value : metadata.toArray()) {
            if (!value.isObject()) {
                if (error) *error = QStringLiteral(
                        "every activity metadata entry must be a mapping");
                return catalog;
            }
            const QJsonObject object = value.toObject();
            const QString id = object.value(QStringLiteral("id"))
                    .toString().trimmed();
            int position = -1;
            for (int index = 0; index < updatedCatalog.size(); ++index) {
                if (updatedCatalog.at(index).activity == id) {
                    position = index;
                    break;
                }
            }
            if (position < 0) continue;
            MasterTrainActivityDefinition &definition = updatedCatalog[position];
            const auto assignText = [&object, error](const QString &key,
                                                     QString *target) {
                const QJsonValue item = object.value(key);
                if (item.isUndefined()) return true;
                if (!item.isString()) {
                    if (error) *error = QStringLiteral(
                            "activity %1 must be text").arg(key);
                    return false;
                }
                *target = item.toString().trimmed();
                return true;
            };
            if (!assignText(QStringLiteral("label"), &definition.label)
                    || !assignText(QStringLiteral("description"),
                                   &definition.description)
                    || !assignText(QStringLiteral("argument_help"),
                                   &definition.argumentHelp)
                    || !assignText(QStringLiteral("argument_example"),
                                   &definition.argumentExample)
                    || !assignText(QStringLiteral("custom_argument_prompt"),
                                   &definition.customArgumentPrompt)
                    || !assignText(QStringLiteral("custom_argument_prefix"),
                                   &definition.customArgumentPrefix))
                return catalog;
            const QJsonValue choices = object.value(
                    QStringLiteral("argument_choices"));
            if (!choices.isUndefined()) {
                if (!choices.isArray()) {
                    if (error) *error = QStringLiteral(
                            "activity argument_choices must be a list");
                    return catalog;
                }
                QStringList parsedChoices;
                for (const QJsonValue &choice : choices.toArray()) {
                    if (!choice.isString()) {
                        if (error) *error = QStringLiteral(
                                "activity argument choices must be text");
                        return catalog;
                    }
                    parsedChoices.append(choice.toString());
                }
                definition.argumentChoices = parsedChoices;
            }
        }
        catalog = updatedCatalog;
    }

    // Script-owned manifests are authoritative presentation/configuration
    // metadata. They are discovered beside activity scripts and can enrich a
    // newly dropped-in activity without touching this catalog or rebuilding.
    if (!activitiesDirectory.isEmpty()) {
        QStringList manifests;
        QDirIterator iterator(activitiesDirectory,
                QStringList() << QStringLiteral("*.manifest.yaml"),
                QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (iterator.hasNext()) manifests.append(iterator.next());
        manifests.sort(Qt::CaseInsensitive);
        for (const QString &path : manifests) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                if (error) *error = QStringLiteral("%1: %2")
                        .arg(path, file.errorString());
                return catalog;
            }
            const UserYamlParseResult parsed = UserYamlAdapter::parse(
                    file.readAll(), path);
            if (!parsed.ok) {
                if (error) *error = QStringLiteral("%1: %2")
                        .arg(path, parsed.diagnostic.message);
                return catalog;
            }
            if (parsed.document.value(QStringLiteral("manifest_version"))
                    .toInt() != 1) {
                if (error) *error = QStringLiteral(
                        "%1: manifest_version must be 1").arg(path);
                return catalog;
            }
            const QJsonObject script = parsed.document.value(
                    QStringLiteral("script")).toObject();
            QJsonObject activity = parsed.document.value(
                    QStringLiteral("activity")).toObject();
            const QJsonObject masterTrain = parsed.document.value(
                    QStringLiteral("master_train")).toObject();
            if (activity.isEmpty() && masterTrain.isEmpty()) continue;
            if (script.value(QStringLiteral("id")).toString().trimmed().isEmpty()) {
                if (error) *error = QStringLiteral("%1: script.id is required")
                        .arg(path);
                return catalog;
            }
            const QString id = activity.value(QStringLiteral("id"))
                    .toString(script.value(QStringLiteral("id")).toString())
                    .trimmed();
            int position = -1;
            for (int index = 0; index < catalog.size(); ++index) {
                if (catalog.at(index).activity == id) {
                    position = index;
                    break;
                }
            }
            if (position < 0) continue;
            MasterTrainActivityDefinition &definition = catalog[position];
            const auto manifestText = [&activity, error, &path](
                    const QString &key, QString *target) {
                const QJsonValue value = activity.value(key);
                if (value.isUndefined()) return true;
                if (!value.isString()) {
                    if (error) *error = QStringLiteral("%1: activity.%2 must be text")
                            .arg(path, key);
                    return false;
                }
                *target = value.toString().trimmed();
                return true;
            };
            if (!manifestText(QStringLiteral("label"), &definition.label)
                    || !manifestText(QStringLiteral("description"),
                                     &definition.description)
                    || !manifestText(QStringLiteral("argument_help"),
                                     &definition.argumentHelp)
                    || !manifestText(QStringLiteral("argument_example"),
                                     &definition.argumentExample)
                    || !manifestText(QStringLiteral("custom_argument_prompt"),
                                     &definition.customArgumentPrompt)
                    || !manifestText(QStringLiteral("custom_argument_prefix"),
                                     &definition.customArgumentPrefix))
                return catalog;
            const QJsonValue choices = activity.value(
                    QStringLiteral("argument_choices"));
            if (!choices.isUndefined()) {
                if (!choices.isArray()) {
                    if (error) *error = QStringLiteral(
                            "%1: activity.argument_choices must be a list")
                            .arg(path);
                    return catalog;
                }
                QStringList values;
                for (const QJsonValue &choice : choices.toArray()) {
                    if (!choice.isString()) {
                        if (error) *error = QStringLiteral(
                                "%1: activity argument choices must be text")
                                .arg(path);
                        return catalog;
                    }
                    values.append(choice.toString());
                }
                definition.argumentChoices = values;
            }
            const QJsonValue options = masterTrain.value(
                    QStringLiteral("options"));
            if (!options.isUndefined()) {
                if (!options.isObject()) {
                    if (error) *error = QStringLiteral(
                            "%1: master_train.options must be a mapping")
                            .arg(path);
                    return catalog;
                }
                if (!validOptionSchema(options.toObject(),
                        QStringLiteral("master_train.options"), error)) {
                    if (error) *error = QStringLiteral("%1: %2")
                            .arg(path, *error);
                    return catalog;
                }
                definition.optionsSchema = options.toObject();
            }
        }
    }
    return catalog;
}

bool MasterTrainActivity::operator==(const MasterTrainActivity &other) const {
    return activity == other.activity && arguments == other.arguments
            && room == other.room && before == other.before
            && after == other.after && extra == other.extra;
}

bool MasterTrainConfiguration::operator==(
        const MasterTrainConfiguration &other) const {
    return loop == other.loop && resume == other.resume
            && plan == other.plan && extra == other.extra;
}

bool isCanonicalActivityName(const QString &name) {
    static const QRegularExpression expression(
        QStringLiteral("^[a-z0-9]+(?:-[a-z0-9]+)*$"));
    return !name.isEmpty() && name.toUtf8().size() <= 96
            && expression.match(name).hasMatch();
}

MasterTrainConfigurationParseResult parseMasterTrainConfiguration(
        const QJsonObject &object) {
    MasterTrainConfigurationParseResult result;
    result.configuration.extra = object;
    result.configuration.extra.remove(QStringLiteral("loop"));
    result.configuration.extra.remove(QStringLiteral("resume"));
    result.configuration.extra.remove(QStringLiteral("plan"));

    const QJsonValue loop = object.value(QStringLiteral("loop"));
    if (!loop.isUndefined() && !loop.isBool()) {
        result.error = QStringLiteral("master-train 'loop' must be true or false");
        return result;
    }
    result.configuration.loop = loop.toBool(false);

    const QJsonValue resume = object.value(QStringLiteral("resume"));
    if (!resume.isUndefined() && !resume.isBool()) {
        result.error = QStringLiteral("master-train 'resume' must be true or false");
        return result;
    }
    result.configuration.resume = resume.toBool(true);

    const QJsonValue planValue = object.value(QStringLiteral("plan"));
    if (!planValue.isUndefined() && !planValue.isArray()) {
        result.error = QStringLiteral("master-train 'plan' must be a list");
        return result;
    }
    const QJsonArray plan = planValue.toArray();
    if (plan.size() > kMaximumPlanEntries) {
        result.error = QStringLiteral("master-train plan is too large");
        return result;
    }

    for (const QJsonValue &entry : plan) {
        MasterTrainActivity activity;
        if (entry.isString()) {
            activity.activity = entry.toString().trimmed();
        } else if (entry.isObject()) {
            const QJsonObject row = entry.toObject();
            activity.extra = row;
            activity.extra.remove(QStringLiteral("activity"));
            activity.extra.remove(QStringLiteral("args"));
            activity.extra.remove(QStringLiteral("room"));
            activity.extra.remove(QStringLiteral("before"));
            activity.extra.remove(QStringLiteral("after"));
            QString error;
            if (!readText(row, "activity", &activity.activity, &error)
                    || !readText(row, "args", &activity.arguments, &error)
                    || !readText(row, "room", &activity.room, &error)
                    || !readInvocationList(row, "before", &activity.before,
                                         &error)
                    || !readInvocationList(row, "after", &activity.after,
                                         &error)) {
                result.error = error;
                return result;
            }
        } else {
            result.error = QStringLiteral(
                "every master-train plan entry must be an activity name or mapping");
            return result;
        }
        if (!isCanonicalActivityName(activity.activity)) {
            result.error = QStringLiteral(
                "master-train activity names must use lowercase words and hyphens");
            return result;
        }
        result.configuration.plan.append(activity);
    }

    result.ok = true;
    return result;
}

QJsonObject masterTrainConfigurationToJson(
        const MasterTrainConfiguration &configuration) {
    QJsonObject object = configuration.extra;
    if (configuration.loop)
        object.insert(QStringLiteral("loop"), true);
    else
        object.remove(QStringLiteral("loop"));
    if (!configuration.resume)
        object.insert(QStringLiteral("resume"), false);
    else
        object.remove(QStringLiteral("resume"));
    QJsonArray plan;
    for (const MasterTrainActivity &activity : configuration.plan) {
        if (activity.arguments.isEmpty() && activity.room.isEmpty()
                && activity.before.isEmpty() && activity.after.isEmpty()
                && activity.extra.isEmpty()) {
            plan.append(activity.activity);
            continue;
        }
        QJsonObject row = activity.extra;
        row.insert(QStringLiteral("activity"), activity.activity);
        if (!activity.arguments.isEmpty())
            row.insert(QStringLiteral("args"), activity.arguments);
        else
            row.remove(QStringLiteral("args"));
        if (!activity.room.isEmpty())
            row.insert(QStringLiteral("room"), activity.room);
        else
            row.remove(QStringLiteral("room"));
        if (!activity.before.isEmpty())
            row.insert(QStringLiteral("before"), invocationListToJson(activity.before));
        else
            row.remove(QStringLiteral("before"));
        if (!activity.after.isEmpty())
            row.insert(QStringLiteral("after"), invocationListToJson(activity.after));
        else
            row.remove(QStringLiteral("after"));
        plan.append(row);
    }
    object.insert(QStringLiteral("plan"), plan);
    return object;
}

} // namespace GrayEngine
