#include "userconfigurationschema.h"

#include "useryamladapter.h"

#include <QFile>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonObject>

#include <cmath>

namespace {

bool readInteger(const QJsonObject &object, const QString &key, qint64 fallback,
                 qint64 *value, QString *error) {
    const QJsonValue item = object.value(key);
    if (item.isUndefined()) {
        *value = fallback;
        return true;
    }
    if (!item.isDouble() || item.toDouble() != qint64(item.toDouble())) {
        if (error) *error = QStringLiteral("%1 must be a whole number").arg(key);
        return false;
    }
    *value = qint64(item.toDouble());
    return true;
}

bool validateValueSchema(const QJsonObject &schema, const QString &path,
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
    if (type == QStringLiteral("integer") || type == QStringLiteral("number")) {
        const QJsonValue minimum = schema.value(QStringLiteral("minimum"));
        const QJsonValue maximum = schema.value(QStringLiteral("maximum"));
        const auto validBound = [type](const QJsonValue &bound) {
            if (bound.isUndefined()) return true;
            if (!bound.isDouble() || !std::isfinite(bound.toDouble()))
                return false;
            return type != QStringLiteral("integer")
                || bound.toDouble() == std::floor(bound.toDouble());
        };
        if (!validBound(minimum) || !validBound(maximum)) {
            if (error) *error = QStringLiteral(
                "%1 numeric bounds must match its value type").arg(path);
            return false;
        }
        if (!minimum.isUndefined() && !maximum.isUndefined()
                && minimum.toDouble() > maximum.toDouble()) {
            if (error) *error = QStringLiteral(
                "%1 minimum must not exceed maximum").arg(path);
            return false;
        }
    }
    if (type == QStringLiteral("enum")) {
        const QJsonValue choices = schema.value(QStringLiteral("choices"));
        if (!choices.isArray() || choices.toArray().isEmpty()) {
            if (error) *error = QStringLiteral("%1 needs a nonempty choices list")
                    .arg(path);
            return false;
        }
    }
    if (type == QStringLiteral("object")) {
        const QJsonValue properties = schema.value(QStringLiteral("properties"));
        if (!properties.isObject()) {
            if (error) *error = QStringLiteral("%1.properties must be a mapping")
                    .arg(path);
            return false;
        }
        const QJsonObject propertyObject = properties.toObject();
        for (auto it = propertyObject.constBegin();
             it != propertyObject.constEnd(); ++it) {
            if (!it.value().isObject()
                    || !validateValueSchema(it.value().toObject(),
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
        if (!validateValueSchema(items.toObject(), path + QStringLiteral("[]"),
                                 error)) return false;
    } else if (type == QStringLiteral("map")) {
        QJsonValue values = schema.value(QStringLiteral("values"));
        if (values.isUndefined()) values = schema.value(
                QStringLiteral("additional_properties"));
        if (!values.isObject()) {
            if (error) *error = QStringLiteral("%1.values must be a mapping")
                    .arg(path);
            return false;
        }
        if (!validateValueSchema(values.toObject(), path + QStringLiteral(".*"),
                                 error)) return false;
    }
    return true;
}

bool parseExternalField(const QJsonObject &object,
                        GrayEngine::ConfigurationFieldSchema *field,
                        QString *error) {
    const auto requiredText = [&object, error](const QString &key,
                                               QString *target) {
        const QJsonValue value = object.value(key);
        if (!value.isString() || value.toString().trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("field %1 must be text").arg(key);
            return false;
        }
        *target = value.toString().trimmed();
        return true;
    };
    if (!requiredText(QStringLiteral("id"), &field->id)
            || !requiredText(QStringLiteral("section"), &field->sectionId)
            || !requiredText(QStringLiteral("section_label"),
                             &field->sectionLabel)
            || !requiredText(QStringLiteral("label"), &field->label))
        return false;

    const QJsonValue help = object.value(QStringLiteral("help"));
    if (!help.isUndefined() && !help.isString()) {
        if (error) *error = QStringLiteral("field help must be text");
        return false;
    }
    field->helpText = help.toString();

    const QString type = object.value(QStringLiteral("type"))
            .toString().trimmed().toLower();
    if (type == QStringLiteral("boolean"))
        field->type = GrayEngine::ConfigurationFieldType::Boolean;
    else if (type == QStringLiteral("integer"))
        field->type = GrayEngine::ConfigurationFieldType::Integer;
    else if (type == QStringLiteral("text")
             || type == QStringLiteral("string"))
        field->type = GrayEngine::ConfigurationFieldType::Text;
    else if (type == QStringLiteral("choice"))
        field->type = GrayEngine::ConfigurationFieldType::Choice;
    else if (type == QStringLiteral("number")) {
        field->type = GrayEngine::ConfigurationFieldType::Number;
        field->valueSchema = object;
        if (!validateValueSchema(object, field->id, error)) return false;
    }
    else if (type == QStringLiteral("enum")
             || type == QStringLiteral("object")
             || type == QStringLiteral("array")
             || type == QStringLiteral("list")
             || type == QStringLiteral("map")
             || type == QStringLiteral("any")) {
        field->type = GrayEngine::ConfigurationFieldType::Structured;
        field->valueSchema = object;
        if (!validateValueSchema(object, field->id, error)) return false;
    }
    else {
        if (error) *error = QStringLiteral(
                "field type must be boolean, integer, number, text, choice, object, array, map, or any");
        return false;
    }

    const QString scope = object.value(QStringLiteral("scope"))
            .toString(QStringLiteral("both")).trimmed().toLower();
    if (scope == QStringLiteral("global"))
        field->scope = GrayEngine::ConfigurationFieldScope::GlobalOnly;
    else if (scope == QStringLiteral("character"))
        field->scope = GrayEngine::ConfigurationFieldScope::CharacterOnly;
    else if (scope == QStringLiteral("both"))
        // "Both" means a shared/default value with an optional character
        // override. Configuration Studio intentionally renders that as one
        // character control plus a Default column, not as a second editable
        // copy on the Global page.
        field->scope = GrayEngine::ConfigurationFieldScope::GlobalAndCharacter;
    else {
        if (error) *error = QStringLiteral("field scope must be global, character, or both");
        return false;
    }

    qint64 number = 0;
    if (!readInteger(object, QStringLiteral("section_order"), 1000,
                     &number, error)) return false;
    field->sectionOrder = int(number);
    if (!readInteger(object, QStringLiteral("field_order"), 1000,
                     &number, error)) return false;
    field->fieldOrder = int(number);
    if (field->type == GrayEngine::ConfigurationFieldType::Integer) {
        if (!readInteger(object, QStringLiteral("minimum"), 0,
                         &field->minimum, error)) return false;
        if (!readInteger(object, QStringLiteral("maximum"), 1000000000,
                         &field->maximum, error)) return false;
    }
    if (!readInteger(object, QStringLiteral("maximum_bytes"), 4096,
                     &number, error)) return false;
    field->maximumUtf8Bytes = int(number);

    const QJsonValue required = object.value(QStringLiteral("required"));
    if (!required.isUndefined() && !required.isBool()) {
        if (error) *error = QStringLiteral("field required must be true or false");
        return false;
    }
    field->required = required.toBool(false);
    // Configuration check tags: optional text, any type of field.
    for (const auto &tag : {
             std::make_pair(QStringLiteral("refers"), &field->refers),
             std::make_pair(QStringLiteral("keys_refer"), &field->keysRefer)}) {
        const QJsonValue value = object.value(tag.first);
        if (value.isUndefined()) continue;
        if (!value.isString() || value.toString().trimmed().isEmpty()) {
            if (error) *error = QStringLiteral("field %1 must be text").arg(tag.first);
            return false;
        }
        *tag.second = value.toString().trimmed();
    }
    const QJsonValue defaultValue = object.value(QStringLiteral("default"));
    field->hasDefault = !defaultValue.isUndefined();
    if (field->hasDefault) field->defaultValue = defaultValue.toVariant();

    const QJsonValue choices = object.value(QStringLiteral("choices"));
    if (field->type == GrayEngine::ConfigurationFieldType::Choice) {
        if (!choices.isArray()) {
            if (error) *error = QStringLiteral("choice field needs a choices list");
            return false;
        }
        for (const QJsonValue &choiceValue : choices.toArray()) {
            GrayEngine::ConfigurationChoice choice;
            if (choiceValue.isString()) {
                choice.value = choiceValue.toString();
                choice.label = choice.value;
            } else if (choiceValue.isObject()) {
                choice.value = choiceValue.toObject().value(
                        QStringLiteral("value")).toString();
                choice.label = choiceValue.toObject().value(
                        QStringLiteral("label")).toString(choice.value);
            } else {
                if (error) *error = QStringLiteral("choices must contain text or mappings");
                return false;
            }
            field->choices.append(choice);
        }
    } else if (!choices.isUndefined()
               && field->type != GrayEngine::ConfigurationFieldType::Structured) {
        if (error) *error = QStringLiteral("choices are only valid for choice fields");
        return false;
    }
    const QJsonValue guilds = object.value(QStringLiteral("guilds"));
    if (!guilds.isUndefined()) {
        if (!guilds.isArray()) {
            if (error) *error = QStringLiteral("field guilds must be a list");
            return false;
        }
        for (const QJsonValue &guild : guilds.toArray()) {
            if (!guild.isString() || guild.toString().trimmed().isEmpty()) {
                if (error) *error = QStringLiteral(
                    "field guilds must contain nonempty text");
                return false;
            }
            field->applicableGuilds.append(guild.toString().trimmed());
        }
    }
    return true;
}

bool appendMetadataFields(const QJsonObject &document,
                          const QJsonObject &scriptDefaults,
                          QList<GrayEngine::ConfigurationFieldSchema> *fields,
                          QString *error) {
    const QJsonValue definitions = document.value(QStringLiteral("fields"));
    if (definitions.isUndefined()) return true;
    if (!definitions.isArray()) {
        if (error) *error = QStringLiteral("fields must be a list");
        return false;
    }
    int index = 0;
    for (const QJsonValue &value : definitions.toArray()) {
        ++index;
        if (!value.isObject()) {
            if (error) *error = QStringLiteral("field %1 must be a mapping").arg(index);
            return false;
        }
        QJsonObject definition = value.toObject();
        const QString scriptId = scriptDefaults.value(
                QStringLiteral("id")).toString();
        const QString scriptLabel = scriptDefaults.value(
                QStringLiteral("label")).toString(scriptId);
        const QString scriptSection = scriptDefaults.value(
                QStringLiteral("section")).toString(scriptId);
        const QString scriptSectionLabel = scriptDefaults.value(
                QStringLiteral("section_label")).toString(scriptLabel);
        if (!scriptId.isEmpty()) {
            if (!definition.contains(QStringLiteral("section")))
                definition.insert(QStringLiteral("section"), scriptSection);
            if (!definition.contains(QStringLiteral("section_label")))
                definition.insert(QStringLiteral("section_label"),
                                  scriptSectionLabel);
            if (!definition.contains(QStringLiteral("section_order"))
                    && scriptDefaults.contains(QStringLiteral("section_order"))) {
                definition.insert(QStringLiteral("section_order"),
                                  scriptDefaults.value(QStringLiteral("section_order")));
            }
            if (!definition.contains(QStringLiteral("label")))
                definition.insert(QStringLiteral("label"), scriptLabel);
            if (!definition.contains(QStringLiteral("help"))
                    && scriptDefaults.contains(QStringLiteral("description"))) {
                definition.insert(QStringLiteral("help"),
                                  scriptDefaults.value(QStringLiteral("description")));
            }
            if (!definition.contains(QStringLiteral("guilds"))
                    && scriptDefaults.contains(QStringLiteral("guilds"))) {
                definition.insert(QStringLiteral("guilds"),
                                  scriptDefaults.value(QStringLiteral("guilds")));
            }
        }
        GrayEngine::ConfigurationFieldSchema field;
        QString fieldError;
        if (!parseExternalField(definition, &field, &fieldError)) {
            if (error) *error = QStringLiteral("field %1: %2").arg(index).arg(fieldError);
            return false;
        }
        if (field.helpText.trimmed().isEmpty()) {
            field.helpText = QStringLiteral(
                "%1 setting used by %2. The owning script does not yet provide more specific field help.")
                .arg(field.label, scriptLabel);
        }
        field.manifestId = scriptId;
        fields->append(field);
    }
    return true;
}

bool appendManifest(const QString &path,
                    QList<GrayEngine::ConfigurationFieldSchema> *fields,
                    QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("%1: %2").arg(path, file.errorString());
        return false;
    }
    const GrayEngine::UserYamlParseResult parsed =
            GrayEngine::UserYamlAdapter::parse(file.readAll(), path);
    if (!parsed.ok) {
        if (error) *error = QStringLiteral("%1: %2")
                .arg(path, parsed.diagnostic.message);
        return false;
    }
    const QJsonValue version = parsed.document.value(
            QStringLiteral("manifest_version"));
    if (!version.isDouble() || version.toInt() != 1) {
        if (error) *error = QStringLiteral("%1: manifest_version must be 1").arg(path);
        return false;
    }
    const QJsonValue script = parsed.document.value(QStringLiteral("script"));
    if (!script.isObject()
            || script.toObject().value(QStringLiteral("id"))
                   .toString().trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("%1: script.id is required").arg(path);
        return false;
    }
    QJsonObject scriptDefaults = script.toObject();
    const QJsonObject activity = parsed.document.value(
        QStringLiteral("activity")).toObject();
    if (!scriptDefaults.contains(QStringLiteral("description"))
            && activity.value(QStringLiteral("description")).isString()) {
        scriptDefaults.insert(QStringLiteral("description"),
                              activity.value(QStringLiteral("description")));
    }
    return appendMetadataFields(parsed.document, scriptDefaults, fields, error);
}

} // namespace

namespace GrayEngine {

QList<ConfigurationFieldSchema> builtInUserConfigurationSchema() {
    const auto textField = [](const QString &id, int order,
                              const QString &label, const QString &help,
                              const QString &defaultValue = QString(),
                              int maximumBytes = 256) {
        ConfigurationFieldSchema field;
        field.id = id;
        field.sectionId = QStringLiteral("activities");
        field.sectionLabel = QStringLiteral("Training Activities");
        field.sectionOrder = 40;
        field.fieldOrder = order;
        field.label = label;
        field.helpText = help;
        field.type = ConfigurationFieldType::Text;
        field.scope = ConfigurationFieldScope::CharacterOnly;
        field.defaultValue = defaultValue;
        field.maximumUtf8Bytes = maximumBytes;
        return field;
    };
    const auto booleanField = [](const QString &id, int order,
                                 const QString &label, const QString &help,
                                 bool defaultValue) {
        ConfigurationFieldSchema field;
        field.id = id;
        field.sectionId = QStringLiteral("activities");
        field.sectionLabel = QStringLiteral("Training Activities");
        field.sectionOrder = 40;
        field.fieldOrder = order;
        field.label = label;
        field.helpText = help;
        field.type = ConfigurationFieldType::Boolean;
        field.scope = ConfigurationFieldScope::CharacterOnly;
        field.defaultValue = defaultValue;
        return field;
    };
    const auto integerField = [](const QString &id, int order,
                                 const QString &label, const QString &help,
                                 qint64 defaultValue, qint64 minimum,
                                 qint64 maximum) {
        ConfigurationFieldSchema field;
        field.id = id;
        field.sectionId = QStringLiteral("activities");
        field.sectionLabel = QStringLiteral("Training Activities");
        field.sectionOrder = 40;
        field.fieldOrder = order;
        field.label = label;
        field.helpText = help;
        field.type = ConfigurationFieldType::Integer;
        field.scope = ConfigurationFieldScope::CharacterOnly;
        field.defaultValue = defaultValue;
        field.minimum = minimum;
        field.maximum = maximum;
        return field;
    };
    ConfigurationFieldSchema homeTown;
    homeTown.id = QStringLiteral("character.home_town");
    homeTown.sectionId = QStringLiteral("character");
    homeTown.sectionLabel = QStringLiteral("Character");
    homeTown.sectionOrder = 10;
    homeTown.fieldOrder = 10;
    homeTown.label = QStringLiteral("Preferred home town");
    homeTown.helpText = QStringLiteral(
            "Home town used by travel and town activities for this character.");
    homeTown.type = ConfigurationFieldType::Choice;
    homeTown.scope = ConfigurationFieldScope::CharacterOnly;
    const QStringList homeTowns = {
        QStringLiteral(""), QStringLiteral("Arthe Dale"),
        QStringLiteral("Crossing"), QStringLiteral("Knife Clan"),
        QStringLiteral("Darkling Wood"), QStringLiteral("Dirge"),
        QStringLiteral("Fayrin's Rest"), QStringLiteral("Chyolvea"),
        QStringLiteral("Leth Deriel"), QStringLiteral("Shard"),
        QStringLiteral("Steelclaw Clan"), QStringLiteral("Stone Clan"),
        QStringLiteral("Tiger Clan"), QStringLiteral("Wolf Clan"),
        QStringLiteral("Riverhaven"), QStringLiteral("Rossman's Landing"),
        QStringLiteral("Therenborough"), QStringLiteral("Langenfirth"),
        QStringLiteral("Fornsted"), QStringLiteral("Hvaral"),
        QStringLiteral("Ratha"), QStringLiteral("Aesry"),
        QStringLiteral("Mer'Kresh"), QStringLiteral("Throne City"),
        QStringLiteral("Hibarnhvidar"), QStringLiteral("Raven's Point"),
        QStringLiteral("Boar Clan"), QStringLiteral("Fang Cove"),
        QStringLiteral("Muspar'i"), QStringLiteral("Ain Ghazal"),
        QStringLiteral("Hara'jaal")};
    for (const QString &town : homeTowns)
        homeTown.choices.append({town, town.isEmpty()
                ? QStringLiteral("Not set") : town});
    homeTown.defaultValue = QString();
    homeTown.maximumUtf8Bytes = 80;

    // Trash bin (Brachius 2026-10-05): one place per character where scripts
    // throw things away. First user: memory orbs that could not be used.
    ConfigurationFieldSchema trashBinRoom;
    trashBinRoom.id = QStringLiteral("character.trash_bin_room");
    trashBinRoom.sectionId = QStringLiteral("character");
    trashBinRoom.sectionLabel = QStringLiteral("Character");
    trashBinRoom.sectionOrder = 10;
    trashBinRoom.fieldOrder = 12;
    trashBinRoom.label = QStringLiteral("Trash bin room");
    trashBinRoom.helpText = QStringLiteral(
            "Room number of the room with the trash bin, for example 2026011. "
            "Scripts walk there to throw things away; the first use is memory "
            "orbs that could not be used. Leave at 0 for none. Set this "
            "together with the trash bin name.");
    trashBinRoom.type = ConfigurationFieldType::Integer;
    trashBinRoom.scope = ConfigurationFieldScope::CharacterOnly;
    trashBinRoom.defaultValue = 0;
    trashBinRoom.minimum = 0;
    trashBinRoom.maximum = 999999999;

    ConfigurationFieldSchema trashBinName;
    trashBinName.id = QStringLiteral("character.trash_bin_name");
    trashBinName.sectionId = QStringLiteral("character");
    trashBinName.sectionLabel = QStringLiteral("Character");
    trashBinName.sectionOrder = 10;
    trashBinName.fieldOrder = 13;
    trashBinName.label = QStringLiteral("Trash bin name");
    trashBinName.helpText = QStringLiteral(
            "What the trash bin in that room is called, as the game takes it "
            "in PUT MY ORB IN <name>, for example bucket.");
    trashBinName.type = ConfigurationFieldType::Text;
    trashBinName.scope = ConfigurationFieldScope::CharacterOnly;
    trashBinName.defaultValue = QString();
    trashBinName.maximumUtf8Bytes = 80;

    ConfigurationFieldSchema subscriptionTier;
    subscriptionTier.id = QStringLiteral("character.subscription_tier");
    subscriptionTier.sectionId = QStringLiteral("character");
    subscriptionTier.sectionLabel = QStringLiteral("Character");
    subscriptionTier.sectionOrder = 10;
    subscriptionTier.fieldOrder = 20;
    subscriptionTier.label = QStringLiteral("Subscription tier");
    subscriptionTier.helpText = QStringLiteral(
            "Account type used by travel, banking, selling, and training.");
    subscriptionTier.type = ConfigurationFieldType::Choice;
    subscriptionTier.scope = ConfigurationFieldScope::CharacterOnly;
    subscriptionTier.choices = {
        {QStringLiteral("f2p"), QStringLiteral("F2P")},
        {QStringLiteral("standard"), QStringLiteral("Standard")},
        {QStringLiteral("premium"), QStringLiteral("Premium")}};
    subscriptionTier.defaultValue = QStringLiteral("standard");

    ConfigurationFieldSchema printExperienceGains;
    printExperienceGains.id =
            QStringLiteral("character.print_experience_gains");
    printExperienceGains.sectionId = QStringLiteral("character");
    printExperienceGains.sectionLabel = QStringLiteral("Character");
    printExperienceGains.sectionOrder = 10;
    printExperienceGains.fieldOrder = 27;
    printExperienceGains.label = QStringLiteral("Print experience gains");
    printExperienceGains.helpText = QStringLiteral(
            "Print a line in the story window each time a skill's mind state "
            "goes up, such as First Aid(+2). Warnings about a skill that is "
            "learning poorly are printed whether this is on or off.");
    printExperienceGains.type = ConfigurationFieldType::Boolean;
    printExperienceGains.scope = ConfigurationFieldScope::CharacterOnly;
    printExperienceGains.defaultValue = true;

    ConfigurationFieldSchema typeahead;
    typeahead.id = QStringLiteral("traveler.typeahead");
    typeahead.sectionId = QStringLiteral("character");
    typeahead.sectionLabel = QStringLiteral("Character");
    typeahead.sectionOrder = 10;
    typeahead.fieldOrder = 30;
    typeahead.label = QStringLiteral("Typeahead");
    typeahead.helpText = QStringLiteral(
            "Number of movement commands allowed ahead of game output. Use 0 for careful movement.");
    typeahead.type = ConfigurationFieldType::Text;
    typeahead.scope = ConfigurationFieldScope::CharacterOnly;
    typeahead.defaultValue = QStringLiteral("0");

    ConfigurationFieldSchema citizenship;
    citizenship.id = QStringLiteral("traveler.citizenship");
    citizenship.sectionId = QStringLiteral("character");
    citizenship.sectionLabel = QStringLiteral("Character");
    citizenship.sectionOrder = 10;
    citizenship.fieldOrder = 40;
    citizenship.label = QStringLiteral("Citizenship");
    citizenship.helpText = QStringLiteral(
            "Province citizenship used when choosing restricted travel crossings.");
    citizenship.type = ConfigurationFieldType::Choice;
    citizenship.scope = ConfigurationFieldScope::CharacterOnly;
    const QStringList citizenships = {
        QStringLiteral(""), QStringLiteral("Zoluren"),
        QStringLiteral("Therengia"), QStringLiteral("Ilithi"),
        QStringLiteral("Qi'Reshalia"), QStringLiteral("Forfedhdar")};
    for (const QString &value : citizenships)
        citizenship.choices.append({value, value.isEmpty()
                ? QStringLiteral("Not set") : value});
    citizenship.defaultValue = QString();

    // Shard Thieves' Guild password (user 2026-09-13): the word the door
    // asks for; the shard-thief-guild crossing says it. Feeds the traveler
    // fact shard_thief_password.
    ConfigurationFieldSchema thiefPassword;
    thiefPassword.id = QStringLiteral("traveler.shard_thief_password");
    thiefPassword.sectionId = QStringLiteral("character");
    thiefPassword.sectionLabel = QStringLiteral("Character");
    thiefPassword.sectionOrder = 10;
    thiefPassword.fieldOrder = 45;
    thiefPassword.label = QStringLiteral("Shard thief password");
    thiefPassword.helpText = QStringLiteral(
            "The password the Shard Thieves' Guild door asks for. Leave blank on "
            "characters who don't use that guild.");
    thiefPassword.type = ConfigurationFieldType::Text;
    thiefPassword.scope = ConfigurationFieldScope::CharacterOnly;
    thiefPassword.defaultValue = QString();
    thiefPassword.maximumUtf8Bytes = 256;

    // Connection group (Character page): automatic reconnect after a game
    // disconnect. Off by default; the grace period exists because the game
    // refuses a re-login while the character still counts as logged in.
    ConfigurationFieldSchema autoReconnect;
    autoReconnect.id = QStringLiteral("connection.auto_reconnect");
    autoReconnect.sectionId = QStringLiteral("character");
    autoReconnect.sectionLabel = QStringLiteral("Character");
    autoReconnect.sectionOrder = 10;
    autoReconnect.fieldOrder = 50;
    autoReconnect.label = QStringLiteral("Connection: reconnect automatically");
    autoReconnect.helpText = QStringLiteral(
            "After an unexpected disconnect, log this character back in from "
            "the saved session, run reconnect-recovery, and restart "
            "master-train if it was running. A typed quit/exit, Disconnect, "
            "Exit, or closing GrayDR never reconnects.");
    autoReconnect.type = ConfigurationFieldType::Boolean;
    autoReconnect.scope = ConfigurationFieldScope::CharacterOnly;
    autoReconnect.defaultValue = false;

    ConfigurationFieldSchema reconnectGrace;
    reconnectGrace.id = QStringLiteral("connection.reconnect_grace_seconds");
    reconnectGrace.sectionId = QStringLiteral("character");
    reconnectGrace.sectionLabel = QStringLiteral("Character");
    reconnectGrace.sectionOrder = 10;
    reconnectGrace.fieldOrder = 51;
    reconnectGrace.label = QStringLiteral("Connection: reconnect grace (seconds)");
    reconnectGrace.helpText = QStringLiteral(
            "Seconds to wait before the first reconnect attempt; the game "
            "refuses an immediate re-login while the character is still "
            "counted as logged in. Later attempts wait 2x, 3x, ... this long.");
    reconnectGrace.type = ConfigurationFieldType::Integer;
    reconnectGrace.scope = ConfigurationFieldScope::CharacterOnly;
    reconnectGrace.defaultValue = qint64(45);
    reconnectGrace.minimum = 0;
    reconnectGrace.maximum = 3600;

    ConfigurationFieldSchema reconnectAttempts;
    reconnectAttempts.id = QStringLiteral("connection.reconnect_max_attempts");
    reconnectAttempts.sectionId = QStringLiteral("character");
    reconnectAttempts.sectionLabel = QStringLiteral("Character");
    reconnectAttempts.sectionOrder = 10;
    reconnectAttempts.fieldOrder = 52;
    reconnectAttempts.label = QStringLiteral("Connection: reconnect attempts");
    reconnectAttempts.helpText = QStringLiteral(
            "Maximum reconnect attempts per disconnect before giving up and "
            "leaving the window in its disconnected state.");
    reconnectAttempts.type = ConfigurationFieldType::Integer;
    reconnectAttempts.scope = ConfigurationFieldScope::CharacterOnly;
    reconnectAttempts.defaultValue = qint64(5);
    reconnectAttempts.minimum = 0;
    reconnectAttempts.maximum = 100;

    // Brachius 2026-10-02: an idle kick with nothing running reconnected,
    // got kicked again, and looped. This caps the reconnects themselves.
    ConfigurationFieldSchema reconnectsPerHour;
    reconnectsPerHour.id = QStringLiteral("connection.reconnects_per_hour");
    reconnectsPerHour.sectionId = QStringLiteral("character");
    reconnectsPerHour.sectionLabel = QStringLiteral("Character");
    reconnectsPerHour.sectionOrder = 10;
    reconnectsPerHour.fieldOrder = 53;
    reconnectsPerHour.label = QStringLiteral("Connection: reconnects allowed per hour");
    reconnectsPerHour.helpText = QStringLiteral(
            "How many times this character may be reconnected automatically "
            "within one hour. When the limit is reached it stays disconnected "
            "and says so. 0 = no limit.");
    reconnectsPerHour.type = ConfigurationFieldType::Integer;
    reconnectsPerHour.scope = ConfigurationFieldScope::CharacterOnly;
    reconnectsPerHour.defaultValue = qint64(0);
    reconnectsPerHour.minimum = 0;
    reconnectsPerHour.maximum = 100;

    // Chat group (Character page): the Lich community's LNet chat network.
    // Off by default; nothing connects unless this is ticked or the user
    // types .chat connect. Identity on that network is the character name.
    ConfigurationFieldSchema chatAtStartup;
    chatAtStartup.id = QStringLiteral("chat.connect_at_startup");
    chatAtStartup.sectionId = QStringLiteral("character");
    chatAtStartup.sectionLabel = QStringLiteral("Character");
    chatAtStartup.sectionOrder = 10;
    chatAtStartup.fieldOrder = 60;
    chatAtStartup.label = QStringLiteral("Chat: connect to LNet at startup");
    chatAtStartup.helpText = QStringLiteral(
            "Connect this character to the LNet chat network (lnet.lichproject.org) "
            "when it logs in. Messages appear in the Thoughts window. "
            "Chat only: other players' requests for your location, skills or "
            "health are always answered with nothing. .chat connect / .chat "
            "disconnect switch it during a session.");
    chatAtStartup.type = ConfigurationFieldType::Boolean;
    chatAtStartup.scope = ConfigurationFieldScope::CharacterOnly;
    chatAtStartup.defaultValue = false;

    ConfigurationFieldSchema chatPassword;
    chatPassword.id = QStringLiteral("chat.lnet_password");
    chatPassword.sectionId = QStringLiteral("character");
    chatPassword.sectionLabel = QStringLiteral("Character");
    chatPassword.sectionOrder = 10;
    chatPassword.fieldOrder = 61;
    chatPassword.label = QStringLiteral("Chat: LNet password");
    chatPassword.helpText = QStringLiteral(
            "Optional. LNet names are first come, first served. Type "
            ".chat password <word> once to reserve this character's name, "
            "then put the same word here so every login uses it. Stored in "
            "plain text, as Lich does.");
    chatPassword.type = ConfigurationFieldType::Text;
    chatPassword.scope = ConfigurationFieldScope::CharacterOnly;
    chatPassword.defaultValue = QString();
    chatPassword.maximumUtf8Bytes = 128;

    // Typed-input routing (accepted design 2026-08-13): how a typed line
    // becomes a script run instead of a game command. All three layers
    // are ordinary user settings so they are editable in Configuration
    // Studio or the YAML directly and reload without engine changes.
    ConfigurationFieldSchema scriptPrefix;
    scriptPrefix.id = QStringLiteral("commands.script_prefix");
    scriptPrefix.sectionId = QStringLiteral("commands");
    scriptPrefix.sectionLabel = QStringLiteral("Commands");
    scriptPrefix.sectionOrder = 20;
    scriptPrefix.fieldOrder = 10;
    scriptPrefix.label = QStringLiteral("Script prefix");
    scriptPrefix.helpText = QStringLiteral(
            "Typing this prefix before a name runs that script "
            "(for example .master-train). Leave empty to disable.");
    scriptPrefix.type = ConfigurationFieldType::Text;
    scriptPrefix.scope = ConfigurationFieldScope::GlobalOnly;
    scriptPrefix.defaultValue = QStringLiteral(".");
    scriptPrefix.maximumUtf8Bytes = 8;

    ConfigurationFieldSchema promoted;
    promoted.id = QStringLiteral("commands.promoted");
    promoted.sectionId = QStringLiteral("commands");
    promoted.sectionLabel = QStringLiteral("Commands");
    promoted.sectionOrder = 20;
    promoted.fieldOrder = 20;
    promoted.label = QStringLiteral("Bare commands");
    promoted.helpText = QStringLiteral(
            "Space-separated script names that run without the prefix, "
            "like game commands (default: go2). Pick names the game "
            "will never use; remove a name here if the game ever "
            "claims it.");
    promoted.type = ConfigurationFieldType::Text;
    promoted.scope = ConfigurationFieldScope::GlobalOnly;
    promoted.defaultValue = QStringLiteral("go2");
    promoted.maximumUtf8Bytes = 512;

    ConfigurationFieldSchema aliases;
    aliases.id = QStringLiteral("commands.aliases");
    aliases.sectionId = QStringLiteral("commands");
    aliases.sectionLabel = QStringLiteral("Commands");
    aliases.sectionOrder = 20;
    aliases.fieldOrder = 30;
    aliases.label = QStringLiteral("Bare-word aliases");
    aliases.helpText = QStringLiteral(
            "Semicolon-separated name=expansion pairs. Typing the bare "
            "name runs the full expansion (for example "
            "spot=go2 2030; home=go2 10028).");
    aliases.type = ConfigurationFieldType::Text;
    aliases.scope = ConfigurationFieldScope::GlobalOnly;
    aliases.defaultValue = QString();
    aliases.maximumUtf8Bytes = 4096;

    ConfigurationFieldSchema normalLogging;
    normalLogging.id = QStringLiteral("logging.normal_enabled");
    normalLogging.sectionId = QStringLiteral("logging");
    normalLogging.sectionLabel = QStringLiteral("Logging");
    normalLogging.sectionOrder = 30;
    normalLogging.fieldOrder = 10;
    normalLogging.label = QStringLiteral("Normal plain-text log");
    normalLogging.helpText = QStringLiteral(
        "Record exactly the visible main-window text without timestamps or formatting.");
    normalLogging.type = ConfigurationFieldType::Boolean;
    normalLogging.scope = ConfigurationFieldScope::CharacterOnly;
    normalLogging.defaultValue = true;

    ConfigurationFieldSchema errorLogging;
    errorLogging.id = QStringLiteral("logging.error_enabled");
    errorLogging.sectionId = QStringLiteral("logging");
    errorLogging.sectionLabel = QStringLiteral("Logging");
    errorLogging.sectionOrder = 30;
    errorLogging.fieldOrder = 20;
    errorLogging.label = QStringLiteral("Warning and error snapshots");
    errorLogging.helpText = QStringLiteral(
        "Keep a 64 KB recent-text ring and write separate warning/error snapshots. "
        "The ring is released when this option is off.");
    errorLogging.type = ConfigurationFieldType::Boolean;
    errorLogging.scope = ConfigurationFieldScope::CharacterOnly;
    errorLogging.defaultValue = false;

    ConfigurationFieldSchema debugLogging;
    debugLogging.id = QStringLiteral("logging.debug_enabled");
    debugLogging.sectionId = QStringLiteral("logging");
    debugLogging.sectionLabel = QStringLiteral("Logging");
    debugLogging.sectionOrder = 30;
    debugLogging.fieldOrder = 30;
    debugLogging.label = QStringLiteral("Debug log");
    debugLogging.helpText = QStringLiteral(
        "Full timestamped debug capture: everything shown in the window, every "
        "command sent with its owner, everything received, and command timing "
        "records. The standing diagnosis tool - leave it on. Authentication "
        "payloads are redacted.");
    debugLogging.type = ConfigurationFieldType::Boolean;
    debugLogging.scope = ConfigurationFieldScope::CharacterOnly;
    debugLogging.defaultValue = false;

    // Memory diagnostics (2026-09-01, user directive after the second
    // slow-growth episode): a permanent, Studio-controlled instrument
    // set. Its OWN section — the 2026-08 version rode the debug-logging
    // switch and clobbered the user's logger control; never again.
    ConfigurationFieldSchema memoryHeapWatch;
    memoryHeapWatch.id = QStringLiteral("memory_diagnostics.heap_watch_enabled");
    memoryHeapWatch.sectionId = QStringLiteral("memory-diagnostics");
    memoryHeapWatch.sectionLabel = QStringLiteral("Memory diagnostics");
    memoryHeapWatch.sectionOrder = 35;
    memoryHeapWatch.fieldOrder = 10;
    memoryHeapWatch.label = QStringLiteral("Memory heap watch");
    memoryHeapWatch.helpText = QStringLiteral(
        "Write a per-minute memory ledger to the log directory: process "
        "totals, per-heap live vs committed bytes, window scrollback "
        "sizes, and queue depths. Costs one file line per minute; "
        "separates a real leak from allocator retention without a "
        "special measurement day.");
    memoryHeapWatch.type = ConfigurationFieldType::Boolean;
    memoryHeapWatch.scope = ConfigurationFieldScope::GlobalOnly;
    memoryHeapWatch.defaultValue = true;

    ConfigurationFieldSchema memoryEngineSnapshot;
    memoryEngineSnapshot.id =
        QStringLiteral("memory_diagnostics.engine_snapshot_enabled");
    memoryEngineSnapshot.sectionId = QStringLiteral("memory-diagnostics");
    memoryEngineSnapshot.sectionLabel = QStringLiteral("Memory diagnostics");
    memoryEngineSnapshot.sectionOrder = 35;
    memoryEngineSnapshot.fieldOrder = 20;
    memoryEngineSnapshot.label = QStringLiteral("Engine memory snapshots");
    memoryEngineSnapshot.helpText = QStringLiteral(
        "Append the .memory engine report (per-script Lua heaps, journal, "
        "game-data cache) to the memory ledger automatically each minute - "
        "no typing .memory in every window.");
    memoryEngineSnapshot.type = ConfigurationFieldType::Boolean;
    memoryEngineSnapshot.scope = ConfigurationFieldScope::GlobalOnly;
    memoryEngineSnapshot.defaultValue = true;

    ConfigurationFieldSchema memoryDeepTrace;
    memoryDeepTrace.id = QStringLiteral("memory_diagnostics.deep_trace_enabled");
    memoryDeepTrace.sectionId = QStringLiteral("memory-diagnostics");
    memoryDeepTrace.sectionLabel = QStringLiteral("Memory diagnostics");
    memoryDeepTrace.sectionOrder = 35;
    memoryDeepTrace.fieldOrder = 30;
    memoryDeepTrace.label = QStringLiteral("Deep allocation tracing (heavy)");
    memoryDeepTrace.helpText = QStringLiteral(
        "Record a call stack for every allocation in the process so a "
        "confirmed leak can be attributed to the exact code. WARNING: "
        "costs real CPU (~3x) - turn on only for a measurement session, "
        "then turn it off. Takes effect at the next GrayDR start; while "
        "on, the memory ledger includes the top unfreed call sites and "
        "scripts automatically get triple the engine time allowance so "
        "measurement overhead does not trip the runaway-script guard.");
    memoryDeepTrace.type = ConfigurationFieldType::Boolean;
    memoryDeepTrace.scope = ConfigurationFieldScope::GlobalOnly;
    memoryDeepTrace.defaultValue = false;

    ConfigurationFieldSchema loggingDirectory;
    loggingDirectory.id = QStringLiteral("logging.directory");
    loggingDirectory.sectionId = QStringLiteral("logging");
    loggingDirectory.sectionLabel = QStringLiteral("Logging");
    loggingDirectory.sectionOrder = 30;
    loggingDirectory.fieldOrder = 40;
    loggingDirectory.label = QStringLiteral("Log directory");
    loggingDirectory.helpText = QStringLiteral(
        "Leave blank for the shared profile logs directory, or choose another folder. "
        "Relative paths are resolved beside engine.yaml.");
    loggingDirectory.type = ConfigurationFieldType::Text;
    loggingDirectory.scope = ConfigurationFieldScope::CharacterOnly;
    loggingDirectory.defaultValue = QString();
    loggingDirectory.maximumUtf8Bytes = 1024;

    QList<ConfigurationFieldSchema> activityFields = {
        integerField(QStringLiteral("safe_room"), 10,
                     QStringLiteral("Safe room"),
                     QStringLiteral("Character-wide GrayDR room UID used whenever a script or Master Train entry refers to safe_room."),
                     0, 0, 999999999),
        textField(QStringLiteral("activities.pouch_adjective"), 100,
                  QStringLiteral("Appraisal pouch adjective"),
                  QStringLiteral("Leave blank to make pouch-appraisal a clean no-op.")),
        textField(QStringLiteral("activities.pouch_noun"), 110,
                  QStringLiteral("Appraisal pouch noun"),
                  QStringLiteral("Normally pouch."), QStringLiteral("pouch")),
        textField(QStringLiteral("activities.pouch_source"), 120,
                  QStringLiteral("Appraisal pouch source"),
                  QStringLiteral("Container holding unappraised training pouches.")),
        textField(QStringLiteral("activities.pouch_processed"), 130,
                  QStringLiteral("Appraisal pouch staging"),
                  QStringLiteral("Temporary container that prevents appraising the same pouch twice.")),

        // A list since 2026-11-05 (Brachius): burgle goes to the closest one.
        // A saved single room becomes a list of one in migrateLegacyScopes.
        [&integerField]() {
            ConfigurationFieldSchema field = integerField(
                QStringLiteral("activities.burgle_room"), 200,
                QStringLiteral("Burgle rooms"),
                QStringLiteral("Rooms where BURGLE can be started. List one or more; burgle goes to whichever is closest."),
                0, 0, 999999999);
            QJsonObject room;
            room.insert(QStringLiteral("type"), QStringLiteral("integer"));
            room.insert(QStringLiteral("minimum"), 1);
            room.insert(QStringLiteral("refers"), QStringLiteral("room"));
            field.valueSchema.insert(QStringLiteral("type"), QStringLiteral("array"));
            field.valueSchema.insert(QStringLiteral("label"), field.label);
            field.valueSchema.insert(QStringLiteral("items"), room);
            field.type = ConfigurationFieldType::Structured;
            field.defaultValue = QVariantList();
            field.minimum = 0;
            field.maximum = 0;
            return field;
        }(),
        textField(QStringLiteral("activities.burgle_entry"), 210,
                  QStringLiteral("Burgle entry method"),
                  QStringLiteral("lockpick, rope, cycle, prioritylockpick, or priorityrope."),
                  QStringLiteral("prioritylockpick")),
        booleanField(QStringLiteral("activities.burgle_use_lockpick_ring"), 225,
                     QStringLiteral("Use lockpick ring for Burgle"),
                     QStringLiteral("Use the configured worn lockpick ring for lockpick entry. Turn off to retrieve a loose lockpick instead."),
                     true),
        textField(QStringLiteral("activities.burgle_rope_adjective"), 230,
                  QStringLiteral("Burgle rope adjective"),
                  QStringLiteral("Adjective used for rope entry."), QStringLiteral("heavy")),
        textField(QStringLiteral("activities.burgle_loot_container"), 240,
                  QStringLiteral("Burgle loot container"),
                  QStringLiteral("Container used before leaving the burgled home.")),
        textField(QStringLiteral("activities.burgle_loot_action"), 250,
                  QStringLiteral("Burgle loot action"),
                  QStringLiteral("pawn, keep, drop, bin, or trashcan."), QStringLiteral("pawn")),
        integerField(QStringLiteral("activities.burgle_max_searches"), 260,
                     QStringLiteral("Burgle maximum searches"),
                     QStringLiteral("Maximum SEARCH commands per caper."),
                     2, 0, 20),
        integerField(QStringLiteral("activities.burgle_max_priority_mindstate"), 265,
                     QStringLiteral("Burgle priority mindstate"),
                     QStringLiteral("Priority entry methods favor their named skill through this mindstate."),
                     26, 0, 34),
        booleanField(QStringLiteral("activities.burgle_safe_mode"), 270,
                     QStringLiteral("Burgle safe mode"),
                     QStringLiteral("Stop searching immediately when warning footsteps are heard."),
                     true),
        booleanField(QStringLiteral("activities.burgle_retry"), 272,
                     QStringLiteral("Retry empty Burgle searches"),
                     QStringLiteral("Retry a room search that did not produce loot, within the search limit."),
                     false),
        booleanField(QStringLiteral("activities.burgle_stealth_inside"), 274,
                     QStringLiteral("Use stealth inside Burgle homes"),
                     QStringLiteral("Re-hide before each search and sneak while advancing through the home."),
                     true),
        textField(QStringLiteral("activities.burgle_room_blacklist"), 280,
                  QStringLiteral("Burgle room blacklist"),
                  QStringLiteral("Semicolon-separated room names not to search."),
                  QStringLiteral("Kitchen"), 1024),
        textField(QStringLiteral("activities.burgle_item_whitelist"), 290,
                  QStringLiteral("Burgle keep list"),
                  QStringLiteral("Semicolon-separated loot descriptions always kept."),
                  QStringLiteral("memory orb; jewelry box; keepsake box"), 2048),
        textField(QStringLiteral("activities.burgle_prioritize_rooms"), 292,
                  QStringLiteral("Burgle priority rooms"),
                  QStringLiteral("Semicolon-separated, case-sensitive room names to search first."),
                  QString(), 1024),
        textField(QStringLiteral("activities.burgle_room_priority_type"), 294,
                  QStringLiteral("Burgle room priority order"),
                  QStringLiteral("any uses discovery order; inorder uses the configured order."),
                  QStringLiteral("any")),
        integerField(QStringLiteral("activities.burgle_pawn_room"), 296,
                     QStringLiteral("Burgle pawnshop room override"),
                     QStringLiteral("Optional native GrayDR destination used when Burgle loot action is pawn. Leave blank or 0 to use the closest pawnshop."),
                     0, 0, 999999999),
        integerField(QStringLiteral("activities.burgle_bin_room"), 297,
                     QStringLiteral("Burgle thief-bin room override"),
                     QStringLiteral("Optional native GrayDR destination used when Burgle loot action is bin. Leave blank or 0 to use the current service area's thief bin; only a live Thief can use it."),
                     0, 0, 999999999),
        textField(QStringLiteral("activities.burgle_worn_trashcan"), 299,
                  QStringLiteral("Burgle worn trashcan"),
                  QStringLiteral("Worn trash container used by the trashcan loot action.")),
        textField(QStringLiteral("activities.burgle_worn_trashcan_verb"), 300,
                  QStringLiteral("Burgle trashcan activation verb"),
                  QStringLiteral("Required for trashcan loot; applied twice after placing loot in the worn trashcan.")),

        booleanField(QStringLiteral("activities.sell_bundle"), 300,
                     QStringLiteral("Sell skin bundle"),
                     QStringLiteral("Sell a nonempty worn bundle at the configured town tannery."),
                     true),
        booleanField(QStringLiteral("activities.sell_gem_pouch"), 310,
                     QStringLiteral("Sell loose gem-pouch contents"),
                     QStringLiteral("Open the configured hunting pouch and sell each gem."),
                     false),
        textField(QStringLiteral("activities.spare_pouch_container"), 330,
                  QStringLiteral("Spare gem-pouch container"),
                  QStringLiteral("Container stocked with replacement hunting pouches.")),
        integerField(QStringLiteral("activities.spare_pouch_target"), 340,
                     QStringLiteral("Spare gem-pouch target"),
                     QStringLiteral("Number of spare hunting pouches to keep."),
                     5, 0, 50),
        integerField(QStringLiteral("activities.keep_platinum"), 350,
                     QStringLiteral("Platinum kept after selling"),
                     QStringLiteral("Local platinum left on hand after exchange and banking."),
                     20, 0, 100000),

        textField(QStringLiteral("activities.performance_instrument"), 400,
                  QStringLiteral("Performance worn instrument"),
                  QStringLiteral("Instrument played while worn; normally zills."),
                  QStringLiteral("zills")),
        textField(QStringLiteral("activities.performance_cleaning_cloth"), 420,
                  QStringLiteral("Performance cleaning cloth"),
                  QStringLiteral("Cloth used when the instrument reports dirt or moisture."),
                  QStringLiteral("chamois cloth")),
        integerField(QStringLiteral("activities.performance_goal"), 430,
                     QStringLiteral("Performance mindstate goal"),
                     QStringLiteral("Standalone default; a numeric script argument overrides it."),
                     31, 1, 34),

        textField(QStringLiteral("activities.athletics_route"), 500,
                  QStringLiteral("Athletics route"),
                  QStringLiteral("auto, wyvern, xalas, undergondola, or cliffs."),
                  QStringLiteral("auto")),
        textField(QStringLiteral("activities.athletics_held_items"), 510,
                  QStringLiteral("Athletics held items"),
                  QStringLiteral("Semicolon-separated items retrieved for Athletics and stowed afterward."),
                  QString(), 1024),

        integerField(QStringLiteral("activities.pick_room"), 600,
                     QStringLiteral("Picking room"),
                     QStringLiteral("Native GrayDR room UID where Pick opens boxes. Leave 0 to stay in the current room."),
                     0, 0, 999999999),
        textField(QStringLiteral("activities.pick_box_sources"), 610,
                  QStringLiteral("Picking box sources"),
                  QStringLiteral("Semicolon-separated exact containers Pick searches for live boxes. Leave blank when another configured box source supplies them."),
                  QString(), 1024),
        // pick_hindering_gear removed 2026-09-11: Pick takes off the
        // standard gear set for lock work; nothing is flagged or listed.
        // One lockpick holder for every script that picks (Brachius
        // 2026-10-04): burgle and locksmithing read this same field.
        textField(QStringLiteral("activities.pick_lockpick_container"), 630,
                  QStringLiteral("Lockpick holder"),
                  QStringLiteral("Exact worn lockpick ring, stacker or loose-lockpick container. Pick appraises and refills it; Burgle and Locksmithing take their lockpicks from it. Leave blank only when the character does not use one.")),
        textField(QStringLiteral("activities.pick_box_pouch_adjective"), 640,
                  QStringLiteral("Box-picking gem pouch adjective"),
                  QStringLiteral("Adjective of the financed-gemshop pouch dedicated to loot from opened boxes. Pick treats its noun as the fixed word pouch.")),
        textField(QStringLiteral("activities.pick_full_pouch_container"), 650,
                  QStringLiteral("Full box-pouch container"),
                  QStringLiteral("Exact container receiving tied full box-picking pouches. Leave blank to use ordinary stowing behavior.")),
        textField(QStringLiteral("activities.pick_spare_pouch_container"), 660,
                  QStringLiteral("Spare box-pouch container"),
                  QStringLiteral("Exact container holding spare box-picking pouches before Pick buys another at the closest financed gemshop. Leave blank when no spares are stored.")),
        // Free-to-play characters can wear only one gem pouch (Matza,
        // 2026-09-10): Pick takes the hunting pouch off for the run and
        // wears the box pouch instead, then swaps back. The off-duty
        // pouch must NOT sit in the full-pouch container, or the handoff
        // counts it as a full pouch and fires early.
        booleanField(QStringLiteral("activities.pick_swap_worn_pouch"), 662,
                     QStringLiteral("Swap the worn pouch for picking"),
                     QStringLiteral("Yes when the character can wear only one gem pouch: Pick removes the worn hunting pouch, wears the box-picking pouch for the run, and puts the hunting pouch back on afterward."),
                     false),
        textField(QStringLiteral("activities.pick_offduty_pouch_container"), 664,
                  QStringLiteral("Off-duty pouch container"),
                  QStringLiteral("Container that holds whichever pouch is not being worn during the swap (hunting pouch while picking, box pouch while hunting). Use a container the handoff never counts, not the full-pouch container.")),
        integerField(QStringLiteral("activities.pick_too_hard_threshold"), 670,
                     QStringLiteral("Trap too-hard threshold"),
                     QStringLiteral("Trap difficulty 0-16 at which the box is discarded; 99 means never discard for difficulty."),
                     10, 0, 99),
        booleanField(QStringLiteral("activities.pick_stop_on_mindlock"), 685,
                     QStringLiteral("Stop picking on mind lock"),
                     QStringLiteral("Stop between boxes when Locksmithing reaches mind lock."),
                     true),
        textField(QStringLiteral("activities.pick_keep_nouns"), 690,
                  QStringLiteral("Additional box loot to keep"),
                  QStringLiteral("Semicolon-separated descriptions preserved after bulk gem filling."),
                  QString(), 2048),
        booleanField(QStringLiteral("activities.pick_debug"), 710,
                     QStringLiteral("Picking debug output"),
                     QStringLiteral("Print extra picking decisions while troubleshooting."),
                     false)
    };

    const auto placeFields = [](QList<ConfigurationFieldSchema> *items,
                                const QStringList &ids,
                                const QString &sectionId,
                                const QString &sectionLabel,
                                int sectionOrder) {
        for (ConfigurationFieldSchema &field : *items) {
            if (!ids.contains(field.id)) continue;
            field.sectionId = sectionId;
            field.sectionLabel = sectionLabel;
            field.sectionOrder = sectionOrder;
        }
    };
    // Configuration check tag: the safe room must be a room on the map.
    for (ConfigurationFieldSchema &field : activityFields)
        if (field.id == QStringLiteral("safe_room"))
            field.refers = QStringLiteral("room");
    placeFields(&activityFields, {QStringLiteral("safe_room")},
                QStringLiteral("character"), QStringLiteral("Character"), 10);
    placeFields(&activityFields, {
        QStringLiteral("activities.pouch_adjective"),
        QStringLiteral("activities.pouch_noun"),
        QStringLiteral("activities.pouch_source"),
        QStringLiteral("activities.pouch_processed"),
        QStringLiteral("activities.pick_box_pouch_adjective"),
        QStringLiteral("activities.spare_pouch_container"),
        QStringLiteral("activities.spare_pouch_target")},
        QStringLiteral("gem-pouches"), QStringLiteral("Gem Pouches"), 130);
    QStringList burgleIds;
    QStringList pickIds;
    for (const ConfigurationFieldSchema &field : activityFields) {
        if (field.id.startsWith(QStringLiteral("activities.burgle_")))
            burgleIds.append(field.id);
        if (field.id.startsWith(QStringLiteral("activities.pick_"))
                && field.id != QStringLiteral(
                    "activities.pick_box_pouch_adjective"))
            pickIds.append(field.id);
    }
    placeFields(&activityFields, burgleIds, QStringLiteral("burgle"),
                QStringLiteral("Burgle"), 150);
    placeFields(&activityFields, pickIds, QStringLiteral("locksmithing"),
                QStringLiteral("Locksmithing"), 140);
    placeFields(&activityFields, {
        QStringLiteral("activities.sell_bundle")},
        QStringLiteral("skinning"), QStringLiteral("Skinning"), 160);
    placeFields(&activityFields, {
        QStringLiteral("activities.sell_gem_pouch"),
        QStringLiteral("activities.keep_platinum")},
        QStringLiteral("loot"), QStringLiteral("Loot"), 120);
    placeFields(&activityFields, {
        QStringLiteral("activities.performance_instrument"),
        QStringLiteral("activities.performance_cleaning_cloth"),
        QStringLiteral("activities.performance_goal")},
        QStringLiteral("performance"), QStringLiteral("Performance"), 190);
    placeFields(&activityFields, {
        QStringLiteral("activities.athletics_route"),
        QStringLiteral("activities.athletics_held_items")},
        QStringLiteral("athletics"), QStringLiteral("Athletics"), 170);

    QList<ConfigurationFieldSchema> f2pFields = {
        textField(QStringLiteral("activities.f2p_banker_name"), 10,
                  QStringLiteral("Banker character"),
                  QStringLiteral("Character running .sell-loot vault for this F2P client.")),
        integerField(QStringLiteral("activities.f2p_banker_room"), 20,
                     QStringLiteral("Banker room"),
                     QStringLiteral("Native GrayDR room where F2P clients meet the banker."),
                     0, 0, 999999999),
        textField(QStringLiteral("activities.f2p_vault_clients"), 30,
                  QStringLiteral("Authorized vault clients"),
                  QStringLiteral("Semicolon-separated F2P characters served in rotation."),
                  QString(), 2048),
        integerField(QStringLiteral("activities.f2p_return_platinum"), 40,
                     QStringLiteral("Vault platinum return"),
                     QStringLiteral("Platinum returned to each F2P client after banking."),
                     10, 1, 100000),
        booleanField(QStringLiteral("activities.f2p_idle_outdoorsmanship"), 50,
                     QStringLiteral("Train Outdoorsmanship while idle"),
                     QStringLiteral("The standalone vault collects rocks only while no client is active."),
                     true)
    };
    for (ConfigurationFieldSchema &field : f2pFields) {
        field.sectionId = QStringLiteral("f2p-banking");
        field.sectionLabel = QStringLiteral("F2P Banking");
        field.sectionOrder = 125;
    }

    QList<ConfigurationFieldSchema> fields = {
        homeTown, trashBinRoom, trashBinName, subscriptionTier,
        printExperienceGains,
        typeahead, citizenship,
        thiefPassword, autoReconnect, reconnectGrace, reconnectAttempts,
        reconnectsPerHour,
        chatAtStartup, chatPassword,
        scriptPrefix, promoted, aliases,
        normalLogging, errorLogging, debugLogging, loggingDirectory,
        memoryHeapWatch, memoryEngineSnapshot, memoryDeepTrace
    };
    fields.append(activityFields);
    fields.append(f2pFields);
    return fields;
}

QList<ConfigurationFieldSchema> userConfigurationSchema(
        const QString &metadataPath, QString *error) {
    return userConfigurationSchema(metadataPath, QString(), error);
}

QList<ConfigurationFieldSchema> userConfigurationSchema(
        const QString &metadataPath, const QString &scriptsDirectory,
        QString *error) {
    if (error) error->clear();
    QList<ConfigurationFieldSchema> fields = builtInUserConfigurationSchema();
    QFile file(metadataPath);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            if (error) *error = file.errorString();
            return fields;
        }
        const UserYamlParseResult parsed = UserYamlAdapter::parse(
                file.readAll(), metadataPath);
        if (!parsed.ok) {
            if (error) *error = parsed.diagnostic.message;
            return fields;
        }
        const QJsonValue version = parsed.document.value(
                QStringLiteral("schema_version"));
        if (!version.isDouble() || version.toInt() != 1) {
            if (error) *error = QStringLiteral(
                    "configuration-studio metadata needs schema_version: 1");
            return fields;
        }
        if (!appendMetadataFields(parsed.document, QJsonObject(), &fields, error))
            return builtInUserConfigurationSchema();
    }

    if (!scriptsDirectory.isEmpty()) {
        QStringList manifests;
        QDirIterator iterator(scriptsDirectory,
                QStringList() << QStringLiteral("*.manifest.yaml"),
                QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (iterator.hasNext()) manifests.append(iterator.next());
        manifests.sort(Qt::CaseInsensitive);
        for (const QString &manifest : manifests) {
            if (!appendManifest(manifest, &fields, error))
                return fields;
        }
    }
    return fields;
}

} // namespace GrayEngine
