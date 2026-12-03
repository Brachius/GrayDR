#include "spellpackbuilder.h"

#include "useryamladapter.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>

namespace GrayEngine {

const int SpellPackBuilder::SchemaVersion;

namespace {

const int kMaximumSpellRecords = 4096;
const int kMaximumFieldUtf8Bytes = 4096;
const int kMaximumActionsPerPhase = 64;
const int kMaximumMatchesPerAction = 128;
const int kMaximumStats = 64;

struct OptionalString {
    bool present = false;
    QString value;
};

struct OptionalInteger {
    bool present = false;
    bool nullValue = false;
    int value = 0;
};

struct OptionalBoolean {
    bool present = false;
    bool value = false;
};

struct SpellAction {
    QString message;
    QStringList matches;
};

struct SourceSpell {
    QString name;
    QString nameKey;
    int sortOrdinal = -1;
    OptionalString abbreviation;
    OptionalString skill;
    OptionalString manaType;
    OptionalString preparation;
    OptionalString guild;
    OptionalString castMessage;
    OptionalString expireMessage;
    OptionalInteger baseMana;
    OptionalInteger minimumMana;
    OptionalInteger maximumMana;
    OptionalInteger minimumRank;
    OptionalInteger maximumRank;
    OptionalInteger preparationTime;
    OptionalInteger recast;
    OptionalInteger starlightThreshold;
    OptionalBoolean harmless;
    OptionalBoolean ritual;
    OptionalBoolean cyclic;
    OptionalBoolean anyCelestialObject;
    OptionalBoolean brightCelestialObject;
    OptionalBoolean heavy;
    OptionalBoolean invisibility;
    OptionalBoolean metamagic;
    OptionalBoolean moon;
    OptionalBoolean night;
    OptionalBoolean skipRetreat;
    OptionalBoolean triggersJustice;
    OptionalBoolean useStealth;
    QList<SpellAction> before;
    QList<SpellAction> after;
    QStringList stats;
};

struct SourceConversionResult {
    bool ok = false;
    SpellPackError error = SpellPackError::InvalidSource;
    QString diagnostic;
    QList<SourceSpell> spells;
};

QString boundedDiagnostic(const QString &message) {
    const QString clean = message.simplified();
    return clean.size() <= 320 ? clean : clean.left(317) + QStringLiteral("...");
}

QString recordField(const QString &spellName, const QString &field) {
    return QStringLiteral("spell %1 field %2").arg(spellName, field);
}

bool validBoundedText(const QString &value, bool allowEmpty = false) {
    if ((!allowEmpty && value.isEmpty()) || value != value.trimmed())
        return false;
    return value.toUtf8().size() <= kMaximumFieldUtf8Bytes &&
            !value.contains(QChar::Null);
}

bool readOptionalString(const QJsonObject &object,
                        const QString &key,
                        const QString &spellName,
                        OptionalString *output,
                        QString *diagnostic,
                        bool allowNull = false) {
    if (!object.contains(key))
        return true;
    const QJsonValue value = object.value(key);
    if (value.isNull() && allowNull) {
        output->present = true;
        output->value.clear();
        return true;
    }
    if (!value.isString() || !validBoundedText(value.toString())) {
        *diagnostic = recordField(spellName, key) +
                QStringLiteral(" must be a bounded, trimmed string");
        return false;
    }
    output->present = true;
    output->value = value.toString();
    return true;
}

bool readOptionalInteger(const QJsonObject &object,
                         const QString &key,
                         const QString &spellName,
                         OptionalInteger *output,
                         QString *diagnostic,
                         bool allowNull = false,
                         int minimumValue = 0) {
    if (!object.contains(key))
        return true;
    const QJsonValue value = object.value(key);
    if (value.isNull() && allowNull) {
        output->present = true;
        output->nullValue = true;
        return true;
    }
    if (!value.isDouble()) {
        *diagnostic = recordField(spellName, key) +
                QStringLiteral(" must be an integer");
        return false;
    }
    const double number = value.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number ||
            number < minimumValue || number > 1000000) {
        *diagnostic = recordField(spellName, key) +
                QStringLiteral(" must be an integer between %1 and 1000000")
                .arg(minimumValue);
        return false;
    }
    output->present = true;
    output->value = static_cast<int>(number);
    return true;
}

bool readOptionalBoolean(const QJsonObject &object,
                         const QString &key,
                         const QString &spellName,
                         OptionalBoolean *output,
                         QString *diagnostic) {
    if (!object.contains(key))
        return true;
    const QJsonValue value = object.value(key);
    if (!value.isBool()) {
        *diagnostic = recordField(spellName, key) +
                QStringLiteral(" must be true or false");
        return false;
    }
    output->present = true;
    output->value = value.toBool();
    return true;
}

bool readActions(const QJsonObject &object,
                 const QString &phase,
                 const QString &spellName,
                 QList<SpellAction> *output,
                 QString *diagnostic) {
    if (!object.contains(phase))
        return true;
    const QJsonValue value = object.value(phase);
    if (!value.isArray() || value.toArray().size() > kMaximumActionsPerPhase) {
        *diagnostic = recordField(spellName, phase) +
                QStringLiteral(" must be a bounded action sequence");
        return false;
    }
    const QSet<QString> allowed = {
        QStringLiteral("message"), QStringLiteral("matches")
    };
    const QJsonArray actions = value.toArray();
    for (int actionIndex = 0; actionIndex < actions.size(); ++actionIndex) {
        if (!actions.at(actionIndex).isObject()) {
            *diagnostic = recordField(spellName, phase) +
                    QStringLiteral(" contains a non-object action");
            return false;
        }
        const QJsonObject actionObject = actions.at(actionIndex).toObject();
        for (auto it = actionObject.constBegin(); it != actionObject.constEnd(); ++it) {
            if (!allowed.contains(it.key())) {
                *diagnostic = recordField(spellName, phase) +
                        QStringLiteral(" contains unknown action field %1").arg(it.key());
                return false;
            }
        }
        if (!actionObject.value(QStringLiteral("message")).isString() ||
                !validBoundedText(actionObject.value(QStringLiteral("message")).toString())) {
            *diagnostic = recordField(spellName, phase) +
                    QStringLiteral(" action message must be a bounded, trimmed string");
            return false;
        }
        SpellAction action;
        action.message = actionObject.value(QStringLiteral("message")).toString();
        if (actionObject.contains(QStringLiteral("matches"))) {
            const QJsonValue matchesValue = actionObject.value(QStringLiteral("matches"));
            if (!matchesValue.isArray() ||
                    matchesValue.toArray().size() > kMaximumMatchesPerAction) {
                *diagnostic = recordField(spellName, phase) +
                        QStringLiteral(" action matches must be a bounded string sequence");
                return false;
            }
            const QJsonArray matches = matchesValue.toArray();
            for (const QJsonValue &match : matches) {
                if (!match.isString() || !validBoundedText(match.toString())) {
                    *diagnostic = recordField(spellName, phase) +
                            QStringLiteral(" contains an invalid action match");
                    return false;
                }
                action.matches.append(match.toString());
            }
        }
        output->append(action);
    }
    return true;
}

bool readStats(const QJsonObject &object,
               const QString &spellName,
               QStringList *output,
               QString *diagnostic) {
    if (!object.contains(QStringLiteral("stats")))
        return true;
    const QJsonValue value = object.value(QStringLiteral("stats"));
    if (!value.isArray() || value.toArray().size() > kMaximumStats) {
        *diagnostic = recordField(spellName, QStringLiteral("stats")) +
                QStringLiteral(" must be a bounded string sequence");
        return false;
    }
    for (const QJsonValue &stat : value.toArray()) {
        if (!stat.isString() || !validBoundedText(stat.toString())) {
            *diagnostic = recordField(spellName, QStringLiteral("stats")) +
                    QStringLiteral(" contains an invalid value");
            return false;
        }
        output->append(stat.toString());
    }
    return true;
}

// Crafting recipes (base-recipes.yaml crafting_recipes array). Unlike the
// strict spell allowlist, unknown recipe fields are IGNORED: the community
// yaml carries many per-recipe annotations the runtime never reads, and a
// new upstream field must not break pack builds.
struct SourceRecipe {
    QString name;
    QString nameKey;
    int sortOrdinal = -1;
    QString noun;
    QString type;
    QString typeKey;
    int chapter = -1;
    int volume = -1;
    QString material;
    bool workOrder = false;
    QStringList parts;
    QString herb1;
    int herb1Stock = -1;
    QString herb2;
    int herb2Stock = -1;
    QString container;
    int item = -1;
    int enchantStock1 = -1;
    QString enchantStockName1;
    int enchantStock2 = -1;
    QString enchantStockName2;
    int enchantStock3 = -1;
    QString enchantStockName3;
    int enchantStock4 = -1;
    QString enchantStockName4;
};

struct RecipeConversionResult {
    bool ok = false;
    SpellPackError error = SpellPackError::InvalidSource;
    QString diagnostic;
    QList<SourceRecipe> recipes;
};

// Community recipe data carries occasional wrong-typed values (live find
// 2026-08-18: record 870 has noun: 6). A wrong-typed OPTIONAL field is
// ignored — the record survives without it, matching how consumers cope —
// while oversized/hostile values still fail the build.
bool readRecipeString(const QJsonObject &object, const QString &key,
                      QString *output) {
    const QJsonValue value = object.value(key);
    if (!value.isString())
        return true;
    const QString text = value.toString().trimmed();
    if (text.toUtf8().size() > kMaximumFieldUtf8Bytes ||
            text.contains(QChar::Null))
        return false;
    *output = text;
    return true;
}

bool readRecipeInteger(const QJsonObject &object, const QString &key,
                       int *output) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble())
        return true;
    const double number = value.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number ||
            number < 0 || number > 1000000)
        return false;
    *output = static_cast<int>(number);
    return true;
}

RecipeConversionResult convertRecipesSource(const QByteArray &source,
                                            const QString &sourceName) {
    RecipeConversionResult result;
    UserYamlLimits limits;
    limits.maximumSourceBytes = 8 * 1024 * 1024;
    limits.maximumDepth = 64;
    limits.maximumNodes = 400000;
    limits.maximumResolvedNodes = 500000;
    limits.maximumKeyBytes = 4096;
    limits.maximumScalarBytes = 1024 * 1024;
    limits.maximumParserBytes = 128 * 1024 * 1024;
    const UserYamlParseResult parsed =
            UserYamlAdapter::parse(source, sourceName, limits);
    if (!parsed.ok) {
        result.diagnostic = boundedDiagnostic(parsed.diagnostic.message);
        return result;
    }
    const QJsonValue recipesValue =
            parsed.document.value(QStringLiteral("crafting_recipes"));
    if (!recipesValue.isArray()) {
        result.diagnostic = QStringLiteral("crafting_recipes must be a list");
        return result;
    }
    const QJsonArray recipes = recipesValue.toArray();
    if (recipes.isEmpty() || recipes.size() > kMaximumSpellRecords) {
        result.diagnostic =
                QStringLiteral("crafting_recipes record count is outside bounds");
        return result;
    }
    int ordinal = 0;
    for (const QJsonValue &entry : recipes) {
        if (!entry.isObject()) {
            result.diagnostic = QStringLiteral("recipe records must be mappings");
            return result;
        }
        const QJsonObject object = entry.toObject();
        SourceRecipe recipe;
        recipe.sortOrdinal = ordinal;
        bool fieldsOk = readRecipeString(object, QStringLiteral("name"), &recipe.name);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("noun"), &recipe.noun);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("type"), &recipe.type);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("chapter"), &recipe.chapter);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("volume"), &recipe.volume);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("material"), &recipe.material);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("herb1"), &recipe.herb1);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("herb1_stock"), &recipe.herb1Stock);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("herb2"), &recipe.herb2);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("herb2_stock"), &recipe.herb2Stock);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("container"), &recipe.container);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("item"), &recipe.item);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("enchant_stock1"), &recipe.enchantStock1);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("enchant_stock1_name"), &recipe.enchantStockName1);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("enchant_stock2"), &recipe.enchantStock2);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("enchant_stock2_name"), &recipe.enchantStockName2);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("enchant_stock3"), &recipe.enchantStock3);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("enchant_stock3_name"), &recipe.enchantStockName3);
        fieldsOk = fieldsOk && readRecipeInteger(object, QStringLiteral("enchant_stock4"), &recipe.enchantStock4);
        fieldsOk = fieldsOk && readRecipeString(object, QStringLiteral("enchant_stock4_name"), &recipe.enchantStockName4);
        if (!fieldsOk || recipe.name.isEmpty()) {
            result.diagnostic = QStringLiteral(
                    "recipe %1 has an invalid known field or no name")
                    .arg(ordinal);
            return result;
        }
        recipe.nameKey = recipe.name.toCaseFolded();
        recipe.typeKey = recipe.type.toCaseFolded();
        const QJsonValue workOrder = object.value(QStringLiteral("work_order"));
        recipe.workOrder = workOrder.isBool() && workOrder.toBool();
        const QJsonValue parts = object.value(QStringLiteral("part"));
        if (parts.isArray()) {
            for (const QJsonValue &part : parts.toArray()) {
                if (!part.isString())
                    continue;
                const QString text = part.toString().trimmed();
                if (text.isEmpty() || text.contains(QLatin1Char(';')) ||
                        text.toUtf8().size() > 128 ||
                        recipe.parts.size() >= 16) {
                    result.diagnostic = QStringLiteral(
                            "recipe %1 has an invalid part list").arg(recipe.name);
                    return result;
                }
                recipe.parts.append(text);
            }
        }
        result.recipes.append(recipe);
        ++ordinal;
    }
    result.ok = true;
    result.error = SpellPackError::None;
    return result;
}

SourceConversionResult convertSource(const QByteArray &source,
                                     const QString &sourceName) {
    SourceConversionResult result;
    UserYamlLimits limits;
    limits.maximumSourceBytes = 4 * 1024 * 1024;
    limits.maximumDepth = 64;
    limits.maximumNodes = 200000;
    limits.maximumResolvedNodes = 250000;
    limits.maximumKeyBytes = 4096;
    limits.maximumScalarBytes = 1024 * 1024;
    limits.maximumParserBytes = 64 * 1024 * 1024;
    const UserYamlParseResult parsed = UserYamlAdapter::parse(source, sourceName, limits);
    if (!parsed.ok) {
        result.diagnostic = boundedDiagnostic(parsed.diagnostic.message);
        return result;
    }

    const QJsonValue spellDataValue = parsed.document.value(QStringLiteral("spell_data"));
    if (!spellDataValue.isObject()) {
        result.diagnostic = QStringLiteral("spell_data must be a mapping");
        return result;
    }
    const QJsonObject spellData = spellDataValue.toObject();
    if (spellData.isEmpty() || spellData.size() > kMaximumSpellRecords) {
        result.diagnostic = QStringLiteral("spell_data record count is outside bounds");
        return result;
    }

    const QSet<QString> allowedFields = {
        QStringLiteral("Skill"), QStringLiteral("abbrev"),
        QStringLiteral("after"), QStringLiteral("any_celestial_object"),
        QStringLiteral("before"), QStringLiteral("bright_celestial_object"),
        QStringLiteral("cast"), QStringLiteral("cyclic"),
        QStringLiteral("expire"), QStringLiteral("guild"),
        QStringLiteral("harmless"), QStringLiteral("heavy"),
        QStringLiteral("invisibility"), QStringLiteral("mana"),
        QStringLiteral("mana_type"), QStringLiteral("maxmana"),
        QStringLiteral("maxrank"), QStringLiteral("metamagic"),
        QStringLiteral("minmana"), QStringLiteral("minrank"),
        QStringLiteral("moon"), QStringLiteral("night"),
        QStringLiteral("prep"), QStringLiteral("prep_time"),
        QStringLiteral("recast"), QStringLiteral("ritual"),
        QStringLiteral("skill"), QStringLiteral("skip_retreat"),
        QStringLiteral("starlight_threshold"), QStringLiteral("stats"),
        QStringLiteral("triggers_justice"), QStringLiteral("use_stealth")
    };
    QSet<QString> nameKeys;
    QSet<QString> abbreviationKeys;
    QStringList names = spellData.keys();
    std::sort(names.begin(), names.end(), [](const QString &left,
                                             const QString &right) {
        const int folded = QString::compare(left, right, Qt::CaseInsensitive);
        return folded == 0
                ? QString::compare(left, right, Qt::CaseSensitive) < 0
                : folded < 0;
    });
    for (const QString &name : names) {
        if (!validBoundedText(name)) {
            result.diagnostic = QStringLiteral("spell name must be a bounded, trimmed string");
            return result;
        }
        const QString nameKey = name.toCaseFolded();
        if (nameKeys.contains(nameKey)) {
            result.error = SpellPackError::DuplicateRecord;
            result.diagnostic = QStringLiteral("duplicate spell name: %1").arg(name);
            return result;
        }
        nameKeys.insert(nameKey);
        const QJsonValue recordValue = spellData.value(name);
        if (!recordValue.isObject()) {
            result.diagnostic = QStringLiteral("spell %1 must be a mapping").arg(name);
            return result;
        }
        const QJsonObject object = recordValue.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            if (!allowedFields.contains(it.key())) {
                result.diagnostic = QStringLiteral("spell %1 has unknown field %2")
                        .arg(name, it.key());
                return result;
            }
        }
        if (object.contains(QStringLiteral("Skill")) &&
                object.contains(QStringLiteral("skill"))) {
            result.diagnostic = QStringLiteral(
                    "spell %1 defines both Skill and skill").arg(name);
            return result;
        }

        SourceSpell spell;
        spell.name = name;
        spell.nameKey = nameKey;
        spell.sortOrdinal = result.spells.size();
        QString diagnostic;
        if (!readOptionalString(object, QStringLiteral("abbrev"), name,
                                &spell.abbreviation, &diagnostic) ||
                !readOptionalString(object,
                                    object.contains(QStringLiteral("skill"))
                                            ? QStringLiteral("skill")
                                            : QStringLiteral("Skill"),
                                    name, &spell.skill, &diagnostic) ||
                !readOptionalString(object, QStringLiteral("mana_type"), name,
                                    &spell.manaType, &diagnostic) ||
                !readOptionalString(object, QStringLiteral("prep"), name,
                                    &spell.preparation, &diagnostic) ||
                !readOptionalString(object, QStringLiteral("guild"), name,
                                    &spell.guild, &diagnostic, true) ||
                !readOptionalString(object, QStringLiteral("cast"), name,
                                    &spell.castMessage, &diagnostic) ||
                !readOptionalString(object, QStringLiteral("expire"), name,
                                    &spell.expireMessage, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("mana"), name,
                                     &spell.baseMana, &diagnostic, true) ||
                !readOptionalInteger(object, QStringLiteral("minmana"), name,
                                     &spell.minimumMana, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("maxmana"), name,
                                     &spell.maximumMana, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("minrank"), name,
                                     &spell.minimumRank, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("maxrank"), name,
                                     &spell.maximumRank, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("prep_time"), name,
                                     &spell.preparationTime, &diagnostic) ||
                !readOptionalInteger(object, QStringLiteral("recast"), name,
                                     &spell.recast, &diagnostic, false, -1) ||
                !readOptionalInteger(object, QStringLiteral("starlight_threshold"), name,
                                     &spell.starlightThreshold, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("harmless"), name,
                                     &spell.harmless, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("ritual"), name,
                                     &spell.ritual, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("cyclic"), name,
                                     &spell.cyclic, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("any_celestial_object"), name,
                                     &spell.anyCelestialObject, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("bright_celestial_object"), name,
                                     &spell.brightCelestialObject, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("heavy"), name,
                                     &spell.heavy, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("invisibility"), name,
                                     &spell.invisibility, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("metamagic"), name,
                                     &spell.metamagic, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("moon"), name,
                                     &spell.moon, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("night"), name,
                                     &spell.night, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("skip_retreat"), name,
                                     &spell.skipRetreat, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("triggers_justice"), name,
                                     &spell.triggersJustice, &diagnostic) ||
                !readOptionalBoolean(object, QStringLiteral("use_stealth"), name,
                                     &spell.useStealth, &diagnostic) ||
                !readActions(object, QStringLiteral("before"), name,
                             &spell.before, &diagnostic) ||
                !readActions(object, QStringLiteral("after"), name,
                             &spell.after, &diagnostic) ||
                !readStats(object, name, &spell.stats, &diagnostic)) {
            result.diagnostic = boundedDiagnostic(diagnostic);
            return result;
        }
        if (spell.abbreviation.present) {
            const QString key = spell.abbreviation.value.toCaseFolded();
            if (abbreviationKeys.contains(key)) {
                result.error = SpellPackError::DuplicateRecord;
                result.diagnostic = QStringLiteral("duplicate spell abbreviation: %1")
                        .arg(spell.abbreviation.value);
                return result;
            }
            abbreviationKeys.insert(key);
        }
        result.spells.append(spell);
    }
    result.ok = true;
    result.error = SpellPackError::None;
    return result;
}

QVariant nullableString(const OptionalString &value) {
    return value.present && !value.value.isNull()
            ? QVariant(value.value) : QVariant(QVariant::String);
}

QVariant nullableInteger(const OptionalInteger &value) {
    if (!value.present || value.nullValue)
        return QVariant(QVariant::Int);
    return QVariant(value.value);
}

QVariant nullableBoolean(const OptionalBoolean &value) {
    return value.present ? QVariant(value.value ? 1 : 0) : QVariant(QVariant::Int);
}

quint64 generationFromDigest(const QByteArray &digest) {
    quint64 generation = 0;
    const int count = std::min(8, digest.size());
    for (int index = 0; index < count; ++index)
        generation = (generation << 8) | static_cast<unsigned char>(digest.at(index));
    generation &= static_cast<quint64>(std::numeric_limits<qint64>::max());
    return generation == 0 ? 1 : generation;
}

bool isLowercaseSha256(const QByteArray &value) {
    if (value.size() != 64)
        return false;
    for (char character : value) {
        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f')))
            return false;
    }
    return true;
}

QString uniqueConnectionName(const QString &prefix) {
    return prefix + QLatin1Char('-') +
            QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void closeConnection(QSqlDatabase *database, const QString &name) {
    database->close();
    *database = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

bool execute(QSqlDatabase database, const QString &sql, QString *diagnostic) {
    QSqlQuery query(database);
    if (query.exec(sql))
        return true;
    *diagnostic = boundedDiagnostic(query.lastError().text());
    return false;
}

bool insertMetadata(QSqlDatabase database,
                    const QString &key,
                    const QString &value,
                    QString *diagnostic) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "INSERT INTO pack_metadata(key, value) VALUES(?, ?)"));
    query.addBindValue(key);
    query.addBindValue(value);
    if (query.exec())
        return true;
    *diagnostic = boundedDiagnostic(query.lastError().text());
    return false;
}

bool insertSpell(QSqlDatabase database,
                 const SourceSpell &spell,
                 QString *diagnostic) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "INSERT INTO spells("
            "name,name_key,sort_ordinal,abbreviation,abbreviation_key,skill,mana_type,preparation,"
            "guild,cast_message,expire_message,base_mana,minimum_mana,maximum_mana,"
            "minimum_rank,maximum_rank,preparation_time,recast,starlight_threshold,"
            "harmless,ritual,cyclic,any_celestial_object,bright_celestial_object,"
            "heavy,invisibility,metamagic,moon,night,skip_retreat,triggers_justice,"
            "use_stealth) VALUES("
            ":name,:name_key,:sort_ordinal,:abbreviation,:abbreviation_key,:skill,:mana_type,"
            ":preparation,:guild,:cast_message,:expire_message,:base_mana,"
            ":minimum_mana,:maximum_mana,:minimum_rank,:maximum_rank,"
            ":preparation_time,:recast,:starlight_threshold,:harmless,:ritual,"
            ":cyclic,:any_celestial_object,:bright_celestial_object,:heavy,"
            ":invisibility,:metamagic,:moon,:night,:skip_retreat,:triggers_justice,"
            ":use_stealth)"));
    query.bindValue(QStringLiteral(":name"), spell.name);
    query.bindValue(QStringLiteral(":name_key"), spell.nameKey);
    query.bindValue(QStringLiteral(":sort_ordinal"), spell.sortOrdinal);
    query.bindValue(QStringLiteral(":abbreviation"), nullableString(spell.abbreviation));
    query.bindValue(QStringLiteral(":abbreviation_key"), spell.abbreviation.present
                    ? QVariant(spell.abbreviation.value.toCaseFolded())
                    : QVariant(QVariant::String));
    query.bindValue(QStringLiteral(":skill"), nullableString(spell.skill));
    query.bindValue(QStringLiteral(":mana_type"), nullableString(spell.manaType));
    query.bindValue(QStringLiteral(":preparation"), nullableString(spell.preparation));
    query.bindValue(QStringLiteral(":guild"), nullableString(spell.guild));
    query.bindValue(QStringLiteral(":cast_message"), nullableString(spell.castMessage));
    query.bindValue(QStringLiteral(":expire_message"), nullableString(spell.expireMessage));
    query.bindValue(QStringLiteral(":base_mana"), nullableInteger(spell.baseMana));
    query.bindValue(QStringLiteral(":minimum_mana"), nullableInteger(spell.minimumMana));
    query.bindValue(QStringLiteral(":maximum_mana"), nullableInteger(spell.maximumMana));
    query.bindValue(QStringLiteral(":minimum_rank"), nullableInteger(spell.minimumRank));
    query.bindValue(QStringLiteral(":maximum_rank"), nullableInteger(spell.maximumRank));
    query.bindValue(QStringLiteral(":preparation_time"), nullableInteger(spell.preparationTime));
    query.bindValue(QStringLiteral(":recast"), nullableInteger(spell.recast));
    query.bindValue(QStringLiteral(":starlight_threshold"), nullableInteger(spell.starlightThreshold));
    query.bindValue(QStringLiteral(":harmless"), nullableBoolean(spell.harmless));
    query.bindValue(QStringLiteral(":ritual"), nullableBoolean(spell.ritual));
    query.bindValue(QStringLiteral(":cyclic"), nullableBoolean(spell.cyclic));
    query.bindValue(QStringLiteral(":any_celestial_object"), nullableBoolean(spell.anyCelestialObject));
    query.bindValue(QStringLiteral(":bright_celestial_object"), nullableBoolean(spell.brightCelestialObject));
    query.bindValue(QStringLiteral(":heavy"), nullableBoolean(spell.heavy));
    query.bindValue(QStringLiteral(":invisibility"), nullableBoolean(spell.invisibility));
    query.bindValue(QStringLiteral(":metamagic"), nullableBoolean(spell.metamagic));
    query.bindValue(QStringLiteral(":moon"), nullableBoolean(spell.moon));
    query.bindValue(QStringLiteral(":night"), nullableBoolean(spell.night));
    query.bindValue(QStringLiteral(":skip_retreat"), nullableBoolean(spell.skipRetreat));
    query.bindValue(QStringLiteral(":triggers_justice"), nullableBoolean(spell.triggersJustice));
    query.bindValue(QStringLiteral(":use_stealth"), nullableBoolean(spell.useStealth));
    if (query.exec())
        return true;
    *diagnostic = boundedDiagnostic(query.lastError().text());
    return false;
}

bool insertActions(QSqlDatabase database,
                   const SourceSpell &spell,
                   const QString &phase,
                   const QList<SpellAction> &actions,
                   QString *diagnostic) {
    for (int actionIndex = 0; actionIndex < actions.size(); ++actionIndex) {
        QSqlQuery actionQuery(database);
        actionQuery.prepare(QStringLiteral(
                "INSERT INTO spell_actions(spell_name,phase,ordinal,message) "
                "VALUES(?,?,?,?)"));
        actionQuery.addBindValue(spell.name);
        actionQuery.addBindValue(phase);
        actionQuery.addBindValue(actionIndex);
        actionQuery.addBindValue(actions.at(actionIndex).message);
        if (!actionQuery.exec()) {
            *diagnostic = boundedDiagnostic(actionQuery.lastError().text());
            return false;
        }
        const QStringList matches = actions.at(actionIndex).matches;
        for (int matchIndex = 0; matchIndex < matches.size(); ++matchIndex) {
            QSqlQuery matchQuery(database);
            matchQuery.prepare(QStringLiteral(
                    "INSERT INTO spell_action_matches("
                    "spell_name,phase,action_ordinal,match_ordinal,pattern) "
                    "VALUES(?,?,?,?,?)"));
            matchQuery.addBindValue(spell.name);
            matchQuery.addBindValue(phase);
            matchQuery.addBindValue(actionIndex);
            matchQuery.addBindValue(matchIndex);
            matchQuery.addBindValue(matches.at(matchIndex));
            if (!matchQuery.exec()) {
                *diagnostic = boundedDiagnostic(matchQuery.lastError().text());
                return false;
            }
        }
    }
    return true;
}

bool insertStats(QSqlDatabase database,
                 const SourceSpell &spell,
                 QString *diagnostic) {
    for (int index = 0; index < spell.stats.size(); ++index) {
        QSqlQuery query(database);
        query.prepare(QStringLiteral(
                "INSERT INTO spell_stats(spell_name,ordinal,stat) VALUES(?,?,?)"));
        query.addBindValue(spell.name);
        query.addBindValue(index);
        query.addBindValue(spell.stats.at(index));
        if (!query.exec()) {
            *diagnostic = boundedDiagnostic(query.lastError().text());
            return false;
        }
    }
    return true;
}

bool insertRecipe(QSqlDatabase database, const SourceRecipe &recipe,
                  QString *diagnostic) {
    QSqlQuery sql(database);
    sql.prepare(QStringLiteral(
            "INSERT INTO recipes(sort_ordinal,name,name_key,noun,type,type_key,"
            "chapter,volume,material,work_order,parts,herb1,herb1_stock,herb2,"
            "herb2_stock,container,item,enchant_stock1,enchant_stock1_name,"
            "enchant_stock2,enchant_stock2_name,enchant_stock3,"
            "enchant_stock3_name,enchant_stock4,enchant_stock4_name) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    const auto optional = [](int value) {
        return value < 0 ? QVariant(QVariant::Int) : QVariant(value);
    };
    sql.addBindValue(recipe.sortOrdinal);
    sql.addBindValue(recipe.name);
    sql.addBindValue(recipe.nameKey);
    sql.addBindValue(recipe.noun);
    sql.addBindValue(recipe.type);
    sql.addBindValue(recipe.typeKey);
    sql.addBindValue(optional(recipe.chapter));
    sql.addBindValue(optional(recipe.volume));
    sql.addBindValue(recipe.material);
    sql.addBindValue(recipe.workOrder ? 1 : 0);
    sql.addBindValue(recipe.parts.join(QLatin1Char(';')));
    sql.addBindValue(recipe.herb1);
    sql.addBindValue(optional(recipe.herb1Stock));
    sql.addBindValue(recipe.herb2);
    sql.addBindValue(optional(recipe.herb2Stock));
    sql.addBindValue(recipe.container);
    sql.addBindValue(optional(recipe.item));
    sql.addBindValue(optional(recipe.enchantStock1));
    sql.addBindValue(recipe.enchantStockName1);
    sql.addBindValue(optional(recipe.enchantStock2));
    sql.addBindValue(recipe.enchantStockName2);
    sql.addBindValue(optional(recipe.enchantStock3));
    sql.addBindValue(recipe.enchantStockName3);
    sql.addBindValue(optional(recipe.enchantStock4));
    sql.addBindValue(recipe.enchantStockName4);
    if (!sql.exec()) {
        *diagnostic = boundedDiagnostic(sql.lastError().text());
        return false;
    }
    return true;
}

bool buildDatabase(const QString &path,
                   const QList<SourceSpell> &spells,
                   const QList<SourceRecipe> &recipes,
                   const QByteArray &sourceSha256,
                   const QByteArray &recipesSourceSha256,
                   quint64 generation,
                   QString *diagnostic) {
    const QString connection = uniqueConnectionName(QStringLiteral("spell-pack-build"));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    database.setDatabaseName(path);
    if (!database.open()) {
        *diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return false;
    }
    const QStringList setup = {
        QStringLiteral("PRAGMA page_size = 4096"),
        QStringLiteral("PRAGMA auto_vacuum = NONE"),
        QStringLiteral("PRAGMA journal_mode = OFF"),
        QStringLiteral("PRAGMA synchronous = OFF"),
        QStringLiteral("PRAGMA temp_store = MEMORY"),
        QStringLiteral("PRAGMA locking_mode = EXCLUSIVE"),
        QStringLiteral("PRAGMA application_id = %1").arg(SpellPackFormat::ApplicationId),
        QStringLiteral("PRAGMA user_version = %1").arg(SpellPackBuilder::SchemaVersion),
        QStringLiteral(
                "CREATE TABLE pack_metadata("
                "key TEXT PRIMARY KEY NOT NULL,value TEXT NOT NULL) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE spells("
                "name TEXT PRIMARY KEY NOT NULL,name_key TEXT NOT NULL,sort_ordinal INTEGER NOT NULL,"
                "abbreviation TEXT,abbreviation_key TEXT,skill TEXT,mana_type TEXT,"
                "preparation TEXT,guild TEXT,cast_message TEXT,expire_message TEXT,"
                "base_mana INTEGER,minimum_mana INTEGER,maximum_mana INTEGER,"
                "minimum_rank INTEGER,maximum_rank INTEGER,preparation_time INTEGER,"
                "recast INTEGER,starlight_threshold INTEGER,harmless INTEGER CHECK(harmless IN (0,1)),"
                "ritual INTEGER CHECK(ritual IN (0,1)),cyclic INTEGER CHECK(cyclic IN (0,1)),"
                "any_celestial_object INTEGER CHECK(any_celestial_object IN (0,1)),"
                "bright_celestial_object INTEGER CHECK(bright_celestial_object IN (0,1)),"
                "heavy INTEGER CHECK(heavy IN (0,1)),invisibility INTEGER CHECK(invisibility IN (0,1)),"
                "metamagic INTEGER CHECK(metamagic IN (0,1)),moon INTEGER CHECK(moon IN (0,1)),"
                "night INTEGER CHECK(night IN (0,1)),skip_retreat INTEGER CHECK(skip_retreat IN (0,1)),"
                "triggers_justice INTEGER CHECK(triggers_justice IN (0,1)),"
                "use_stealth INTEGER CHECK(use_stealth IN (0,1))) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE spell_actions("
                "spell_name TEXT NOT NULL,phase TEXT NOT NULL CHECK(phase IN ('before','after')),"
                "ordinal INTEGER NOT NULL,message TEXT NOT NULL,"
                "PRIMARY KEY(spell_name,phase,ordinal),"
                "FOREIGN KEY(spell_name) REFERENCES spells(name)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE spell_action_matches("
                "spell_name TEXT NOT NULL,phase TEXT NOT NULL,action_ordinal INTEGER NOT NULL,"
                "match_ordinal INTEGER NOT NULL,pattern TEXT NOT NULL,"
                "PRIMARY KEY(spell_name,phase,action_ordinal,match_ordinal),"
                "FOREIGN KEY(spell_name,phase,action_ordinal) "
                "REFERENCES spell_actions(spell_name,phase,ordinal)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE spell_stats("
                "spell_name TEXT NOT NULL,ordinal INTEGER NOT NULL,stat TEXT NOT NULL,"
                "PRIMARY KEY(spell_name,ordinal),"
                "FOREIGN KEY(spell_name) REFERENCES spells(name)) WITHOUT ROWID"),
        QStringLiteral(
                "CREATE TABLE recipes("
                "sort_ordinal INTEGER PRIMARY KEY NOT NULL,"
                "name TEXT NOT NULL,name_key TEXT NOT NULL,noun TEXT,"
                "type TEXT,type_key TEXT,chapter INTEGER,volume INTEGER,"
                "material TEXT,work_order INTEGER NOT NULL CHECK(work_order IN (0,1)),"
                "parts TEXT,herb1 TEXT,herb1_stock INTEGER,herb2 TEXT,"
                "herb2_stock INTEGER,container TEXT,item INTEGER,"
                "enchant_stock1 INTEGER,enchant_stock1_name TEXT,"
                "enchant_stock2 INTEGER,enchant_stock2_name TEXT,"
                "enchant_stock3 INTEGER,enchant_stock3_name TEXT,"
                "enchant_stock4 INTEGER,enchant_stock4_name TEXT) WITHOUT ROWID"),
        QStringLiteral("CREATE INDEX idx_recipes_name_key ON recipes(name_key)"),
        QStringLiteral(
                "CREATE INDEX idx_recipes_type ON recipes(type_key,sort_ordinal)"),
        QStringLiteral("CREATE UNIQUE INDEX idx_spells_name_key ON spells(name_key)"),
        QStringLiteral(
                "CREATE UNIQUE INDEX idx_spells_abbreviation_key ON spells(abbreviation_key) "
                "WHERE abbreviation_key IS NOT NULL"),
        QStringLiteral("CREATE UNIQUE INDEX idx_spells_page ON spells(sort_ordinal)"),
        QStringLiteral(
                "CREATE INDEX idx_spells_filters ON spells(skill,guild,mana_type,sort_ordinal)")
    };
    for (const QString &statement : setup) {
        if (!execute(database, statement, diagnostic)) {
            closeConnection(&database, connection);
            return false;
        }
    }
    if (!database.transaction()) {
        *diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return false;
    }
    const QList<QPair<QString, QString>> metadata = {
        {QStringLiteral("generation"), QString::number(generation)},
        {QStringLiteral("pack_kind"), QStringLiteral("dragonrealms-spells")},
        {QStringLiteral("schema_version"), QString::number(SpellPackBuilder::SchemaVersion)},
        {QStringLiteral("source_sha256"), QString::fromLatin1(sourceSha256)},
        {QStringLiteral("spell_count"), QString::number(spells.size())},
        {QStringLiteral("recipe_count"), QString::number(recipes.size())},
        {QStringLiteral("recipes_source_sha256"),
         recipesSourceSha256.isEmpty() ? QStringLiteral("none")
                                       : QString::fromLatin1(recipesSourceSha256)}
    };
    bool ok = true;
    for (const auto &entry : metadata)
        ok = ok && insertMetadata(database, entry.first, entry.second, diagnostic);
    for (const SourceSpell &spell : spells) {
        ok = ok && insertSpell(database, spell, diagnostic);
        ok = ok && insertActions(database, spell, QStringLiteral("before"), spell.before, diagnostic);
        ok = ok && insertActions(database, spell, QStringLiteral("after"), spell.after, diagnostic);
        ok = ok && insertStats(database, spell, diagnostic);
        if (!ok)
            break;
    }
    for (const SourceRecipe &recipe : recipes) {
        ok = ok && insertRecipe(database, recipe, diagnostic);
        if (!ok)
            break;
    }
    if (!ok || !database.commit()) {
        if (diagnostic->isEmpty())
            *diagnostic = boundedDiagnostic(database.lastError().text());
        database.rollback();
        closeConnection(&database, connection);
        return false;
    }
    if (!execute(database, QStringLiteral("VACUUM"), diagnostic)) {
        closeConnection(&database, connection);
        return false;
    }
    closeConnection(&database, connection);
    return true;
}

QByteArray fileSha256(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd())
        hash.addData(file.read(64 * 1024));
    return hash.result().toHex();
}

QString metadataValue(QSqlDatabase database, const QString &key) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT value FROM pack_metadata WHERE key = ?"));
    query.addBindValue(key);
    if (!query.exec() || !query.next())
        return QString();
    return query.value(0).toString();
}

SpellPackValidationResult validateDatabase(const QString &packPath) {
    SpellPackValidationResult result;
    if (!QFile::exists(packPath)) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("spell pack is unavailable");
        return result;
    }
    const QString connection = uniqueConnectionName(QStringLiteral("spell-pack-validate"));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    QUrl url = QUrl::fromLocalFile(QFileInfo(packPath).absoluteFilePath());
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
    url.setQuery(urlQuery);
    database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
    database.setDatabaseName(url.toString(QUrl::FullyEncoded));
    if (!database.open()) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = boundedDiagnostic(database.lastError().text());
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery quickCheck(database);
    if (!quickCheck.exec(QStringLiteral("PRAGMA quick_check")) ||
            !quickCheck.next() || quickCheck.value(0).toString() != QStringLiteral("ok")) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack integrity check failed");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery applicationId(database);
    QSqlQuery userVersion(database);
    if (!applicationId.exec(QStringLiteral("PRAGMA application_id")) ||
            !applicationId.next() || applicationId.value(0).toInt() != SpellPackFormat::ApplicationId ||
            !userVersion.exec(QStringLiteral("PRAGMA user_version")) ||
            !userVersion.next()) {
        result.error = SpellPackError::IncompatiblePack;
        result.diagnostic = QStringLiteral("spell pack identity is incompatible");
        closeConnection(&database, connection);
        return result;
    }
    result.schemaVersion = userVersion.value(0).toInt();
    if (result.schemaVersion != SpellPackBuilder::SchemaVersion) {
        result.error = SpellPackError::IncompatiblePack;
        result.diagnostic = QStringLiteral("spell pack schema version is incompatible");
        closeConnection(&database, connection);
        return result;
    }
    const QSet<QString> requiredTables = {
        QStringLiteral("pack_metadata"), QStringLiteral("spells"),
        QStringLiteral("spell_actions"), QStringLiteral("spell_action_matches"),
        QStringLiteral("spell_stats"), QStringLiteral("recipes")
    };
    const QSet<QString> requiredIndexes = {
        QStringLiteral("idx_spells_name_key"),
        QStringLiteral("idx_spells_abbreviation_key"),
        QStringLiteral("idx_spells_page"), QStringLiteral("idx_spells_filters"),
        QStringLiteral("idx_recipes_name_key"),
        QStringLiteral("idx_recipes_type")
    };
    QSet<QString> tables;
    QSet<QString> indexes;
    QSqlQuery objects(database);
    if (!objects.exec(QStringLiteral(
            "SELECT type,name FROM sqlite_master WHERE type IN ('table','index')"))) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack schema cannot be read");
        closeConnection(&database, connection);
        return result;
    }
    while (objects.next()) {
        if (objects.value(0).toString() == QStringLiteral("table"))
            tables.insert(objects.value(1).toString());
        else
            indexes.insert(objects.value(1).toString());
    }
    if (!tables.contains(requiredTables) || !indexes.contains(requiredIndexes)) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack schema is incomplete");
        closeConnection(&database, connection);
        return result;
    }
    bool generationOk = false;
    bool countOk = false;
    result.generation = metadataValue(database, QStringLiteral("generation")).toULongLong(&generationOk);
    result.spellCount = metadataValue(database, QStringLiteral("spell_count")).toInt(&countOk);
    result.sourceSha256 = metadataValue(database, QStringLiteral("source_sha256")).toLatin1();
    if (metadataValue(database, QStringLiteral("schema_version")) !=
                QString::number(SpellPackBuilder::SchemaVersion) ||
            metadataValue(database, QStringLiteral("pack_kind")) !=
                QStringLiteral("dragonrealms-spells") ||
            !generationOk || result.generation == 0 || !countOk || result.spellCount < 0 ||
            !isLowercaseSha256(result.sourceSha256) ||
            result.generation != generationFromDigest(QByteArray::fromHex(result.sourceSha256))) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack metadata is invalid");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery count(database);
    if (!count.exec(QStringLiteral("SELECT COUNT(*) FROM spells")) || !count.next() ||
            count.value(0).toInt() != result.spellCount) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack record count is inconsistent");
        closeConnection(&database, connection);
        return result;
    }
    bool recipeCountOk = false;
    result.recipeCount = metadataValue(
            database, QStringLiteral("recipe_count")).toInt(&recipeCountOk);
    QSqlQuery recipeCount(database);
    if (!recipeCountOk || result.recipeCount < 0 ||
            !recipeCount.exec(QStringLiteral("SELECT COUNT(*) FROM recipes")) ||
            !recipeCount.next() ||
            recipeCount.value(0).toInt() != result.recipeCount) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("recipe record count is inconsistent");
        closeConnection(&database, connection);
        return result;
    }
    QSqlQuery foreignKeys(database);
    if (!foreignKeys.exec(QStringLiteral("PRAGMA foreign_key_check")) || foreignKeys.next()) {
        result.error = SpellPackError::CorruptPack;
        result.diagnostic = QStringLiteral("spell pack relationships are corrupt");
        closeConnection(&database, connection);
        return result;
    }
    closeConnection(&database, connection);
    result.packSha256 = fileSha256(packPath);
    if (result.packSha256.size() != 64) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("spell pack cannot be hashed");
        return result;
    }
    result.ok = true;
    result.error = SpellPackError::None;
    result.diagnostic.clear();
    return result;
}

} // namespace

SpellPackBuildResult SpellPackBuilder::build(const QByteArray &yamlSource,
                                             const QString &sourceName,
                                             const QString &destinationPath) {
    return build(yamlSource, sourceName, QByteArray(), QString(),
                 destinationPath);
}

SpellPackBuildResult SpellPackBuilder::build(const QByteArray &yamlSource,
                                             const QString &sourceName,
                                             const QByteArray &recipesYamlSource,
                                             const QString &recipesSourceName,
                                             const QString &destinationPath) {
    SpellPackBuildResult result;
    const SourceConversionResult converted = convertSource(yamlSource, sourceName);
    if (!converted.ok) {
        result.error = converted.error;
        result.diagnostic = converted.diagnostic;
        return result;
    }
    QList<SourceRecipe> recipes;
    QByteArray recipesSha256;
    if (!recipesYamlSource.isEmpty()) {
        const RecipeConversionResult convertedRecipes =
                convertRecipesSource(recipesYamlSource, recipesSourceName);
        if (!convertedRecipes.ok) {
            result.error = convertedRecipes.error;
            result.diagnostic = convertedRecipes.diagnostic;
            return result;
        }
        recipes = convertedRecipes.recipes;
        recipesSha256 = QCryptographicHash::hash(
                recipesYamlSource, QCryptographicHash::Sha256).toHex();
    }
    result.sourceSha256 = QCryptographicHash::hash(
            yamlSource, QCryptographicHash::Sha256).toHex();
    const QByteArray rawDigest = QByteArray::fromHex(result.sourceSha256);
    result.generation = generationFromDigest(rawDigest);
    result.spellCount = converted.spells.size();
    result.recipeCount = recipes.size();

    const QFileInfo destination(destinationPath);
    QDir directory = destination.absoluteDir();
    if (!directory.exists()) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("spell pack destination directory is unavailable");
        return result;
    }
    QTemporaryFile temporary(directory.filePath(QStringLiteral(".spell-pack-XXXXXX.sqlite3")));
    temporary.setAutoRemove(true);
    if (!temporary.open()) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("temporary spell pack cannot be created");
        return result;
    }
    const QString temporaryPath = temporary.fileName();
    temporary.close();
    QString diagnostic;
    if (!buildDatabase(temporaryPath, converted.spells, recipes,
                       result.sourceSha256, recipesSha256,
                       result.generation, &diagnostic)) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = diagnostic;
        return result;
    }
    const SpellPackValidationResult validation = validateDatabase(temporaryPath);
    if (!validation.ok) {
        result.error = validation.error;
        result.diagnostic = validation.diagnostic;
        return result;
    }
    QFile input(temporaryPath);
    QSaveFile output(destinationPath);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("spell pack output cannot be opened");
        return result;
    }
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(64 * 1024);
        if (chunk.isEmpty() && input.error() != QFile::NoError) {
            result.error = SpellPackError::StorageFailure;
            result.diagnostic = QStringLiteral("temporary spell pack cannot be read");
            output.cancelWriting();
            return result;
        }
        if (output.write(chunk) != chunk.size()) {
            result.error = SpellPackError::StorageFailure;
            result.diagnostic = QStringLiteral("spell pack output write failed");
            output.cancelWriting();
            return result;
        }
    }
    if (!output.commit()) {
        result.error = SpellPackError::StorageFailure;
        result.diagnostic = QStringLiteral("spell pack output could not be committed");
        return result;
    }
    result.packSha256 = fileSha256(destinationPath);
    result.ok = true;
    result.error = SpellPackError::None;
    result.diagnostic.clear();
    return result;
}

SpellPackValidationResult SpellPackBuilder::validate(const QString &packPath) {
    return validateDatabase(packPath);
}

} // namespace GrayEngine
