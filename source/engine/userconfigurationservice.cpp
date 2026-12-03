#include "userconfigurationservice.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>
#include <QSet>
#include <QStringList>

#include <cmath>
#include <functional>
#include <utility>

namespace GrayEngine {
namespace {

struct PathValue {
    bool found = false;
    bool invalidContainer = false;
    QJsonValue value;
};

PathValue valueAtPath(const QJsonObject &root, const QString &path) {
    const QStringList parts = path.split(QLatin1Char('.'), QString::KeepEmptyParts);
    QJsonObject current = root;
    for (int index = 0; index < parts.size(); ++index) {
        const QJsonValue value = current.value(parts.at(index));
        if (value.isUndefined())
            return PathValue();
        if (index + 1 == parts.size()) {
            PathValue result;
            result.found = true;
            result.value = value;
            return result;
        }
        if (!value.isObject()) {
            PathValue result;
            result.invalidContainer = true;
            return result;
        }
        current = value.toObject();
    }
    return PathValue();
}

QJsonObject setAtPath(QJsonObject root, const QStringList &parts,
                      int index, const QJsonValue &value) {
    if (index + 1 == parts.size()) {
        root.insert(parts.at(index), value);
        return root;
    }
    QJsonObject child = root.value(parts.at(index)).toObject();
    child = setAtPath(child, parts, index + 1, value);
    root.insert(parts.at(index), child);
    return root;
}

QJsonObject removeAtPath(QJsonObject root, const QStringList &parts, int index) {
    if (index + 1 == parts.size()) {
        root.remove(parts.at(index));
        return root;
    }
    const QJsonValue existing = root.value(parts.at(index));
    if (!existing.isObject())
        return root;
    QJsonObject child = removeAtPath(existing.toObject(), parts, index + 1);
    if (child.isEmpty())
        root.remove(parts.at(index));
    else
        root.insert(parts.at(index), child);
    return root;
}

QJsonObject overlayObjects(QJsonObject base, const QJsonObject &overlay) {
    for (auto iterator = overlay.constBegin(); iterator != overlay.constEnd();
         ++iterator) {
        const QJsonValue inherited = base.value(iterator.key());
        if (inherited.isObject() && iterator.value().isObject()) {
            base.insert(iterator.key(), overlayObjects(
                    inherited.toObject(), iterator.value().toObject()));
        } else {
            // Scalars and lists replace the inherited value. Mappings merge
            // recursively so one character flag does not erase sibling
            // defaults supplied globally for the same script.
            base.insert(iterator.key(), iterator.value());
        }
    }
    return base;
}

QString schemaType(const QJsonObject &schema);

// Schema-aware inheritance for a registered field whose value is an
// object. A `map` is DATA (weapon -> maneuver, creature -> action): the
// character's mapping REPLACES the global one, exactly as Lich merges
// profile files at the top level (setup_files.rb; `charged_maneuvers: {}`
// in a character file means "none"). An `object` is a NAMESPACE of named
// settings: its properties inherit one by one, each by its own schema, so
// one character flag never erases sibling defaults. Anything untyped keeps
// the recursive overlay (preserved legacy branches).
// Live 2026-09-01: Brachius's empty maneuver list was merged with the
// global default list, the Bow entry came back, and the trainer switched
// his dual load off every hunt.
QJsonValue inheritObjectBySchema(const QJsonObject &base,
                                 const QJsonObject &overlay,
                                 const QJsonObject &schema) {
    const QString type = schemaType(schema);
    if (type == QStringLiteral("map")) return overlay;
    if (type != QStringLiteral("object")) return overlayObjects(base, overlay);
    const QJsonObject properties = schema.value(
            QStringLiteral("properties")).toObject();
    QJsonObject merged = base;
    for (auto iterator = overlay.constBegin(); iterator != overlay.constEnd();
         ++iterator) {
        const QJsonValue inherited = base.value(iterator.key());
        const QJsonObject propertySchema = properties.value(
                iterator.key()).toObject();
        if (inherited.isObject() && iterator.value().isObject()) {
            merged.insert(iterator.key(), inheritObjectBySchema(
                    inherited.toObject(), iterator.value().toObject(),
                    propertySchema));
        } else {
            merged.insert(iterator.key(), iterator.value());
        }
    }
    return merged;
}

// One settings layer, listed outermost first: global, character, hunt.
struct Layer {
    QString label;
    PathValue path;
};

struct LayeredValue {
    bool found = false;           // some layer (not the default) supplied a value
    bool localFound = false;      // the innermost layer supplied a value
    bool invalidContainer = false;
    QJsonValue value;             // effective value across every layer
    QString sourceLabel;          // innermost layer that supplied a value
    bool inheritedFound = false;  // effective value with the innermost layer removed
    QJsonValue inherited;
    QString inheritedSourceLabel;
};

// Fold the layers outermost -> innermost (2026-09-08, named hunts). Two
// object values merge by the supplied rule (schema-aware for registered
// fields, recursive overlay for open-ended paths); anything else replaces.
// The built-in default never merges: it is used only when no layer has a
// value. With two layers this is exactly the pre-hunt global/character
// behavior; a hunt is simply a third, innermost layer.
LayeredValue resolveLayers(
        const QList<Layer> &layers,
        const std::function<QJsonValue(const QJsonObject &, const QJsonObject &)> &merge) {
    LayeredValue result;
    for (int index = 0; index < layers.size(); ++index) {
        const Layer &layer = layers.at(index);
        if (index > 0 && layer.path.invalidContainer)
            result.invalidContainer = true;
        if (index + 1 == layers.size()) {
            result.inheritedFound = result.found;
            result.inherited = result.value;
            result.inheritedSourceLabel = result.sourceLabel;
            result.localFound = layer.path.found;
        }
        if (!layer.path.found) continue;
        if (result.found && result.value.isObject()
                && layer.path.value.isObject()) {
            result.value = merge(result.value.toObject(),
                                 layer.path.value.toObject());
        } else {
            result.value = layer.path.value;
        }
        result.found = true;
        result.sourceLabel = layer.label;
    }
    return result;
}

UserYamlDiagnostic schemaDiagnostic(const QString &code,
                                    const QString &message) {
    UserYamlDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.message = message;
    return diagnostic;
}

ConfigurationValidationIssue issue(const QString &fieldId,
                                   const QString &code,
                                   const QString &message) {
    return ConfigurationValidationIssue(fieldId, code, message);
}

bool isIntegralVariant(const QVariant &value, double *number) {
    switch (value.type()) {
    case QVariant::Int:
    case QVariant::UInt:
    case QVariant::LongLong:
    case QVariant::ULongLong:
    case QVariant::Double:
        *number = value.toDouble();
        return std::isfinite(*number) && std::floor(*number) == *number;
    default:
        return false;
    }
}

QString schemaType(const QJsonObject &schema) {
    QString type = schema.value(QStringLiteral("type"))
            .toString(QStringLiteral("any")).trimmed().toLower();
    if (type == QStringLiteral("list")) type = QStringLiteral("array");
    if (type == QStringLiteral("text")) type = QStringLiteral("string");
    if (type == QStringLiteral("choice")) type = QStringLiteral("enum");
    return type;
}

ConfigurationValidationIssue validateSchemaValue(
        const QString &fieldId, const QString &label,
        const QJsonObject &schema, const QJsonValue &value,
        const QString &path = QString()) {
    const QString type = schemaType(schema);
    const QString display = path.isEmpty() ? label
            : QStringLiteral("%1 (%2)").arg(label, path);
    const auto invalidType = [&]() {
        return issue(fieldId, QStringLiteral("invalid_type"),
                     QStringLiteral("%1 has the wrong value type.").arg(display));
    };

    if (type == QStringLiteral("any")) return {};
    if (type == QStringLiteral("boolean"))
        return value.isBool() ? ConfigurationValidationIssue() : invalidType();
    if (type == QStringLiteral("integer")) {
        if (!value.isDouble() || !std::isfinite(value.toDouble())
                || std::floor(value.toDouble()) != value.toDouble())
            return invalidType();
    } else if (type == QStringLiteral("number")) {
        if (!value.isDouble() || !std::isfinite(value.toDouble()))
            return invalidType();
    } else if (type == QStringLiteral("string")) {
        if (!value.isString()) return invalidType();
        const int maximum = schema.value(QStringLiteral("maximum_bytes"))
                .toInt(schema.value(QStringLiteral("max_length")).toInt(4096));
        if (maximum >= 0 && value.toString().toUtf8().size() > maximum) {
            return issue(fieldId, QStringLiteral("text_too_large"),
                         QStringLiteral("%1 is too long.").arg(display));
        }
    } else if (type == QStringLiteral("enum")) {
        const QJsonArray choices = schema.value(QStringLiteral("choices")).toArray();
        bool found = false;
        for (const QJsonValue &choice : choices) {
            const QJsonValue candidate = choice.isObject()
                    ? choice.toObject().value(QStringLiteral("value")) : choice;
            if (candidate == value) { found = true; break; }
        }
        if (!found) {
            return issue(fieldId, QStringLiteral("invalid_choice"),
                         QStringLiteral("%1 is not a supported choice.").arg(display));
        }
        return {};
    } else if (type == QStringLiteral("object")) {
        if (!value.isObject()) return invalidType();
        const QJsonObject object = value.toObject();
        const QJsonObject properties = schema.value(
                QStringLiteral("properties")).toObject();
        for (auto it = properties.constBegin(); it != properties.constEnd(); ++it) {
            if (!it.value().isObject()) {
                return issue(fieldId, QStringLiteral("invalid_schema"),
                             QStringLiteral("%1 has an invalid property schema.").arg(display));
            }
            const QJsonObject childSchema = it.value().toObject();
            const bool required = childSchema.value(
                    QStringLiteral("required")).toBool(false);
            const QJsonValue child = object.value(it.key());
            if (child.isUndefined()) {
                if (required) {
                    return issue(fieldId, QStringLiteral("required"),
                                 QStringLiteral("%1.%2 is required.")
                                 .arg(display, it.key()));
                }
                continue;
            }
            const auto childIssue = validateSchemaValue(
                    fieldId, label, childSchema, child,
                    path.isEmpty() ? it.key()
                                   : path + QLatin1Char('.') + it.key());
            if (!childIssue.code.isEmpty()) return childIssue;
        }
        return {};
    } else if (type == QStringLiteral("map")) {
        if (!value.isObject()) return invalidType();
        QJsonObject valueSchema = schema.value(QStringLiteral("values")).toObject();
        if (valueSchema.isEmpty()) {
            valueSchema = schema.value(
                    QStringLiteral("additional_properties")).toObject();
        }
        if (valueSchema.isEmpty()) return {};
        const QJsonObject object = value.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            const auto childIssue = validateSchemaValue(
                    fieldId, label, valueSchema, it.value(),
                    path.isEmpty() ? it.key()
                                   : path + QLatin1Char('.') + it.key());
            if (!childIssue.code.isEmpty()) return childIssue;
        }
        return {};
    } else if (type == QStringLiteral("array")) {
        if (!value.isArray()) return invalidType();
        const QJsonArray array = value.toArray();
        const int minimum = schema.value(QStringLiteral("min_items")).toInt(0);
        const int maximum = schema.value(QStringLiteral("max_items")).toInt(-1);
        if (array.size() < minimum || (maximum >= 0 && array.size() > maximum)) {
            return issue(fieldId, QStringLiteral("array_size"),
                         QStringLiteral("%1 has an unsupported number of entries.")
                         .arg(display));
        }
        const QJsonObject itemSchema = schema.value(
                QStringLiteral("items")).toObject();
        if (itemSchema.isEmpty()) return {};
        for (int index = 0; index < array.size(); ++index) {
            const auto childIssue = validateSchemaValue(
                    fieldId, label, itemSchema, array.at(index),
                    QStringLiteral("%1[%2]").arg(path).arg(index + 1));
            if (!childIssue.code.isEmpty()) return childIssue;
        }
        return {};
    } else {
        return issue(fieldId, QStringLiteral("invalid_schema"),
                     QStringLiteral("%1 uses unsupported schema type '%2'.")
                     .arg(label, type));
    }
    const double number = value.toDouble();
    const QJsonValue minimum = schema.value(QStringLiteral("minimum"));
    const QJsonValue maximum = schema.value(QStringLiteral("maximum"));
    if ((minimum.isDouble() && number < minimum.toDouble())
            || (maximum.isDouble() && number > maximum.toDouble())) {
        return issue(fieldId, QStringLiteral("out_of_range"),
                     QStringLiteral("%1 is outside its allowed range.").arg(display));
    }
    return {};
}

} // namespace

UserConfigurationService::UserConfigurationService(
        const QString &path,
        QList<ConfigurationFieldSchema> fields,
        const UserYamlLimits &limits)
    : store_(path, limits),
      fields_(std::move(fields)) {
    QSet<QString> ids;
    for (const ConfigurationFieldSchema &field : fields_) {
        const QStringList parts = field.id.split(
                QLatin1Char('.'), QString::KeepEmptyParts);
        if (field.id.isEmpty() || parts.contains(QString()) ||
                field.id.toUtf8().size() > 128) {
            schemaError_ = QStringLiteral("Invalid configuration field id: %1")
                    .arg(field.id);
            break;
        }
        if (ids.contains(field.id)) {
            schemaError_ = QStringLiteral("Duplicate configuration field id: %1")
                    .arg(field.id);
            break;
        }
        for (const QString &existingId : ids) {
            if (existingId.startsWith(field.id + QLatin1Char('.')) ||
                    field.id.startsWith(existingId + QLatin1Char('.'))) {
                schemaError_ = QStringLiteral(
                        "Configuration field paths overlap: %1 and %2")
                        .arg(existingId, field.id);
                break;
            }
        }
        if (!schemaError_.isEmpty())
            break;
        if (field.sectionId.isEmpty() || field.sectionLabel.isEmpty() ||
                field.label.isEmpty()) {
            schemaError_ = QStringLiteral("Incomplete schema metadata for %1")
                    .arg(field.id);
            break;
        }
        if ((field.type == ConfigurationFieldType::Integer
                || (field.type == ConfigurationFieldType::Number
                    && field.valueSchema.isEmpty())) &&
                field.minimum > field.maximum) {
            schemaError_ = QStringLiteral("Invalid numeric range for %1")
                    .arg(field.id);
            break;
        }
        if (field.type == ConfigurationFieldType::Text &&
                field.maximumUtf8Bytes < 0) {
            schemaError_ = QStringLiteral("Invalid text bound for %1")
                    .arg(field.id);
            break;
        }
        if (field.type == ConfigurationFieldType::Choice) {
            QSet<QString> choices;
            for (const ConfigurationChoice &choice : field.choices) {
                if (choices.contains(choice.value)) {
                    schemaError_ = QStringLiteral("Invalid choices for %1")
                            .arg(field.id);
                    break;
                }
                choices.insert(choice.value);
            }
            if (!schemaError_.isEmpty() || choices.isEmpty()) {
                if (schemaError_.isEmpty()) {
                    schemaError_ = QStringLiteral("Invalid choices for %1")
                            .arg(field.id);
                }
                break;
            }
        }

        const ConfigurationValidationIssue defaultIssue = field.hasDefault
                ? validateFieldValue(field, field.defaultValue)
                : ConfigurationValidationIssue();
        if (!defaultIssue.code.isEmpty()) {
            schemaError_ = QStringLiteral("Invalid default for %1: %2")
                    .arg(field.id, defaultIssue.message);
            break;
        }
        ids.insert(field.id);
        fieldsById_.insert(field.id, field);
    }
}

ConfigurationReloadResult UserConfigurationService::reload() {
    QMutexLocker locker(&configMutex_);
    ConfigurationReloadResult result;
    result.revision = store_.revision();
    if (!schemaError_.isEmpty()) {
        result.error = schemaError_;
        return result;
    }

    const UserConfigurationOperationResult loaded = store_.reload(
            [this](const QJsonObject &document) {
                return validateDocument(document);
            });
    result.loaded = loaded.ok;
    result.revision = loaded.revision;
    result.line = loaded.diagnostic.line;
    result.column = loaded.diagnostic.column;
    if (!loaded.ok) {
        result.error = diagnosticText(loaded.diagnostic);
        lastError_ = result.error;
    } else {
        registerDocumentFields(*store_.document().root);
        QString migrationError;
        if (!migrateLegacyScopes(&migrationError)) {
            result.loaded = false;
            result.error = migrationError;
            lastError_ = migrationError;
        } else {
            result.revision = store_.revision();
            lastError_.clear();
        }
    }
    // Remember the on-disk identity we just loaded so reloadIfFileChanged()
    // can skip the parse while the file is untouched.
    const QFileInfo loadedFile(store_.path());
    lastFileModified_ = loadedFile.lastModified();
    lastFileSize_ = loadedFile.exists() ? loadedFile.size() : -1;
    return result;
}

// Script-start refresh (2026-08-29). The frontend and a standalone
// Configuration Studio are separate processes with separate in-memory
// copies of engine.yaml, so a Studio save was invisible to a running
// session until the whole frontend was relaunched. Checking here — at
// script start only, never mid-run — gives Lich's behavior: restart the
// script and it sees the new setting. An unchanged file costs one stat.
bool UserConfigurationService::reloadIfFileChanged() {
    QMutexLocker locker(&configMutex_);
    const QFileInfo info(store_.path());
    if (!info.exists()) return false;
    if (info.lastModified() == lastFileModified_
            && info.size() == lastFileSize_) {
        return false;
    }
    reload();
    return true;
}

void UserConfigurationService::registerDocumentFields(
        const QJsonObject &document) {
    QSet<QString> registered;
    for (const ConfigurationFieldSchema &field : fields_)
        registered.insert(field.id);

    static const QSet<QString> combatSettings = [] {
        const QString values = QStringLiteral(R"(
aim_fillers aim_fillers_stealth aiming_trainables almanac_noun almanac_priority_skills almanac_skills always_use_maneuvers ambush ambush_location ambush_stun_weapons armor_exp_training_max_threshold astrology_prediction_skills attack_overrides aura_frequency autoloot_container autoloot_fill_gem_pouch_delay autoloot_gems avtalia_array backstab backstab_past_mindlock balance_regen_threshold barb_buffs_inner_fire_threshold barb_famine_healing battle_cries battle_cry_cooldown battle_cry_cycle bonebug box_hunt_minimum box_loot_limit buff_nonspells buff_spell_mana_threshold buff_spells cambrinth cambrinth_cap cambrinth_invoke_exact_amount cambrinth_items cambrinth_num_charges cast_only_to_train charged_maneuvers check_discern_timer_in_hours combat_analyze_retry_count combat_buff_waggle combat_spell_timer combat_spell_training combat_spell_training_max_threshold combat_teaching_skill combat_trainer_action_count combat_trainer_buffs_force_cambrinth combat_trainer_focus_threshold combat_trainer_gain_check combat_trainer_gear_set combat_trainer_herbs_allowhands combat_trainer_ignore_weapon_mindstate combat_trainer_loop_tick combat_trainer_magic_gain_check combat_trainer_offhand_gain_check combat_trainer_offhand_trainables combat_trainer_target_increment combat_trainer_use_yiamura combat_training_abilities_target custom_hunting_zones custom_loot_type custom_spell_prep cycle_armors cycle_armors_hysteresis cycle_armors_regalia cycle_armors_time cyclic_no_release damaris_weapon_sets dance_actions dance_actions_stealth dance_skill dance_threshold dedicated_camb_use default_armor_type default_stance dirt_stacker dissect_and_butcher dont_stalk doublestrike_trainables dual_load dump_item_count dump_junk dynamic_dance_skill egg empath_healing empath_vitality_threshold empty_hunting_room_messages fatigue_regen_action fatigue_regen_threshold favor_goal favor_god favor_orb_rub_frequency firing_delay flame_expertise_training_threshold flame_inner_fire_threshold flint_lighter forage_item force_unhide full_pouch_container gear gear_sets gem_pouch_adjective gem_pouch_noun have_telescope health_threshold hide_type hometown hunting_buddies hunting_buddies_max hunting_disable_room_descriptions hunting_info hunting_nemesis hunting_room_max_searches hunting_room_min_mana hunting_room_strict_mana ignored_npcs import_constructs_list import_undeads_list khri_adaptation kneel_khri last_rites left_hand_free loot_bodies loot_delay loot_specials lootables lore_exp_training_max_threshold magic_exp_training_max_threshold maneuver_rush_engage_only maneuver_rush_shield maneuver_rush_skip_retreat maneuver_rush_to_engage manipulate_only_to_train manipulate_threshold meditation_pause_timer necro_corpse_priority necro_force_rituals necro_redeemed necro_siphon_vit_threshold necromancer_healing offensive_spell_cycle offensive_spell_mana_threshold offensive_spells offhand_thrown osrel_amount osrel_mana_threshold osrel_no_harness OST_use_waggle paladin_use_badge paladin_use_mana_glyph permashocked pick picking_box_source pounce_on_cooldown pounce_to_engage prayer_mat prayer_mat_container prehunt_buff_waggle prehunt_buffing_room prehunt_buffs prep_scaling_factor prioritize_maneuver_doublestrike prioritize_offensive_spells priority_defense priority_weapons release_cyclic_on_low_mana release_cyclic_threshold retreat_threshold roar_helm_noun runestone_storage safe_room safety_concentration_minimum safety_escape_health_threshold safety_exit_on_bleeding safety_untendable_threshold segue_prep_on_stop segue_spell_on_stop sell_loot_skip_bank skinning skip_last_kill sliver_recast_delay spare_gem_pouch_container stance_override stances stealth_attack_aimed_action stomp_to_engage stop_hunting_if_bleeding stop_on_familiar_drag stop_on_high_threshold stop_on_low_threshold stop_to_burgle storage_containers stored_cambrinth strict_weapon_stance stun_skill stun_weapon stun_weapon_skill summoned_weapons summoned_weapons_adjective summoned_weapons_element summoned_weapons_ingot survival_exp_training_max_threshold symbiosis_learning_threshold telescope_name telescope_storage tessera_mindstates thanatology theurgy_supply_container tie_gem_pouches tk_ammo training_abilities training_spell_mana_threshold training_spells_combat_sorcery use_analyze_combos use_barb_combos use_harness_when_arcana_locked use_overrides_for_aiming_trainables use_stealth_attacks use_stealth_ranged use_weak_attacks using_light_crossbow waggle_sets war_stomp_on_cooldown warhorn warhorn_cooldown water_holder weapon_exp_training_max_threshold weapon_training whirlwind_trainables worn_trashcan worn_trashcan_verb zombie
)");
        QSet<QString> settings = QSet<QString>::fromList(
            values.simplified().split(QLatin1Char(' '), QString::SkipEmptyParts));
        settings.remove(QStringLiteral("cast_only_to_train"));
        settings.remove(QStringLiteral("runestone_storage"));
        return settings;
    }();
    const auto sectionForPath = [](const QString &path) {
        const QString lower = path.toLower();
        struct Section { QString id; QString label; int order; };
        if (lower.startsWith(QStringLiteral("character."))
                || lower.startsWith(QStringLiteral("traveler."))
                || lower == QStringLiteral("hometown")
                || lower == QStringLiteral("safe_room"))
            return Section{QStringLiteral("character"), QStringLiteral("Character"), 10};
        if (lower.startsWith(QStringLiteral("logging.")))
            return Section{QStringLiteral("logging"), QStringLiteral("Logging"), 20};
        if (lower.contains(QStringLiteral("afk")))
            return Section{QStringLiteral("afk"), QStringLiteral("AFK Monitor"), 30};
        if (lower.startsWith(QStringLiteral("gear_sets")))
            return Section{QStringLiteral("gear-sets"), QStringLiteral("Gear Sets"), 60};
        if (lower.contains(QStringLiteral("buff"))
                || lower.startsWith(QStringLiteral("waggle"))
                || lower.startsWith(QStringLiteral("osrel_"))
                || lower.contains(QStringLiteral("barbarian")))
            return Section{QStringLiteral("buffs"), QStringLiteral("Buffs"), 90};
        if (lower.startsWith(QStringLiteral("magic."))
                || lower.contains(QStringLiteral("spell"))
                || lower.contains(QStringLiteral("cambrinth"))
                || lower == QStringLiteral("prep_scaling_factor")
                || lower == QStringLiteral("use_harness_when_arcana_locked"))
            return Section{QStringLiteral("magic"), QStringLiteral("Magic"), 80};
        if (lower.contains(QStringLiteral("heal"))
                || lower.contains(QStringLiteral("medic"))
                || lower.contains(QStringLiteral("anatom")))
            return Section{QStringLiteral("healing"), QStringLiteral("Healing"), 100};
        if (lower.contains(QStringLiteral("craft"))
                || lower.contains(QStringLiteral("workorder"))
                || lower.contains(QStringLiteral("forge"))
                || lower.contains(QStringLiteral("sew"))
                || lower.contains(QStringLiteral("shape")))
            return Section{QStringLiteral("crafting"), QStringLiteral("Crafting"), 110};
        if (lower.contains(QStringLiteral("lock"))
                || lower.contains(QStringLiteral("pick"))
                || lower.contains(QStringLiteral("box")))
            return Section{QStringLiteral("locksmithing"), QStringLiteral("Locksmithing"), 140};
        if (lower.contains(QStringLiteral("burgle")))
            return Section{QStringLiteral("burgle"), QStringLiteral("Burgle"), 150};
        if (lower.contains(QStringLiteral("skin"))
                || lower.contains(QStringLiteral("bundle")))
            return Section{QStringLiteral("skinning"), QStringLiteral("Skinning"), 160};
        if (lower.contains(QStringLiteral("athletic"))
                || lower.contains(QStringLiteral("climb"))
                || lower.contains(QStringLiteral("outdoorsmanship"))
                || lower == QStringLiteral("forage_item"))
            return Section{QStringLiteral("athletics"), QStringLiteral("Athletics"), 170};
        if (lower.contains(QStringLiteral("tarantula")))
            return Section{QStringLiteral("tarantula"), QStringLiteral("Tarantula"), 180};
        if (lower.contains(QStringLiteral("performance"))
                || lower.contains(QStringLiteral("instrument")))
            return Section{QStringLiteral("performance"), QStringLiteral("Performance"), 190};
        if (lower.contains(QStringLiteral("loot"))
                || lower.contains(QStringLiteral("pouch"))
                || lower.contains(QStringLiteral("sell"))
                || lower.contains(QStringLiteral("bank")))
            return Section{QStringLiteral("loot"), QStringLiteral("Loot"), 120};
        if (lower.contains(QStringLiteral("almanac"))
                || lower.contains(QStringLiteral("astrology"))
                || lower.contains(QStringLiteral("telescope")))
            return Section{QStringLiteral("scholarship"),
                           QStringLiteral("Scholarship Training"), 200};
        if (lower == QStringLiteral("weapon_training")
                || lower == QStringLiteral("combat_gear")
                || lower == QStringLiteral("stances")
                || lower == QStringLiteral("hunting_info")
                || lower == QStringLiteral("training_abilities")
                || lower == QStringLiteral("offensive_spells")
                || lower == QStringLiteral("charged_maneuvers")
                || lower == QStringLiteral("attack_overrides")
                || lower == QStringLiteral("aim_fillers")
                || lower.startsWith(QStringLiteral("combat_"))
                || lower.startsWith(QStringLiteral("combat_trainer_")))
            return Section{QStringLiteral("combat"), QStringLiteral("Combat"), 70};
        if (combatSettings.contains(lower))
            return Section{QStringLiteral("combat"), QStringLiteral("Combat"), 70};

        // A missing presentation rule must never imply that a setting is a
        // combat option. Character is the temporary, deliberately neutral
        // home for preserved YAML values until a manifest gives them a real
        // section, label, and explanation.
        return Section{QStringLiteral("character"), QStringLiteral("Character"), 10};
    };
    const auto guildsForPath = [](const QString &path) {
        const QString lower = path.toLower();
        if (lower == QStringLiteral("aura_frequency")
                || lower == QStringLiteral("avtalia_array")
                || lower == QStringLiteral("tessera_mindstates"))
            return QStringList{QStringLiteral("Trader")};
        if (lower == QStringLiteral("pounce_on_cooldown")
                || lower == QStringLiteral("pounce_to_engage"))
            return QStringList{QStringLiteral("Ranger")};
        if (lower == QStringLiteral("khri_adaptation")
                || lower == QStringLiteral("kneel_khri")
                || lower == QStringLiteral("backstab")
                || lower == QStringLiteral("backstab_past_mindlock"))
            return QStringList{QStringLiteral("Thief")};
        if (lower.startsWith(QStringLiteral("barb_"))
                || lower.startsWith(QStringLiteral("flame_"))
                || lower == QStringLiteral("use_barb_combos")
                || lower == QStringLiteral("war_stomp_on_cooldown")
                || lower == QStringLiteral("stomp_to_engage")
                || lower == QStringLiteral("warhorn")
                || lower == QStringLiteral("warhorn_cooldown")
                || lower == QStringLiteral("roar_helm_noun"))
            return QStringList{QStringLiteral("Barbarian")};
        if (lower == QStringLiteral("battle_cries")
                || lower == QStringLiteral("battle_cry_cycle")
                || lower == QStringLiteral("battle_cry_cooldown"))
            return QStringList{QStringLiteral("Barbarian"),
                               QStringLiteral("Bard")};
        if (lower.startsWith(QStringLiteral("paladin_")))
            return QStringList{QStringLiteral("Paladin")};
        if (lower.startsWith(QStringLiteral("empath_"))
                || lower.startsWith(QStringLiteral("manipulate_"))
                || lower == QStringLiteral("permashocked"))
            return QStringList{QStringLiteral("Empath")};
        if (lower.startsWith(QStringLiteral("necro_"))
                || lower == QStringLiteral("necromancer_healing")
                || lower == QStringLiteral("thanatology")
                || lower == QStringLiteral("dissect_and_butcher")
                || lower == QStringLiteral("zombie")
                || lower == QStringLiteral("bonebug"))
            return QStringList{QStringLiteral("Necromancer")};
        if (lower == QStringLiteral("astrology_prediction_skills")
                || lower == QStringLiteral("have_telescope")
                || lower.startsWith(QStringLiteral("telescope_"))
                || lower == QStringLiteral("tk_ammo")
                || lower == QStringLiteral("sliver_recast_delay"))
            return QStringList{QStringLiteral("Moon Mage")};
        if (lower == QStringLiteral("theurgy_supply_container")
                || lower == QStringLiteral("prayer_mat")
                || lower == QStringLiteral("prayer_mat_container")
                || lower == QStringLiteral("last_rites")
                || lower.startsWith(QStringLiteral("osrel_")))
            return QStringList{QStringLiteral("Cleric")};
        return QStringList();
    };
    const auto friendlyLabel = [](const QString &path) {
        QStringList parts = path.split(QLatin1Char('.'), QString::SkipEmptyParts);
        QString label = parts.isEmpty() ? path : parts.last();
        label.replace(QLatin1Char('_'), QLatin1Char(' '));
        if (!label.isEmpty()) label[0] = label.at(0).toUpper();
        return label;
    };
    const auto helpForPath = [](const QString &path) {
        const QString lower = path.toLower();
        if (lower == QStringLiteral("weapon_training"))
            return QStringLiteral("Weapons used to train each weapon skill during combat.");
        if (lower == QStringLiteral("combat_trainer_loop_tick"))
            return QStringLiteral("Advanced: seconds between combat-trainer decision passes. The normal value is 0.1.");
        if (lower == QStringLiteral("forage_item"))
            return QStringLiteral("Item foraged when combat training includes Outdoorsmanship practice.");
        if (lower == QStringLiteral("prep_scaling_factor"))
            return QStringLiteral("Multiplier applied when automatically calculating spell preparation mana.");
        if (lower == QStringLiteral("almanac_noun"))
            return QStringLiteral("Noun used to identify the almanac used for training.");
        if (lower == QStringLiteral("astrology_prediction_skills"))
            return QStringLiteral("Skill categories selected when making Astrology predictions for training.");
        if (lower.startsWith(QStringLiteral("osrel_")))
            return QStringLiteral("Controls upkeep and mana handling for Osrel Meraud.");
        return QString();
    };

    std::function<void(const QString &, const QJsonValue &)> addValue;
    addValue = [&](const QString &path, const QJsonValue &value) {
        static const QSet<QString> retiredPaths = {
            QStringLiteral("pick"),
            QStringLiteral("pick.picking_box_sources"),
            QStringLiteral("pick.blacklist_container"),
            QStringLiteral("pick.too_hard_container"),
            QStringLiteral("picking_box_source"),
            QStringLiteral("use_lockpick_ring"),
            QStringLiteral("skip_lockpick_ring_refill"),
            QStringLiteral("lockpick_dismantle"),
            QStringLiteral("fill_pouch_with_box"),
            QStringLiteral("runestone_storage"),
            QStringLiteral("cast_only_to_train"),
            // Replaced by each buff's "Kneel if the khri is refused"
            // (Brachius 2026-10-16).
            QStringLiteral("kneel_khri"),
            QStringLiteral("pick.pick_quick_threshold"),
            QStringLiteral("pick.disarm_quick_threshold"),
            QStringLiteral("activities.pick_pick_quick_threshold"),
            QStringLiteral("activities.pick_disarm_quick_threshold")
        };
        if (retiredPaths.contains(path)) return;
        // A parked value belongs to its setting's editor, not to a field
        // of its own (2026-09-29).
        if (isParkedConfigurationId(path)) {
            const QString base = parkedConfigurationBase(path);
            if (!registered.contains(base)) addValue(base, value);
            return;
        }
        if (path == QStringLiteral("gear")
                || path == QStringLiteral("magic")
                || path == QStringLiteral("combat_gear")
                || path == QStringLiteral("master_train")
                || path == QStringLiteral("safe_room")
                || path == QStringLiteral("buff_spells")
                || path == QStringLiteral("buff_nonspells")
                || path == QStringLiteral("waggle_sets")
                || path == QStringLiteral("combat_buff_waggle")
                || path == QStringLiteral("prehunt_buff_waggle")
                || path == QStringLiteral("prehunt_buffing_room")
                || path == QStringLiteral("prehunt_buffs")
                || path == QStringLiteral("cambrinth")
                || path == QStringLiteral("cambrinth_cap")
                || path == QStringLiteral("cambrinth_items")
                || path == QStringLiteral("cambrinth_num_charges")
                || path == QStringLiteral("cambrinth_invoke_exact_amount")
                || path == QStringLiteral("stored_cambrinth")
                || path == QStringLiteral("dedicated_camb_use")
                || path == QStringLiteral("combat_trainer_buffs_force_cambrinth")
                || path == QStringLiteral("worn_trashcan")
                || path == QStringLiteral("worn_trashcan_verb")
                || path == QStringLiteral("activities.tendme_worn_trashcan")
                || path == QStringLiteral("activities.tendme_worn_trashcan_verb")
                || path == QStringLiteral("activities.outdoorsmanship_worn_trashcan")
                || path == QStringLiteral("activities.outdoorsmanship_worn_trashcan_verb")
                || path == QStringLiteral("activities.burgle_worn_trashcan")
                || path == QStringLiteral("activities.burgle_worn_trashcan_verb")
                || path == QStringLiteral("activities.gem_pouch_adjective")
                || path == QStringLiteral("activities.gem_pouch_noun")
                || path == QStringLiteral("activities.burgle_can_use_bin")
                || path == QStringLiteral("activities.tarantula_enabled")
                || path == QStringLiteral("activities.tarantula_debug")
                || path == QStringLiteral("activities.tarantula_hunt_stop_skills")
                || path == QStringLiteral("activities.tarantula_hunt_stop_threshold")
                || path == QStringLiteral("character.guild")
                || path == QStringLiteral("character.circle")
                || path == QStringLiteral("workorders.cash_on_hand")
                || path == QStringLiteral("crafting.forge_private_forge_cost")
                || path == QStringLiteral("activities.keep_denomination")
                || path == QStringLiteral("activities.safe_room.npc_currency")
                || path == QStringLiteral("traveler.facts")
                || path == QStringLiteral("hometown")
                || path == QStringLiteral("magic.known_spells")
                || path == QStringLiteral("character.known_spells")
                || path.endsWith(QStringLiteral(".known_spells"))
                || path.startsWith(QStringLiteral("commands."))) return;
        if (registered.contains(path)) return;
        const QString prefix = path + QLatin1Char('.');
        if (value.isObject() && !value.toObject().isEmpty()) {
            // Recurse only when a manifest/built-in field owns something
            // below this branch. Otherwise keep the YAML object intact and
            // let the generic structured editor show its named hierarchy.
            // Flattening every leaf erased essential context (for example a
            // buff spell's name, leaving several anonymous "Cambrinth: 20"
            // controls).
            bool hasRegisteredDescendant = false;
            for (const QString &fieldId : registered) {
                if (fieldId.startsWith(prefix)) {
                    hasRegisteredDescendant = true;
                    break;
                }
            }
            if (hasRegisteredDescendant) {
                const QJsonObject object = value.toObject();
                for (auto it = object.constBegin();
                     it != object.constEnd(); ++it)
                    addValue(prefix + it.key(), it.value());
                return;
            }
        }

        ConfigurationFieldSchema field;
        field.id = path;
        const auto section = sectionForPath(path);
        field.sectionId = section.id;
        field.sectionLabel = section.label;
        field.sectionOrder = section.order;
        if (path == QStringLiteral("weapon_training")) field.fieldOrder = 10;
        else if (path == QStringLiteral("combat_gear")) field.fieldOrder = 20;
        else if (path == QStringLiteral("stances")) field.fieldOrder = 30;
        else if (path == QStringLiteral("hunting_info")) field.fieldOrder = 40;
        else field.fieldOrder = 5000 + fields_.size();
        field.label = friendlyLabel(path);
        field.helpText = helpForPath(path);
        if (field.helpText.trimmed().isEmpty()) {
            field.helpText = QStringLiteral(
                "Legacy YAML setting '%1'. GrayDR preserves this value, but its current schema does not document the behavior. Leave it unchanged unless the setting has been verified against the owning script.")
                .arg(path);
        }
        // Preserved Lich base-profile values are inherited defaults. They
        // must remain globally readable with an optional character override,
        // not be copied into every character during reload.
        field.scope = ConfigurationFieldScope::GlobalAndCharacter;
        field.hasDefault = false;
        field.applicableGuilds = guildsForPath(path);
        if (value.isBool()) field.type = ConfigurationFieldType::Boolean;
        else if (value.isDouble()
                 && value.toDouble() == qint64(value.toDouble())) {
            field.type = ConfigurationFieldType::Integer;
            field.minimum = -1000000000;
            field.maximum = 1000000000;
        } else if (value.isDouble()) {
            field.type = ConfigurationFieldType::Number;
            field.valueSchema.insert(QStringLiteral("type"),
                                     QStringLiteral("number"));
        } else if (value.isString()) {
            field.type = ConfigurationFieldType::Text;
            field.maximumUtf8Bytes = 65536;
        } else {
            field.type = ConfigurationFieldType::Structured;
            field.valueSchema.insert(QStringLiteral("type"),
                                     QStringLiteral("any"));
            field.valueSchema.insert(QStringLiteral("label"), field.label);
        }
        fields_.append(field);
        fieldsById_.insert(field.id, field);
        registered.insert(field.id);
    };

    const QJsonObject global = document.value(QStringLiteral("global")).toObject();
    for (auto it = global.constBegin(); it != global.constEnd(); ++it)
        addValue(it.key(), it.value());
    const QJsonObject characters = document.value(
            QStringLiteral("characters")).toObject();
    for (const QJsonValue &characterValue : characters) {
        const QJsonObject character = characterValue.toObject();
        for (auto it = character.constBegin(); it != character.constEnd(); ++it) {
            if (it.key() == QStringLiteral("hunts")) {
                // A named hunt holds the same settings as the character; a
                // key that exists only inside a hunt still needs a Studio
                // field. The `hunts` branch itself is never a field.
                const QJsonObject hunts = it.value().toObject();
                for (const QJsonValue &huntValue : hunts) {
                    const QJsonObject hunt = huntValue.toObject();
                    for (auto entry = hunt.constBegin();
                         entry != hunt.constEnd(); ++entry)
                        addValue(entry.key(), entry.value());
                }
                continue;
            }
            addValue(it.key(), it.value());
        }
    }
}

QStringList UserConfigurationService::characterIds() const {
    QMutexLocker locker(&configMutex_);
    if (!store_.document().valid()) return {};
    QStringList ids = store_.document().root->value(
            QStringLiteral("characters")).toObject().keys();
    ids.sort(Qt::CaseInsensitive);
    return ids;
}

QStringList UserConfigurationService::huntIds(const QString &characterId) const {
    QMutexLocker locker(&configMutex_);
    if (!store_.document().valid()) return {};
    QStringList ids = store_.document().root->value(
            QStringLiteral("characters")).toObject()
            .value(characterId).toObject()
            .value(QStringLiteral("hunts")).toObject().keys();
    ids.sort(Qt::CaseInsensitive);
    return ids;
}

bool UserConfigurationService::huntExists(const QJsonObject &document,
                                          const Scope &scope) const {
    if (scope.hunt.isEmpty()) return true;
    const QJsonValue hunts = document.value(QStringLiteral("characters"))
            .toObject().value(scope.character).toObject()
            .value(QStringLiteral("hunts"));
    return hunts.isObject() && hunts.toObject().value(scope.hunt).isObject();
}

// Create (newHuntId empty, remove false), rename (newHuntId set), or remove
// one named hunt. Whole-document write like the gear/master-train editors;
// an empty hunt is kept as `{}` so the name survives until removed.
bool UserConfigurationService::saveHuntEdit(
        const QString &characterId, const QString &huntId,
        const QString &newHuntId, bool remove, QString *error) {
    QMutexLocker locker(&configMutex_);
    if (error) error->clear();
    if (!store_.document().valid()) {
        if (error) *error = QStringLiteral("configuration has not been loaded");
        return false;
    }
    if (characterId.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("character id is required");
        return false;
    }
    if (!validHuntId(huntId, error)) return false;
    if (!newHuntId.isEmpty() && !validHuntId(newHuntId, error)) return false;

    QJsonObject candidate = *store_.document().root;
    QJsonObject characters = candidate.value(
                QStringLiteral("characters")).toObject();
    QJsonObject scopeRoot = characters.value(characterId).toObject();
    QJsonObject hunts = scopeRoot.value(QStringLiteral("hunts")).toObject();

    if (remove) {
        if (!hunts.contains(huntId)) {
            if (error) *error = QStringLiteral("no hunt named '%1'").arg(huntId);
            return false;
        }
        hunts.remove(huntId);
    } else if (!newHuntId.isEmpty()) {
        if (!hunts.contains(huntId)) {
            if (error) *error = QStringLiteral("no hunt named '%1'").arg(huntId);
            return false;
        }
        if (newHuntId != huntId && hunts.contains(newHuntId)) {
            if (error) *error = QStringLiteral("a hunt named '%1' already exists").arg(newHuntId);
            return false;
        }
        const QJsonValue body = hunts.take(huntId);
        hunts.insert(newHuntId, body);
    } else {
        if (hunts.contains(huntId)) {
            if (error) *error = QStringLiteral("a hunt named '%1' already exists").arg(huntId);
            return false;
        }
        hunts.insert(huntId, QJsonObject());
    }

    if (hunts.isEmpty()) scopeRoot.remove(QStringLiteral("hunts"));
    else scopeRoot.insert(QStringLiteral("hunts"), hunts);
    if (scopeRoot.isEmpty()) characters.remove(characterId);
    else characters.insert(characterId, scopeRoot);
    if (characters.isEmpty()) candidate.remove(QStringLiteral("characters"));
    else candidate.insert(QStringLiteral("characters"), characters);

    const UserConfigurationOperationResult saved = store_.save(
            candidate,
            [this](const QJsonObject &document) {
                return validateDocument(document);
            });
    if (!saved.ok) {
        if (error) *error = diagnosticText(saved.diagnostic);
        return false;
    }
    return true;
}

bool UserConfigurationService::createHunt(const QString &characterId,
                                          const QString &huntId,
                                          QString *error) {
    if (!saveHuntEdit(characterId, huntId, QString(), false, error))
        return false;
    // Copy on create (Brachius 2026-09-24): a new hunt starts as a full copy of
    // the character's effective combat settings as they are right now, so
    // it is independent from then on and changing the main hunt never
    // changes it. Before this a hunt held only what was set on its page
    // and silently followed main for everything else (Croflux's backtrain
    // ran main's training abilities). Only the combat trainer's fields are
    // copied: those are the hunt settings.
    QList<ConfigurationEdit> edits;
    const QString characterScope = QStringLiteral("character:") + characterId;
    for (const ConfigurationFieldSchema &field : fields_) {
        if (field.manifestId != QStringLiteral("combat-trainer")) continue;
        if (field.scope == ConfigurationFieldScope::GlobalOnly) continue;
        const ConfigurationLookupResult value = lookup(characterScope, field.id);
        if (!value.ok() || !value.value.isValid()) continue;
        edits.append(ConfigurationEdit(field.id, value.value, false));
    }
    if (edits.isEmpty()) return true;
    const ConfigurationCommitResult copied = commit(
            ConfigurationService::huntScopeId(characterId, huntId),
            revision(), edits);
    if (!copied.committed) {
        if (error) {
            *error = copied.error.isEmpty()
                ? QStringLiteral("the hunt was created but the combat settings could not be copied into it")
                : copied.error;
        }
        return false;
    }
    return true;
}


bool UserConfigurationService::renameHunt(const QString &characterId,
                                          const QString &huntId,
                                          const QString &newHuntId,
                                          QString *error) {
    if (newHuntId.isEmpty()) {
        if (error) *error = QStringLiteral("hunt name is empty");
        return false;
    }
    return saveHuntEdit(characterId, huntId, newHuntId, false, error);
}

bool UserConfigurationService::removeHunt(const QString &characterId,
                                          const QString &huntId,
                                          QString *error) {
    return saveHuntEdit(characterId, huntId, QString(), true, error);
}

bool UserConfigurationService::migrateLegacyScopes(QString *error) {
    if (error) error->clear();
    if (!store_.document().valid()) return true;

    QJsonObject candidate = *store_.document().root;
    QJsonObject global = candidate.value(QStringLiteral("global")).toObject();
    QJsonObject characters = candidate.value(
            QStringLiteral("characters")).toObject();
    bool changed = false;

    // `shared` is the global layer a character inherits from (empty when
    // the scope being migrated IS the global layer).
    // "Command after cast" is gone (Brachius 2026-10-07): it duplicated
    // "Commands after each cast". A saved pet order becomes an after-list
    // line "command <order>", and the row names the pet it waited for
    // (Lich's hard-wired warrior) so the hunt still waits for it. Buff
    // rows and offensive-spell rows, in a character or a hunt layer.
    const auto foldPetCommandRows = [](QJsonObject *layer) {
        bool folded = false;
        const auto foldRow = [&folded](QJsonObject row) {
            if (!row.contains(QStringLiteral("command"))) return row;
            const QString order = row.value(QStringLiteral("command"))
                    .toString().trimmed();
            row.remove(QStringLiteral("command"));
            folded = true;
            if (order.isEmpty()) return row;
            QJsonArray after = row.value(QStringLiteral("after")).toArray();
            after.append(QStringLiteral("command ") + order);
            row.insert(QStringLiteral("after"), after);
            if (row.value(QStringLiteral("pet_type")).toString().trimmed().isEmpty())
                row.insert(QStringLiteral("pet_type"), QStringLiteral("warrior"));
            return row;
        };
        const auto foldList = [&foldRow](QJsonArray rows) {
            for (int index = 0; index < rows.size(); ++index) {
                if (rows.at(index).isObject())
                    rows.replace(index, foldRow(rows.at(index).toObject()));
            }
            return rows;
        };
        if (layer->value(QStringLiteral("offensive_spells")).isArray()) {
            layer->insert(QStringLiteral("offensive_spells"), foldList(
                layer->value(QStringLiteral("offensive_spells")).toArray()));
        }
        QJsonObject magic = layer->value(QStringLiteral("magic")).toObject();
        QJsonObject buffConfiguration = magic.value(
            QStringLiteral("buff_configuration")).toObject();
        QJsonObject sets = buffConfiguration.value(QStringLiteral("sets")).toObject();
        for (auto it = sets.begin(); it != sets.end(); ++it) {
            if (!it.value().isObject()) continue;
            QJsonObject set = it.value().toObject();
            if (!set.value(QStringLiteral("buffs")).isArray()) continue;
            set.insert(QStringLiteral("buffs"),
                       foldList(set.value(QStringLiteral("buffs")).toArray()));
            it.value() = set;
        }
        if (folded && !sets.isEmpty()) {
            buffConfiguration.insert(QStringLiteral("sets"), sets);
            magic.insert(QStringLiteral("buff_configuration"), buffConfiguration);
            layer->insert(QStringLiteral("magic"), magic);
        }
        return folded;
    };

    const auto migrateScope = [&changed, error](QJsonObject scope,
                                                const QString &scopeName,
                                                const QJsonObject &shared,
                                                bool *ok) {
        const auto promote = [&scope, &changed, error, scopeName, ok](
                const QString &oldPath, const QString &newPath,
                const std::function<QJsonValue(const QJsonValue&)> &convert) {
            const PathValue oldValue = valueAtPath(scope, oldPath);
            if (!oldValue.found) return;
            const QJsonValue converted = convert(oldValue.value);
            const PathValue current = valueAtPath(scope, newPath);
            if (current.found && current.value != converted) {
                if (error) *error = QStringLiteral(
                    "Cannot consolidate %1 in %2 because the legacy and canonical values differ.")
                    .arg(newPath, scopeName);
                *ok = false;
                return;
            }
            if (!current.found)
                scope = setAtPath(scope, newPath.split(QLatin1Char('.')), 0,
                                  converted);
            scope = removeAtPath(scope, oldPath.split(QLatin1Char('.')), 0);
            changed = true;
        };
        const auto identity = [](const QJsonValue &value) { return value; };
        const auto copperToPlatinum = [](const QJsonValue &value) {
            return QJsonValue(value.toDouble() / 10000.0);
        };
        const auto meaningfulText = [](const PathValue &value) {
            return value.found && value.value.isString()
                && !value.value.toString().trimmed().isEmpty();
        };
        const auto consolidateText = [&scope, &changed, error, scopeName,
                                      ok, meaningfulText](
                const QStringList &oldPaths, const QString &newPath) {
            PathValue canonical = valueAtPath(scope, newPath);
            QJsonValue chosen = canonical.value;
            bool haveChosen = meaningfulText(canonical);
            for (const QString &oldPath : oldPaths) {
                const PathValue legacy = valueAtPath(scope, oldPath);
                if (!meaningfulText(legacy)) continue;
                if (haveChosen && chosen.toString().trimmed()
                        != legacy.value.toString().trimmed()) {
                    if (error) *error = QStringLiteral(
                        "Cannot consolidate %1 in %2 because the legacy and canonical values differ.")
                        .arg(newPath, scopeName);
                    *ok = false;
                    return;
                }
                chosen = legacy.value;
                haveChosen = true;
            }
            if (haveChosen && !meaningfulText(canonical)) {
                scope = setAtPath(scope, newPath.split(QLatin1Char('.')), 0,
                                  chosen);
                changed = true;
            }
            for (const QString &oldPath : oldPaths) {
                if (!valueAtPath(scope, oldPath).found) continue;
                scope = removeAtPath(scope,
                    oldPath.split(QLatin1Char('.')), 0);
                changed = true;
            }
        };
        const auto consolidateValue = [&scope, &changed, error, scopeName,
                                       ok](const QString &oldPath,
                                           const QString &newPath) {
            const PathValue legacy = valueAtPath(scope, oldPath);
            if (!legacy.found) return;
            if (legacy.value.isNull() || legacy.value.isUndefined()) {
                scope = removeAtPath(scope,
                    oldPath.split(QLatin1Char('.')), 0);
                changed = true;
                return;
            }
            const PathValue canonical = valueAtPath(scope, newPath);
            if (canonical.found && !canonical.value.isNull()
                    && canonical.value != legacy.value) {
                if (error) *error = QStringLiteral(
                    "Cannot consolidate %1 in %2 because the legacy and canonical values differ.")
                    .arg(newPath, scopeName);
                *ok = false;
                return;
            }
            if (!canonical.found || canonical.value.isNull())
                scope = setAtPath(scope, newPath.split(QLatin1Char('.')), 0,
                                  legacy.value);
            scope = removeAtPath(scope,
                oldPath.split(QLatin1Char('.')), 0);
            changed = true;
        };
        const auto discardValue = [&scope, &changed](const QString &path) {
            if (!valueAtPath(scope, path).found) return;
            scope = removeAtPath(scope, path.split(QLatin1Char('.')), 0);
            changed = true;
        };
        const auto consolidateListText = [&scope, &changed, error, scopeName,
                                          ok](const QString &oldPath,
                                              const QString &newPath) {
            const PathValue legacy = valueAtPath(scope, oldPath);
            if (!legacy.found) return;
            QString converted;
            if (legacy.value.isArray()) {
                QStringList values;
                for (const QJsonValue &value : legacy.value.toArray())
                    if (value.isString() && !value.toString().trimmed().isEmpty())
                        values.append(value.toString().trimmed());
                converted = values.join(QStringLiteral("; "));
            } else if (legacy.value.isString()) {
                converted = legacy.value.toString().trimmed();
            }
            const PathValue canonical = valueAtPath(scope, newPath);
            if (!converted.isEmpty() && canonical.found
                    && !canonical.value.isNull()
                    && canonical.value.toString().trimmed() != converted) {
                if (error) *error = QStringLiteral(
                    "Cannot consolidate %1 in %2 because the legacy and canonical values differ.")
                    .arg(newPath, scopeName);
                *ok = false;
                return;
            }
            if (!converted.isEmpty()
                    && (!canonical.found || canonical.value.isNull()))
                scope = setAtPath(scope, newPath.split(QLatin1Char('.')), 0,
                                  converted);
            scope = removeAtPath(scope,
                oldPath.split(QLatin1Char('.')), 0);
            changed = true;
        };
        consolidateText({QStringLiteral("pick.picking_box_sources"),
                         QStringLiteral("picking_box_source")},
                        QStringLiteral("activities.pick_box_sources"));
        consolidateText({QStringLiteral("pick.blacklist_container")},
                        QStringLiteral("activities.pick_blacklist_container"));
        consolidateText({QStringLiteral("pick.too_hard_container")},
                        QStringLiteral("activities.pick_too_hard_container"));
        consolidateValue(QStringLiteral("use_lockpick_ring"),
                         QStringLiteral("activities.pick_use_lockpick_ring"));
        consolidateValue(QStringLiteral("skip_lockpick_ring_refill"),
                         QStringLiteral("activities.pick_skip_lockpick_ring_refill"));
        consolidateText({QStringLiteral("lockpick_dismantle")},
                        QStringLiteral("activities.pick_dismantle_type"));
        consolidateValue(QStringLiteral("fill_pouch_with_box"),
                         QStringLiteral("activities.pick_fill_pouch_with_box"));
        consolidateValue(QStringLiteral("stop_pick_on_mindlock"),
                         QStringLiteral("activities.pick_stop_on_mindlock"));
        consolidateValue(QStringLiteral("pick.use_glance"),
                         QStringLiteral("activities.pick_use_glance"));
        consolidateText({QStringLiteral("pick.assumed_difficulty")},
                        QStringLiteral("activities.pick_assumed_difficulty"));
        consolidateValue(QStringLiteral("pick.pick_normal_threshold"),
                         QStringLiteral("activities.pick_pick_normal_threshold"));
        consolidateValue(QStringLiteral("pick.pick_careful_threshold"),
                         QStringLiteral("activities.pick_pick_careful_threshold"));
        consolidateValue(QStringLiteral("pick.disarm_normal_threshold"),
                         QStringLiteral("activities.pick_disarm_normal_threshold"));
        consolidateValue(QStringLiteral("pick.disarm_careful_threshold"),
                         QStringLiteral("activities.pick_disarm_careful_threshold"));
        consolidateValue(QStringLiteral("pick.balance_lockpick_container"),
                         QStringLiteral("activities.pick_balance_lockpick_container"));
        consolidateValue(QStringLiteral("pick.trash_empty_boxes"),
                         QStringLiteral("activities.pick_trash_empty_boxes"));
        consolidateValue(QStringLiteral("pick.harvest_traps"),
                         QStringLiteral("activities.pick_harvest_traps"));
        consolidateValue(QStringLiteral("pick.tend_own_wounds"),
                         QStringLiteral("activities.pick_tend_own_wounds"));
        consolidateListText(QStringLiteral("pick.trap_blacklist"),
                            QStringLiteral("activities.pick_trap_blacklist"));
        consolidateListText(QStringLiteral("pick.trap_greylist"),
                            QStringLiteral("activities.pick_trap_greylist"));
        consolidateText({QStringLiteral("pick.component_container")},
                        QStringLiteral("activities.pick_component_container"));
        consolidateValue(QStringLiteral("pick.gemshop_room"),
                         QStringLiteral("activities.pick_gemshop_room"));
        consolidateText({QStringLiteral("pick.gemshop_npc")},
                        QStringLiteral("activities.pick_gemshop_npc"));
        consolidateText({QStringLiteral("pick.buff_bot_buff")},
                        QStringLiteral("activities.pick_buff_bot_buff"));
        consolidateValue(QStringLiteral("pick.picking_room_id"),
                         QStringLiteral("activities.pick_room"));
        consolidateValue(QStringLiteral("pick.disarm_too_hard_threshold"),
                         QStringLiteral("activities.pick_too_hard_threshold"));
        consolidateText({QStringLiteral("pick.gem_pouch_adjective")},
                        QStringLiteral("activities.pick_box_pouch_adjective"));
        consolidateValue(QStringLiteral("runestone_storage"),
                         QStringLiteral("magic.runestone_storage"));
        discardValue(QStringLiteral("pick.pick_quick_threshold"));
        discardValue(QStringLiteral("pick.disarm_quick_threshold"));
        discardValue(QStringLiteral("activities.pick_pick_quick_threshold"));
        discardValue(QStringLiteral("activities.pick_disarm_quick_threshold"));
        if (!*ok) return scope;
        promote(QStringLiteral("activities.gem_pouch_adjective"),
                QStringLiteral("gem_pouch_adjective"), identity);
        promote(QStringLiteral("activities.gem_pouch_noun"),
                QStringLiteral("gem_pouch_noun"), identity);
        const PathValue activitySafeRoom = valueAtPath(
            scope, QStringLiteral("activities.safe_room"));
        if (activitySafeRoom.found && activitySafeRoom.value.isDouble())
            promote(QStringLiteral("activities.safe_room"),
                    QStringLiteral("safe_room"), identity);
        promote(QStringLiteral("workorders.cash_on_hand"),
                QStringLiteral("workorders.cash_on_hand_platinum"),
                copperToPlatinum);
        promote(QStringLiteral("crafting.forge_private_forge_cost"),
                QStringLiteral("crafting.forge_private_forge_cost_platinum"),
                copperToPlatinum);
        promote(QStringLiteral("activities.safe_room.withdraw_amount"),
                QStringLiteral("activities.safe_room.withdraw_platinum"),
                copperToPlatinum);
        if (!*ok) return scope;

        QJsonObject activities = scope.value(QStringLiteral("activities")).toObject();
        const bool tarantulaEnabled = activities.value(
            QStringLiteral("tarantula_enabled")).toBool(false);
        const QJsonValue stopSkills = activities.value(
            QStringLiteral("tarantula_hunt_stop_skills"));
        const QJsonValue stopThreshold = activities.value(
            QStringLiteral("tarantula_hunt_stop_threshold"));
        if (tarantulaEnabled || !stopSkills.isUndefined()
                || !stopThreshold.isUndefined()) {
            QJsonObject master = scope.value(QStringLiteral("master_train")).toObject();
            QJsonArray plan = master.value(QStringLiteral("plan")).toArray();
            for (int index = 0; index < plan.size(); ++index) {
                if (!plan.at(index).isObject()) continue;
                QJsonObject step = plan.at(index).toObject();
                if (step.value(QStringLiteral("activity")).toString().compare(
                        QStringLiteral("hunt"), Qt::CaseInsensitive) != 0)
                    continue;
                if (tarantulaEnabled)
                    step.insert(QStringLiteral("tarantula"), true);
                if (!stopSkills.isUndefined() || !stopThreshold.isUndefined()) {
                    QJsonObject stop = step.value(
                        QStringLiteral("tarantula_stop")).toObject();
                    if (!stopSkills.isUndefined())
                        stop.insert(QStringLiteral("skills"), stopSkills);
                    if (!stopThreshold.isUndefined())
                        stop.insert(QStringLiteral("threshold"), stopThreshold);
                    step.insert(QStringLiteral("tarantula_stop"), stop);
                }
                plan.replace(index, step);
                master.insert(QStringLiteral("plan"), plan);
                scope.insert(QStringLiteral("master_train"), master);
                changed = true;
                break;
            }
        }
        for (const QString &key : {
                QStringLiteral("tarantula_enabled"),
                QStringLiteral("tarantula_debug"),
                QStringLiteral("tarantula_hunt_stop_skills"),
                QStringLiteral("tarantula_hunt_stop_threshold")}) {
            if (activities.contains(key)) {
                activities.remove(key);
                changed = true;
            }
        }
        if (activities.isEmpty()) scope.remove(QStringLiteral("activities"));
        else scope.insert(QStringLiteral("activities"), activities);

        // Buff sets (2026-09-30): each set is an object { cast_before,
        // buffs } so a set can say which scripts it is cast before. A bare
        // list is the old shape: wrap it, nothing else changes.
        QJsonObject magic = scope.value(QStringLiteral("magic")).toObject();
        QJsonObject buffConfiguration = magic.value(
            QStringLiteral("buff_configuration")).toObject();
        QJsonObject sets = buffConfiguration.value(QStringLiteral("sets")).toObject();
        bool setsChanged = false;
        for (auto it = sets.begin(); it != sets.end(); ++it) {
            if (!it.value().isArray()) continue;
            QJsonObject wrapped;
            wrapped.insert(QStringLiteral("buffs"), it.value());
            it.value() = wrapped;
            setsChanged = true;
        }
        if (setsChanged) {
            buffConfiguration.insert(QStringLiteral("sets"), sets);
            magic.insert(QStringLiteral("buff_configuration"), buffConfiguration);
            scope.insert(QStringLiteral("magic"), magic);
            changed = true;
        }
        QJsonObject character = scope.value(QStringLiteral("character")).toObject();
        if (character.contains(QStringLiteral("guild"))) {
            character.remove(QStringLiteral("guild"));
            changed = true;
        }
        if (character.contains(QStringLiteral("circle"))) {
            character.remove(QStringLiteral("circle"));
            changed = true;
        }
        if (character.isEmpty()) scope.remove(QStringLiteral("character"));
        else scope.insert(QStringLiteral("character"), character);

        // ---- Studio cleanup (Brachius 2026-10-04) ---------------------------
        // Dead and duplicate settings leave the file here, when it loads,
        // never by a hand edit of engine.yaml. None of these can fail.
        //
        // Sort auto head is gone completely; the remedy-herbs switch was
        // read by nothing; the old bare home town disagreed with the
        // Character page's (everyone's home town is the Character page's).
        discardValue(QStringLiteral("sort_auto_head"));
        discardValue(QStringLiteral("activities.sort_auto_head"));
        discardValue(QStringLiteral("workorders.override_store"));
        discardValue(QStringLiteral("hometown"));
        // More leftovers nothing uses (same day). The top-level cambrinth
        // values duplicated the Magic page's fields, which are now the only
        // ones the hunt reads; the call-diagnostics tool is gone; the rest
        // were read by nothing, or only through a dead alias. A value
        // parked by an unticked Studio box goes with its setting.
        for (const QString &dead : {
                QStringLiteral("diagnostics"),
                QStringLiteral("safety_exit_when_stunned"),
                QStringLiteral("safety_exit_on_bleeding"),
                QStringLiteral("storage_containers"),
                QStringLiteral("activities.pick_hindering_gear"),
                QStringLiteral("activities.first_aid_textbook"),
                QStringLiteral("activities.first_aid_instrument"),
                QStringLiteral("combat_trainer_buffs_force_cambrinth"),
                QStringLiteral("cambrinth"),
                QStringLiteral("cambrinth_cap"),
                QStringLiteral("cambrinth_invoke_exact_amount"),
                QStringLiteral("cambrinth_items"),
                QStringLiteral("cambrinth_num_charges"),
                QStringLiteral("magic.discern_refresh_minutes"),
                QStringLiteral("magic.custom_spell_prep"),
                QStringLiteral("magic.prep_scaling_factor"),
                // The Lich-shaped copy of the buff sets: the Buffs page
                // (magic.buff_configuration) is the only buff list, and
                // the Studio never showed this one.
                QStringLiteral("waggle_sets"),
                // The hunt's in-combat Empath healing is removed.
                QStringLiteral("empath_healing"),
                QStringLiteral("empath_vitality_threshold")}) {
            discardValue(dead);
            discardValue(dead + QStringLiteral("_disabled"));
        }

        // A second copy of one setting: the kept field wins. The copy's
        // value is carried over only when the kept field has none here and
        // the shared layer does not already say the same; then the copy
        // goes.
        const auto hasValue = [](const PathValue &value) {
            if (!value.found || value.value.isNull()
                    || value.value.isUndefined()) return false;
            if (value.value.isString())
                return !value.value.toString().trimmed().isEmpty();
            if (value.value.isArray()) return !value.value.toArray().isEmpty();
            if (value.value.isObject())
                return !value.value.toObject().isEmpty();
            return true;
        };
        const auto foldCopy = [&scope, &changed, &shared, hasValue](
                const QString &copyPath, const QString &keptPath) {
            const PathValue copy = valueAtPath(scope, copyPath);
            if (!copy.found) return;
            const PathValue kept = valueAtPath(scope, keptPath);
            const PathValue sharedKept = valueAtPath(shared, keptPath);
            if (hasValue(copy) && !hasValue(kept)
                    && !(sharedKept.found && sharedKept.value == copy.value)) {
                scope = setAtPath(scope, keptPath.split(QLatin1Char('.')), 0,
                                  copy.value);
            }
            scope = removeAtPath(scope, copyPath.split(QLatin1Char('.')), 0);
            changed = true;
        };
        // Burgle rooms are a list (Brachius 2026-11-05): a saved single room
        // becomes a list of one; a 0 meant none.
        {
            const PathValue burgleRoom = valueAtPath(
                scope, QStringLiteral("activities.burgle_room"));
            if (burgleRoom.found && burgleRoom.value.isDouble()) {
                const QStringList path = QStringLiteral(
                    "activities.burgle_room").split(QLatin1Char('.'));
                if (burgleRoom.value.toDouble() > 0.0) {
                    QJsonArray rooms;
                    rooms.append(burgleRoom.value);
                    scope = setAtPath(scope, path, 0, rooms);
                } else {
                    scope = removeAtPath(scope, path, 0);
                }
                changed = true;
            }
        }
        // One lockpick holder for burgle, pick and locksmithing.
        foldCopy(QStringLiteral("activities.burgle_lockpick_container"),
                 QStringLiteral("activities.pick_lockpick_container"));
        foldCopy(QStringLiteral("activities.locksmithing.lockpick_container"),
                 QStringLiteral("activities.pick_lockpick_container"));
        // Cleric ritual items, favor god, water holder and the ignored-NPC
        // list were asked for twice; the activity copies shadowed the
        // fields the hunt reads.
        for (const QString &name : {
                QStringLiteral("prayer_mat"),
                QStringLiteral("prayer_mat_container"),
                QStringLiteral("flint_lighter"),
                QStringLiteral("theurgy_supply_container"),
                QStringLiteral("water_holder"),
                QStringLiteral("favor_god"),
                QStringLiteral("ignored_npcs")}) {
            foldCopy(QStringLiteral("activities.") + name, name);
        }

        // One Ritual focus per character (Brachius 2026-10-06): the Magic
        // page's magic.ritual_focus {adjective, noun}, always worn. Buffs,
        // magic-training spells and healing spells each carried their own
        // focus; the first one found becomes the master when the master is
        // still empty, then every per-spell copy goes. The master's "kept"
        // choice (carried, tied_to) existed for one package and goes too.
        {
            const auto focusFrom = [](const QJsonValue &focus) {
                QJsonObject result;
                QString noun;
                QString adjective;
                if (focus.isObject()) {
                    const QJsonObject object = focus.toObject();
                    noun = object.value(QStringLiteral("noun")).toString().trimmed();
                    adjective = object.value(QStringLiteral("adjective")).toString().trimmed();
                } else if (focus.isString()) {
                    // Lich shape: one item string.
                    QStringList words = focus.toString().simplified().split(
                        QLatin1Char(' '), QString::SkipEmptyParts);
                    if (!words.isEmpty()) noun = words.takeLast();
                    adjective = words.join(QLatin1Char(' '));
                }
                if (noun.isEmpty()) return result;
                if (!adjective.isEmpty())
                    result.insert(QStringLiteral("adjective"), adjective);
                result.insert(QStringLiteral("noun"), noun);
                return result;
            };
            QJsonObject firstFocus;
            bool focusChanged = false;
            const auto stripFocus = [&firstFocus, &focusChanged, focusFrom](
                    QJsonObject entry) {
                if (firstFocus.isEmpty() && entry.contains(QStringLiteral("focus")))
                    firstFocus = focusFrom(entry.value(QStringLiteral("focus")));
                for (const QString &key : {
                        QStringLiteral("focus"), QStringLiteral("worn_focus"),
                        QStringLiteral("tied_focus"), QStringLiteral("sheathed_focus")}) {
                    if (entry.contains(key)) {
                        entry.remove(key);
                        focusChanged = true;
                    }
                }
                return entry;
            };
            QJsonObject magicSettings = scope.value(QStringLiteral("magic")).toObject();
            if (magicSettings.value(QStringLiteral("ritual_focus")).isObject()) {
                QJsonObject master = magicSettings.value(
                    QStringLiteral("ritual_focus")).toObject();
                for (const QString &key : {
                        QStringLiteral("carried"), QStringLiteral("tied_to")}) {
                    if (master.contains(key)) {
                        master.remove(key);
                        focusChanged = true;
                    }
                }
                magicSettings.insert(QStringLiteral("ritual_focus"), master);
            }
            QJsonObject buffSettings = magicSettings.value(
                QStringLiteral("buff_configuration")).toObject();
            QJsonObject buffSets = buffSettings.value(QStringLiteral("sets")).toObject();
            for (auto it = buffSets.begin(); it != buffSets.end(); ++it) {
                if (!it.value().isObject()) continue;
                QJsonObject set = it.value().toObject();
                QJsonArray buffs = set.value(QStringLiteral("buffs")).toArray();
                for (int index = 0; index < buffs.size(); ++index) {
                    if (buffs.at(index).isObject())
                        buffs.replace(index, stripFocus(buffs.at(index).toObject()));
                }
                set.insert(QStringLiteral("buffs"), buffs);
                it.value() = set;
            }
            QJsonObject training = magicSettings.value(QStringLiteral("training")).toObject();
            QJsonObject trainingSpells = training.value(QStringLiteral("spells")).toObject();
            for (auto it = trainingSpells.begin(); it != trainingSpells.end(); ++it) {
                if (it.value().isObject()) it.value() = stripFocus(it.value().toObject());
            }
            QJsonObject activitySettings = scope.value(QStringLiteral("activities")).toObject();
            QJsonObject healme = activitySettings.value(QStringLiteral("healme")).toObject();
            QJsonObject healingSpells = healme.value(QStringLiteral("spells")).toObject();
            for (auto it = healingSpells.begin(); it != healingSpells.end(); ++it) {
                if (it.value().isObject()) it.value() = stripFocus(it.value().toObject());
            }
            if (focusChanged) {
                if (!buffSets.isEmpty()) {
                    buffSettings.insert(QStringLiteral("sets"), buffSets);
                    magicSettings.insert(QStringLiteral("buff_configuration"), buffSettings);
                }
                if (!trainingSpells.isEmpty()) {
                    training.insert(QStringLiteral("spells"), trainingSpells);
                    magicSettings.insert(QStringLiteral("training"), training);
                }
                if (!healingSpells.isEmpty()) {
                    healme.insert(QStringLiteral("spells"), healingSpells);
                    activitySettings.insert(QStringLiteral("healme"), healme);
                    scope.insert(QStringLiteral("activities"), activitySettings);
                }
                const QJsonObject master = magicSettings.value(
                    QStringLiteral("ritual_focus")).toObject();
                if (!firstFocus.isEmpty()
                        && master.value(QStringLiteral("noun")).toString().trimmed().isEmpty())
                    magicSettings.insert(QStringLiteral("ritual_focus"), firstFocus);
                scope.insert(QStringLiteral("magic"), magicSettings);
                changed = true;
            }
        }

        // Money is whole platinum (Brachius 2026-10-06): a fraction saved from
        // the old 0.5 / 0.4 defaults rounds UP to whole platinum.
        for (const QString &path : {
                QStringLiteral("workorders.cash_on_hand_platinum"),
                QStringLiteral("activities.safe_room_healing.withdraw_platinum"),
                QStringLiteral("activities.bankbot_keep_platinum")}) {
            const PathValue platinum = valueAtPath(scope, path);
            if (!platinum.found || !platinum.value.isDouble()) continue;
            const double saved = platinum.value.toDouble();
            const double whole = std::ceil(saved);
            if (whole == saved) continue;
            scope = setAtPath(scope, path.split(QLatin1Char('.')), 0,
                              QJsonValue(static_cast<int>(whole)));
            changed = true;
        }

        // Tools and belts live on the Gear page only. Each Crafting-page
        // belt hands its short typed name ("carp belt") to the Gear belt
        // its tools are tied to; then the Crafting-page tool lists and
        // belts are dropped.
        {
            QJsonObject crafting = scope.value(QStringLiteral("crafting")).toObject();
            QJsonObject gear = scope.value(QStringLiteral("gear")).toObject();
            QJsonArray gearItems = gear.value(QStringLiteral("items")).toArray();
            QJsonArray gearBelts = gear.value(QStringLiteral("belts")).toArray();
            bool gearChanged = false;
            const auto wordsOf = [](const QString &text) {
                QString cleaned;
                for (const QChar character : text.toLower()) {
                    cleaned.append(character.isLetterOrNumber()
                                   || character == QLatin1Char('\'')
                                   || character == QLatin1Char('-')
                        ? character : QChar(QLatin1Char(' ')));
                }
                return cleaned.split(QLatin1Char(' '), QString::SkipEmptyParts);
            };
            for (const QString &key : {
                    QStringLiteral("forging_belt"),
                    QStringLiteral("outfitting_belt"),
                    QStringLiteral("engineering_belt"),
                    QStringLiteral("alchemy_belt"),
                    QStringLiteral("enchanting_belt")}) {
                const QJsonObject craftingBelt = crafting.value(key).toObject();
                const QString typed = craftingBelt.value(
                    QStringLiteral("name")).toString().simplified();
                if (typed.isEmpty()) continue;
                // Which Gear belt are this belt's tools tied to?
                QMap<QString, int> votes;
                QList<int> matchedRows;
                for (const QJsonValue &listed
                     : craftingBelt.value(QStringLiteral("items")).toArray()) {
                    const QStringList need = wordsOf(listed.toString());
                    if (need.isEmpty()) continue;
                    for (int row = 0; row < gearItems.size(); ++row) {
                        const QJsonObject item = gearItems.at(row).toObject();
                        if (item.value(QStringLiteral("category")).toString()
                                != QStringLiteral("tool")) continue;
                        const QString tied = item.value(
                            QStringLiteral("belt")).toString().trimmed();
                        if (tied.isEmpty()) continue;
                        const QStringList have = wordsOf(
                            item.value(QStringLiteral("adjective")).toString()
                            + QLatin1Char(' ')
                            + item.value(QStringLiteral("noun")).toString()
                            + QLatin1Char(' ')
                            + item.value(QStringLiteral("description")).toString());
                        bool every = true;
                        for (const QString &word : need)
                            if (!have.contains(word)) { every = false; break; }
                        if (!every) continue;
                        votes[tied] += 1;
                        if (!matchedRows.contains(row)) matchedRows.append(row);
                    }
                }
                if (votes.isEmpty()) continue;
                QString winner;
                int best = 0;
                for (auto vote = votes.constBegin(); vote != votes.constEnd();
                     ++vote) {
                    if (vote.value() > best) {
                        best = vote.value();
                        winner = vote.key();
                    }
                }
                // The same belt saved under another spelling on a tool row.
                for (const int row : matchedRows) {
                    QJsonObject item = gearItems.at(row).toObject();
                    if (item.value(QStringLiteral("belt")).toString() == winner)
                        continue;
                    item.insert(QStringLiteral("belt"), winner);
                    gearItems.replace(row, item);
                    gearChanged = true;
                }
                const int lastSpace = typed.lastIndexOf(QLatin1Char(' '));
                const QString typedAdjective = lastSpace < 0
                    ? QString() : typed.left(lastSpace);
                const QString typedNoun = lastSpace < 0
                    ? typed : typed.mid(lastSpace + 1);
                bool known = false;
                for (int index = 0; index < gearBelts.size(); ++index) {
                    QJsonObject belt = gearBelts.at(index).toObject();
                    if (belt.value(QStringLiteral("name")).toString() != winner)
                        continue;
                    known = true;
                    if (belt.value(QStringLiteral("adjective")).toString().isEmpty()
                            && belt.value(QStringLiteral("noun")).toString().isEmpty()) {
                        if (!typedAdjective.isEmpty())
                            belt.insert(QStringLiteral("adjective"), typedAdjective);
                        belt.insert(QStringLiteral("noun"), typedNoun);
                        gearBelts.replace(index, belt);
                        gearChanged = true;
                    }
                }
                if (!known) {
                    QJsonObject belt;
                    belt.insert(QStringLiteral("name"), winner);
                    if (!typedAdjective.isEmpty())
                        belt.insert(QStringLiteral("adjective"), typedAdjective);
                    belt.insert(QStringLiteral("noun"), typedNoun);
                    gearBelts.append(belt);
                    gearChanged = true;
                }
            }
            if (gearChanged) {
                // A belt row no tool is tied to any more and that carries
                // no typed words was only the other spelling.
                QJsonArray keptBelts;
                for (const QJsonValue &entry : gearBelts) {
                    const QJsonObject belt = entry.toObject();
                    const QString name = belt.value(
                        QStringLiteral("name")).toString();
                    bool used = !belt.value(QStringLiteral("noun")).toString().isEmpty();
                    for (const QJsonValue &itemValue : gearItems) {
                        if (used) break;
                        used = itemValue.toObject().value(
                            QStringLiteral("belt")).toString() == name;
                    }
                    if (used) keptBelts.append(belt);
                }
                gear.insert(QStringLiteral("items"), gearItems);
                if (keptBelts.isEmpty()) gear.remove(QStringLiteral("belts"));
                else gear.insert(QStringLiteral("belts"), keptBelts);
                scope.insert(QStringLiteral("gear"), gear);
                changed = true;
            }
            for (const QString &key : {
                    QStringLiteral("forging_belt"),
                    QStringLiteral("outfitting_belt"),
                    QStringLiteral("engineering_belt"),
                    QStringLiteral("alchemy_belt"),
                    QStringLiteral("enchanting_belt"),
                    QStringLiteral("forging_tools"),
                    QStringLiteral("outfitting_tools"),
                    QStringLiteral("engineering_tools"),
                    QStringLiteral("shaping_tools"),
                    QStringLiteral("carving_tools"),
                    QStringLiteral("tinkering_tools"),
                    QStringLiteral("alchemy_tools"),
                    QStringLiteral("enchanting_tools")}) {
                discardValue(QStringLiteral("crafting.") + key);
            }
        }
        return scope;
    };

    bool migrationOk = true;
    global = migrateScope(global, QStringLiteral("Global Settings"),
                          QJsonObject(), &migrationOk);
    if (!migrationOk) return false;
    for (auto iterator = characters.begin(); iterator != characters.end();
         ++iterator) {
        iterator.value() = migrateScope(iterator.value().toObject(),
            QStringLiteral("character %1").arg(iterator.key()), global,
            &migrationOk);
        if (!migrationOk) return false;
        // A hunt layer was made by copying the Combat page's fields, so a
        // removed Combat field can sit in one too.
        QJsonObject scopeObject = iterator.value().toObject();
        if (foldPetCommandRows(&scopeObject)) {
            iterator.value() = scopeObject;
            changed = true;
        }
        QJsonObject hunts = scopeObject.value(QStringLiteral("hunts")).toObject();
        bool huntsChanged = false;
        for (auto hunt = hunts.begin(); hunt != hunts.end(); ++hunt) {
            if (!hunt.value().isObject()) continue;
            QJsonObject layer = hunt.value().toObject();
            if (foldPetCommandRows(&layer)) huntsChanged = true;
            for (const QString &dead : {
                    QStringLiteral("empath_healing"),
                    QStringLiteral("empath_vitality_threshold"),
                    QStringLiteral("storage_containers"),
                    QStringLiteral("safety_exit_on_bleeding")}) {
                for (const QString &key
                     : {dead, dead + QStringLiteral("_disabled")}) {
                    if (!layer.contains(key)) continue;
                    layer.remove(key);
                    huntsChanged = true;
                }
            }
            hunt.value() = layer;
        }
        if (huntsChanged) {
            scopeObject.insert(QStringLiteral("hunts"), hunts);
            iterator.value() = scopeObject;
            changed = true;
        }
    }

    // Global values are the shared/default layer. Do not materialize them
    // into every character: doing so turns inherited defaults into apparent
    // character choices and fills every Studio override control.

    // Consolidate the old account flags and common traveler facts when the
    // production schema supplies the dedicated controls. Preserve any
    // uncommon facts verbatim.
    if (fieldsById_.contains(
            QStringLiteral("character.subscription_tier"))) {
      for (auto iterator = characters.begin(); iterator != characters.end();
           ++iterator) {
        QJsonObject character = iterator.value().toObject();
        QString subscription;
        const PathValue existingTier = valueAtPath(
                character, QStringLiteral("character.subscription_tier"));
        if (existingTier.found) subscription = existingTier.value.toString();
        const PathValue oldF2p = valueAtPath(
                character, QStringLiteral("character.f2p"));
        if (subscription.isEmpty() && oldF2p.found && oldF2p.value.isBool())
            subscription = oldF2p.value.toBool()
                ? QStringLiteral("f2p") : QStringLiteral("standard");

        const PathValue oldFacts = valueAtPath(
                character, QStringLiteral("traveler.facts"));
        QStringList retainedFacts;
        if (oldFacts.found && oldFacts.value.isString()) {
            const QStringList pairs = oldFacts.value.toString().split(
                    QLatin1Char(';'), QString::SkipEmptyParts);
            for (const QString &pair : pairs) {
                const int equals = pair.indexOf(QLatin1Char('='));
                if (equals <= 0) {
                    retainedFacts.append(pair.trimmed());
                    continue;
                }
                const QString key = pair.left(equals).trimmed().toLower();
                const QString value = pair.mid(equals + 1).trimmed();
                if (key == QStringLiteral("typeahead") && !value.isEmpty()
                        && !valueAtPath(character,
                            QStringLiteral("traveler.typeahead")).found) {
                    character = setAtPath(character,
                        {QStringLiteral("traveler"), QStringLiteral("typeahead")},
                        0, value);
                } else if (key == QStringLiteral("citizenship")
                        && !value.isEmpty() && !valueAtPath(character,
                            QStringLiteral("traveler.citizenship")).found) {
                    character = setAtPath(character,
                        {QStringLiteral("traveler"), QStringLiteral("citizenship")},
                        0, value);
                } else if (key == QStringLiteral("account")
                        && subscription.isEmpty()) {
                    subscription = value.toLower();
                } else if (key != QStringLiteral("athletics")) {
                    retainedFacts.append(pair.trimmed());
                }
            }
        }
        if (subscription.isEmpty()) subscription = QStringLiteral("standard");
        character = setAtPath(character,
            {QStringLiteral("character"), QStringLiteral("subscription_tier")},
            0, subscription);
        character = removeAtPath(character,
            {QStringLiteral("character"), QStringLiteral("f2p")}, 0);
        if (oldF2p.found || oldFacts.found || !existingTier.found) changed = true;
        if (retainedFacts.isEmpty()) {
            character = removeAtPath(character,
                {QStringLiteral("traveler"), QStringLiteral("facts")}, 0);
        } else {
            character = setAtPath(character,
                {QStringLiteral("traveler"), QStringLiteral("facts")}, 0,
                retainedFacts.join(QStringLiteral("; ")));
        }
          iterator.value() = character;
      }
    }

    // Conversely, settings now declared genuinely Global may have been saved
    // under one or more characters. They can be promoted only when those
    // legacy values agree; conflicting values need an explicit user choice.
    for (const ConfigurationFieldSchema &field : fields_) {
        if (field.scope != ConfigurationFieldScope::GlobalOnly) continue;
        const PathValue existingGlobal = valueAtPath(global, field.id);
        QJsonValue promoted;
        bool havePromoted = existingGlobal.found;
        if (havePromoted) promoted = existingGlobal.value;
        for (auto iterator = characters.begin(); iterator != characters.end();
             ++iterator) {
            QJsonObject character = iterator.value().toObject();
            const PathValue legacy = valueAtPath(character, field.id);
            if (!legacy.found) continue;
            if (havePromoted && legacy.value != promoted) {
                if (error) {
                    *error = QStringLiteral(
                        "Cannot migrate %1 to Global Settings because saved "
                        "character values differ.").arg(field.label);
                }
                return false;
            }
            promoted = legacy.value;
            havePromoted = true;
            character = removeAtPath(
                    character, field.id.split(QLatin1Char('.')), 0);
            iterator.value() = character;
            changed = true;
        }
        if (!existingGlobal.found && havePromoted) {
            global = setAtPath(global, field.id.split(QLatin1Char('.')), 0,
                               promoted);
        }
    }

    if (!changed) return true;
    if (global.isEmpty()) candidate.remove(QStringLiteral("global"));
    else candidate.insert(QStringLiteral("global"), global);
    if (characters.isEmpty()) candidate.remove(QStringLiteral("characters"));
    else candidate.insert(QStringLiteral("characters"), characters);

    const UserConfigurationOperationResult saved = store_.save(
            candidate, [this](const QJsonObject &document) {
                return validateDocument(document);
            });
    if (!saved.ok) {
        if (error) *error = diagnosticText(saved.diagnostic);
        return false;
    }
    return true;
}

UserConfigurationService::Scope UserConfigurationService::parseScope(
        const QString &scopeId) const {
    Scope scope;
    scope.id = scopeId;
    if (scopeId == QStringLiteral("global")) {
        scope.valid = true;
        scope.global = true;
        scope.label = QStringLiteral("Global");
        return scope;
    }
    const QString prefix = QStringLiteral("character:");
    if (!scopeId.startsWith(prefix))
        return scope;
    scope.character = scopeId.mid(prefix.size());
    // "character:<id>/hunt:<hunt>" selects the named hunt's layer.
    const QString huntMarker = QStringLiteral("/hunt:");
    const int huntAt = scope.character.indexOf(huntMarker);
    if (huntAt >= 0) {
        scope.hunt = scope.character.mid(huntAt + huntMarker.size());
        scope.character = scope.character.left(huntAt);
        if (!validHuntId(scope.hunt)) return scope;
    }
    if (scope.character.isEmpty() ||
            scope.character.toUtf8().size() > 128 ||
            scope.character.contains(QLatin1Char(':')) ||
            scope.character.contains(QLatin1Char('/')))
        return scope;
    scope.valid = true;
    scope.label = scope.hunt.isEmpty()
            ? scope.character
            : QStringLiteral("%1 / %2").arg(scope.character, scope.hunt);
    return scope;
}

namespace {

// Layers for one scope, outermost first. GlobalOnly/global handling stays
// in the callers; this is the character-or-hunt chain.
QList<Layer> layersFor(const QJsonObject &root, const QString &character,
                       const QString &hunt, const QString &fieldId,
                       bool includeGlobal, const QString &characterLabel,
                       const QString &huntLabel) {
    QList<Layer> layers;
    if (includeGlobal) {
        layers.append(Layer{QStringLiteral("Global setting"), valueAtPath(
                root.value(QStringLiteral("global")).toObject(), fieldId)});
    }
    const QJsonObject characterRoot = root.value(QStringLiteral("characters"))
            .toObject().value(character).toObject();
    layers.append(Layer{characterLabel, valueAtPath(characterRoot, fieldId)});
    if (!hunt.isEmpty()) {
        const QJsonObject huntRoot = characterRoot.value(
                QStringLiteral("hunts")).toObject().value(hunt).toObject();
        layers.append(Layer{huntLabel, valueAtPath(huntRoot, fieldId)});
    }
    return layers;
}

} // namespace

ConfigurationValidationIssue UserConfigurationService::validateFieldValue(
        const ConfigurationFieldSchema &field,
        const QVariant &value) const {
    switch (field.type) {
    case ConfigurationFieldType::Boolean:
        if (value.type() != QVariant::Bool) {
            return issue(field.id, QStringLiteral("invalid_type"),
                         QStringLiteral("%1 must be true or false.").arg(field.label));
        }
        break;
    case ConfigurationFieldType::Integer: {
        double number = 0.0;
        if (!isIntegralVariant(value, &number)) {
            return issue(field.id, QStringLiteral("invalid_type"),
                         QStringLiteral("%1 must be a whole number.").arg(field.label));
        }
        if (number < static_cast<double>(field.minimum) ||
                number > static_cast<double>(field.maximum)) {
            return issue(field.id, QStringLiteral("out_of_range"),
                         QStringLiteral("%1 must be between %2 and %3.")
                         .arg(field.label).arg(field.minimum).arg(field.maximum));
        }
        break;
    }
    case ConfigurationFieldType::Number: {
        if (field.valueSchema.isEmpty()) {
            bool ok = false;
            const double number = value.toDouble(&ok);
            if (!ok || !std::isfinite(number)) {
                return issue(field.id, QStringLiteral("invalid_type"),
                             QStringLiteral("%1 must be a number.")
                             .arg(field.label));
            }
            if (number < static_cast<double>(field.minimum)
                    || number > static_cast<double>(field.maximum)) {
                return issue(field.id, QStringLiteral("out_of_range"),
                             QStringLiteral("%1 is outside the supported range.")
                             .arg(field.label));
            }
            break;
        }
        return validateSchemaValue(field.id, field.label, field.valueSchema,
                                   QJsonValue::fromVariant(value));
    }
    case ConfigurationFieldType::Text:
        if (value.type() != QVariant::String) {
            return issue(field.id, QStringLiteral("invalid_type"),
                         QStringLiteral("%1 must be text.").arg(field.label));
        }
        if (value.toString().toUtf8().size() > field.maximumUtf8Bytes) {
            return issue(field.id, QStringLiteral("text_too_large"),
                         QStringLiteral("%1 is too long.").arg(field.label));
        }
        break;
    case ConfigurationFieldType::Choice: {
        if (value.type() != QVariant::String) {
            return issue(field.id, QStringLiteral("invalid_type"),
                         QStringLiteral("%1 must be one of its listed choices.")
                         .arg(field.label));
        }
        bool found = false;
        for (const ConfigurationChoice &choice : field.choices)
            found = found || choice.value == value.toString();
        if (!found) {
            return issue(field.id, QStringLiteral("invalid_choice"),
                         QStringLiteral("%1 is not a supported choice.").arg(field.label));
        }
        break;
    }
    case ConfigurationFieldType::Structured:
        return validateSchemaValue(field.id, field.label, field.valueSchema,
                                   QJsonValue::fromVariant(value));
    }
    return ConfigurationValidationIssue();
}

UserYamlDiagnostic UserConfigurationService::validateDocument(
        const QJsonObject &document) const {
    const QJsonValue version = document.value(QStringLiteral("schema_version"));
    if (!version.isDouble() || version.toDouble() != 1.0) {
        return schemaDiagnostic(
                QStringLiteral("unsupported_schema_version"),
                QStringLiteral("engine.yaml schema_version must be 1"));
    }

    const QJsonValue globalValue = document.value(QStringLiteral("global"));
    if (!globalValue.isUndefined() && !globalValue.isObject()) {
        return schemaDiagnostic(QStringLiteral("invalid_global_scope"),
                                QStringLiteral("engine.yaml global must be a mapping"));
    }
    const QJsonObject global = globalValue.toObject();

    const QJsonValue charactersValue = document.value(QStringLiteral("characters"));
    if (!charactersValue.isUndefined() && !charactersValue.isObject()) {
        return schemaDiagnostic(QStringLiteral("invalid_characters_scope"),
                                QStringLiteral("engine.yaml characters must be a mapping"));
    }
    const QJsonObject characters = charactersValue.toObject();
    for (auto iterator = characters.constBegin(); iterator != characters.constEnd(); ++iterator) {
        if (iterator.key().isEmpty() || iterator.key().toUtf8().size() > 128 ||
                !iterator.value().isObject()) {
            return schemaDiagnostic(
                    QStringLiteral("invalid_character_scope"),
                    QStringLiteral("Character settings for %1 must be a mapping")
                    .arg(iterator.key()));
        }
        // Named hunts: characters.<id>.hunts.<hunt> is a mapping of
        // settings; the name is a YAML key and a master-train argument.
        const QJsonValue hunts = iterator.value().toObject().value(
                QStringLiteral("hunts"));
        if (hunts.isUndefined() || hunts.isNull()) continue;
        if (!hunts.isObject()) {
            return schemaDiagnostic(
                    QStringLiteral("invalid_hunt_scope"),
                    QStringLiteral("hunts for %1 must be a mapping of hunt names")
                    .arg(iterator.key()));
        }
        const QJsonObject huntMap = hunts.toObject();
        for (auto hunt = huntMap.constBegin(); hunt != huntMap.constEnd(); ++hunt) {
            QString why;
            if (!validHuntId(hunt.key(), &why)) {
                return schemaDiagnostic(
                        QStringLiteral("invalid_hunt_scope"),
                        QStringLiteral("%1 (character %2)").arg(why, iterator.key()));
            }
            if (!hunt.value().isObject()) {
                return schemaDiagnostic(
                        QStringLiteral("invalid_hunt_scope"),
                        QStringLiteral("Hunt settings for %1 / %2 must be a mapping")
                        .arg(iterator.key(), hunt.key()));
            }
        }
    }
    // Individual invalid settings are quarantined by their own editor and
    // typed lookup. They must not prevent every unrelated Studio page from
    // opening. Saves still validate every field being changed.
    return UserYamlDiagnostic();
}

ConfigurationScopeSnapshot UserConfigurationService::snapshot(
        const QString &scopeId, QString *error) {
    QMutexLocker locker(&configMutex_);
    if (error)
        error->clear();
    ConfigurationScopeSnapshot snapshot;
    const Scope scope = parseScope(scopeId);
    if (!scope.valid) {
        if (error)
            *error = QStringLiteral("Unknown configuration scope: %1").arg(scopeId);
        return snapshot;
    }
    const ConfigurationDocument document = store_.document();
    if (!document.valid()) {
        if (error)
            *error = !schemaError_.isEmpty()
                    ? schemaError_
                    : (!lastError_.isEmpty()
                       ? lastError_
                       : QStringLiteral("No valid engine.yaml revision is loaded."));
        return snapshot;
    }

    if (!huntExists(*document.root, scope)) {
        if (error)
            *error = QStringLiteral("%1 has no hunt named '%2'")
                    .arg(scope.character, scope.hunt);
        return snapshot;
    }

    snapshot.scopeId = scope.id;
    snapshot.scopeLabel = scope.label;
    snapshot.revision = document.revision;
    for (const ConfigurationFieldSchema &field : fields_) {
        const bool belongs = scope.global
                ? field.scope != ConfigurationFieldScope::CharacterOnly
                : field.scope != ConfigurationFieldScope::GlobalOnly;
        if (belongs) snapshot.fields.append(field);
    }
    const QJsonObject global = document.root->value(
            QStringLiteral("global")).toObject();

    for (const ConfigurationFieldSchema &field : snapshot.fields) {
        if (scope.global) {
            const PathValue globalPath = valueAtPath(global, field.id);
            const QVariant fallback = field.hasDefault
                    ? field.defaultValue : QVariant();
            EffectiveConfigurationValue configured(
                    globalPath.found ? globalPath.value.toVariant() : fallback,
                    globalPath.found ? globalPath.value.toVariant() : QVariant(),
                    globalPath.found,
                    globalPath.found ? QStringLiteral("Global setting")
                                     : QStringLiteral("Default"),
                    fallback, QStringLiteral("Default"));
            const PathValue parked = valueAtPath(
                    global, parkedConfigurationId(field.id));
            if (parked.found) {
                configured.parkedValue = parked.value.toVariant();
                configured.hasParkedValue = true;
            }
            snapshot.values.insert(field.id, configured);
            continue;
        }

        // Same schema-aware inheritance as lookup(), so the Studio shows
        // the mapping the character (or hunt) saved, not a merge. In a hunt
        // scope the "inherited" value is the character's effective value.
        const QList<Layer> layers = layersFor(
                *document.root, scope.character, scope.hunt, field.id, true,
                scope.character, scope.label);
        const QJsonObject schema = field.valueSchema;
        const LayeredValue resolved = resolveLayers(
                layers, [&schema](const QJsonObject &base, const QJsonObject &overlay) {
                    return inheritObjectBySchema(base, overlay, schema);
                });
        const PathValue globalPath = layers.first().path;
        const QVariant builtIn = field.hasDefault
                ? field.defaultValue : QVariant();
        const QVariant effective = resolved.found
                ? resolved.value.toVariant() : builtIn;
        const QVariant inherited = resolved.inheritedFound
                ? resolved.inherited.toVariant() : builtIn;
        const QString inheritedSource = resolved.inheritedFound
                ? resolved.inheritedSourceLabel : QStringLiteral("Default");
        EffectiveConfigurationValue configured(
                effective,
                resolved.localFound ? layers.last().path.value.toVariant()
                                    : QVariant(),
                resolved.localFound,
                resolved.found ? resolved.sourceLabel : QStringLiteral("Default"),
                inherited, inheritedSource);
        configured.globalValue = globalPath.found
                ? globalPath.value.toVariant() : QVariant();
        configured.hasGlobalValue = globalPath.found;
        // The scope's own parked value sits beside the setting, in the
        // innermost layer only (a hunt never inherits the character's).
        const QList<Layer> parkedLayers = layersFor(
                *document.root, scope.character, scope.hunt,
                parkedConfigurationId(field.id), false,
                scope.character, scope.label);
        if (!parkedLayers.isEmpty() && parkedLayers.last().path.found) {
            configured.parkedValue = parkedLayers.last().path.value.toVariant();
            configured.hasParkedValue = true;
        }
        snapshot.values.insert(field.id, configured);
    }
    return snapshot;
}

ConfigurationLookupResult UserConfigurationService::lookup(
        const QString &scopeId, const QString &fieldId) {
    QMutexLocker locker(&configMutex_);
    const Scope scope = parseScope(scopeId);
    if (!scope.valid) {
        return ConfigurationLookupResult::failure(
                ConfigurationReadError::UnknownScope,
                QStringLiteral("Unknown configuration scope: %1").arg(scopeId));
    }
    const ConfigurationDocument document = store_.document();
    if (!document.valid()) {
        return ConfigurationLookupResult::failure(
                ConfigurationReadError::Unavailable,
                !schemaError_.isEmpty()
                    ? schemaError_
                    : (!lastError_.isEmpty()
                       ? lastError_
                       : QStringLiteral("No valid engine.yaml revision is loaded.")));
    }

    if (!huntExists(*document.root, scope)) {
        return ConfigurationLookupResult::failure(
                ConfigurationReadError::UnknownScope,
                QStringLiteral("%1 has no hunt named '%2'")
                .arg(scope.character, scope.hunt));
    }

    ConfigurationLookupResult result;
    result.revision = document.revision;

    // Script configuration is deliberately open-ended. Registered fields add
    // validation, defaults, and friendly Studio controls, but they are not an
    // allow-list for Lua. This mirrors Lich's effective character settings:
    // character values override global values and mappings/lists remain data.
    if (!fieldsById_.contains(fieldId)) {
        const QJsonObject global = document.root->value(
                QStringLiteral("global")).toObject();
        if (scope.global) {
            const PathValue path = valueAtPath(global, fieldId);
            if (!path.found) {
                return ConfigurationLookupResult::failure(
                        ConfigurationReadError::UnknownField);
            }
            result.value = path.value.toVariant();
            result.hasLocalOverride = true;
            result.sourceLabel = QStringLiteral("Global setting");
            return result;
        }

        const LayeredValue resolved = resolveLayers(
                layersFor(*document.root, scope.character, scope.hunt, fieldId,
                          true, scope.character, scope.label),
                [](const QJsonObject &base, const QJsonObject &overlay) {
                    return QJsonValue(overlayObjects(base, overlay));
                });
        if (resolved.invalidContainer || !resolved.found) {
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::UnknownField);
        }
        result.value = resolved.value.isObject()
                ? QVariant(resolved.value.toObject().toVariantMap())
                : resolved.value.toVariant();
        result.hasLocalOverride = resolved.localFound;
        result.sourceLabel = resolved.sourceLabel;
        return result;
    }

    const ConfigurationFieldSchema field = fieldsById_.value(fieldId);
    if (field.scope == ConfigurationFieldScope::GlobalOnly || scope.global) {
        if (scope.global && field.scope == ConfigurationFieldScope::CharacterOnly) {
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::UnknownField,
                    QStringLiteral("%1 is a character setting").arg(field.label));
        }
        const PathValue globalPath = valueAtPath(
                document.root->value(QStringLiteral("global")).toObject(),
                field.id);
        if (!globalPath.found && !field.hasDefault) {
            return ConfigurationLookupResult::failure(
                    ConfigurationReadError::UnknownField);
        }
        result.value = globalPath.found ? globalPath.value.toVariant()
                                        : field.defaultValue;
        result.hasLocalOverride = globalPath.found;
        result.sourceLabel = globalPath.found
                ? QStringLiteral("Global setting") : QStringLiteral("Default");
        const ConfigurationValidationIssue validation =
                validateFieldValue(field, result.value);
        if (!validation.code.isEmpty()) {
            return ConfigurationLookupResult::failure(
                ConfigurationReadError::InvalidValue, validation.message);
        }
        return result;
    }
    // Schema-aware inheritance (see inheritObjectBySchema): a `map` field's
    // character value replaces the global one, an `object` field's
    // properties inherit one by one; a hunt layer applies the same rule on
    // top of the character's effective value.
    const QJsonObject schema = field.valueSchema;
    const LayeredValue resolved = resolveLayers(
            layersFor(*document.root, scope.character, scope.hunt, field.id,
                      field.scope == ConfigurationFieldScope::GlobalAndCharacter,
                      scope.character, scope.label),
            [&schema](const QJsonObject &base, const QJsonObject &overlay) {
                return inheritObjectBySchema(base, overlay, schema);
            });
    if (!resolved.found && !field.hasDefault) {
        return ConfigurationLookupResult::failure(
                ConfigurationReadError::UnknownField);
    }
    result.value = resolved.found ? resolved.value.toVariant()
                                  : field.defaultValue;
    result.hasLocalOverride = resolved.localFound;
    result.sourceLabel = resolved.found ? resolved.sourceLabel
                                        : QStringLiteral("Default");
    const ConfigurationValidationIssue validation =
            validateFieldValue(field, result.value);
    if (!validation.code.isEmpty()) {
        return ConfigurationLookupResult::failure(
            ConfigurationReadError::InvalidValue, validation.message);
    }
    return result;
}

QList<ConfigurationValidationIssue> UserConfigurationService::validate(
        const QString &scopeId, quint64 baseRevision,
        const QList<ConfigurationEdit> &edits) {
    QMutexLocker locker(&configMutex_);
    QList<ConfigurationValidationIssue> issues;
    const Scope scope = parseScope(scopeId);
    if (!scope.valid) {
        issues.append(issue(QString(), QStringLiteral("unknown_scope"),
                            QStringLiteral("Unknown configuration scope: %1")
                            .arg(scopeId)));
        return issues;
    }
    if (!store_.document().valid()) {
        issues.append(issue(QString(), QStringLiteral("no_active_revision"),
                            QStringLiteral("No valid engine.yaml revision is loaded.")));
        return issues;
    }
    if (baseRevision != store_.revision()) {
        issues.append(issue(QString(), QStringLiteral("stale_revision"),
                            QStringLiteral("Configuration changed; Reload before saving.")));
        return issues;
    }
    if (!huntExists(*store_.document().root, scope)) {
        issues.append(issue(QString(), QStringLiteral("unknown_scope"),
                            QStringLiteral("%1 has no hunt named '%2'")
                            .arg(scope.character, scope.hunt)));
        return issues;
    }

    QSet<QString> edited;
    for (const ConfigurationEdit &edit : edits) {
        if (edited.contains(edit.fieldId)) {
            issues.append(issue(edit.fieldId, QStringLiteral("duplicate_edit"),
                                QStringLiteral("A setting was edited more than once.")));
            continue;
        }
        edited.insert(edit.fieldId);
        // A parked value ("<id>_disabled", 2026-09-29) is checked like the
        // setting it belongs to; removing it never trips "required".
        const bool parked = isParkedConfigurationId(edit.fieldId)
                && fieldsById_.contains(parkedConfigurationBase(edit.fieldId));
        const QString baseId = parked ? parkedConfigurationBase(edit.fieldId)
                                      : edit.fieldId;
        if (!fieldsById_.contains(baseId)) {
            issues.append(issue(edit.fieldId, QStringLiteral("unknown_field"),
                                QStringLiteral("Unknown configuration setting: %1")
                                .arg(edit.fieldId)));
            continue;
        }
        const ConfigurationFieldSchema field = fieldsById_.value(baseId);
        const bool correctScope = scope.global
                ? field.scope != ConfigurationFieldScope::CharacterOnly
                : field.scope != ConfigurationFieldScope::GlobalOnly;
        if (!correctScope) {
            issues.append(issue(edit.fieldId, QStringLiteral("wrong_scope"),
                                QStringLiteral("%1 is not part of this settings section.")
                                .arg(field.label)));
            continue;
        }
        // A hunt dropping its value falls back to the character, so only
        // a character-level removal can leave a required field unset.
        if (edit.removeOverride && field.required && !parked && !scope.global
                && scope.hunt.isEmpty()) {
            issues.append(issue(edit.fieldId, QStringLiteral("required"),
                                QStringLiteral("%1 is required for this character.")
                                .arg(field.label)));
            continue;
        }
        if (!edit.removeOverride) {
            const ConfigurationValidationIssue validation =
                    validateFieldValue(field, edit.value);
            if (!validation.code.isEmpty())
                issues.append(validation);
        }
    }
    return issues;
}

ConfigurationCommitResult UserConfigurationService::commit(
        const QString &scopeId, quint64 baseRevision,
        const QList<ConfigurationEdit> &edits) {
    QMutexLocker locker(&configMutex_);
    if (baseRevision != store_.revision()) {
        return ConfigurationCommitResult(
                false, true, store_.revision(), {},
                QStringLiteral("Configuration changed; Reload before saving."));
    }
    const QList<ConfigurationValidationIssue> issues =
            validate(scopeId, baseRevision, edits);
    if (!issues.isEmpty()) {
        return ConfigurationCommitResult(
                false, false, store_.revision(), issues, QString());
    }

    const Scope scope = parseScope(scopeId);
    for (int attempt = 0; ; ++attempt) {
        const QJsonObject candidate = applyEdits(
                *store_.document().root, scope, edits);

        const UserConfigurationOperationResult saved = store_.save(
                candidate,
                [this](const QJsonObject &document) {
                    return validateDocument(document);
                });
        if (saved.ok) {
            return ConfigurationCommitResult(
                    true, false, saved.revision, {}, QString());
        }
        const bool externalConflict =
            saved.diagnostic.code == QStringLiteral("external_change");
        if (!externalConflict || attempt >= 1) {
            return ConfigurationCommitResult(
                    false, externalConflict, saved.revision, {},
                    diagnosticText(saved.diagnostic));
        }
        // Another GrayDR window saved engine.yaml since this service last
        // read it. These edits are per-field diffs, so rebase instead of
        // making the user reload by hand: take the on-disk document and
        // reapply just these edits on top of it. One retry only — if the
        // disk changes again mid-rebase, surface the conflict.
        const UserConfigurationOperationResult reloaded = store_.reload(
                [this](const QJsonObject &document) {
                    return validateDocument(document);
                });
        if (!reloaded.ok) {
            return ConfigurationCommitResult(
                    false, true, reloaded.revision, {},
                    diagnosticText(reloaded.diagnostic));
        }
        registerDocumentFields(*store_.document().root);
    }
}

QJsonObject UserConfigurationService::applyEdits(
        QJsonObject candidate, const Scope &scope,
        const QList<ConfigurationEdit> &edits) const {
    QJsonObject scopeRoot;
    QJsonObject characters;
    QJsonObject characterRoot;
    QJsonObject hunts;
    if (scope.global) {
        scopeRoot = candidate.value(QStringLiteral("global")).toObject();
    } else {
        characters = candidate.value(QStringLiteral("characters")).toObject();
        characterRoot = characters.value(scope.character).toObject();
        if (scope.hunt.isEmpty()) {
            scopeRoot = characterRoot;
        } else {
            hunts = characterRoot.value(QStringLiteral("hunts")).toObject();
            scopeRoot = hunts.value(scope.hunt).toObject();
        }
    }

    for (const ConfigurationEdit &edit : edits) {
        const QStringList parts = edit.fieldId.split(
                QLatin1Char('.'), QString::KeepEmptyParts);
        if (edit.removeOverride) {
            scopeRoot = removeAtPath(scopeRoot, parts, 0);
        } else {
            scopeRoot = setAtPath(
                    scopeRoot, parts, 0, QJsonValue::fromVariant(edit.value));
        }
    }

    if (scope.global) {
        if (scopeRoot.isEmpty())
            candidate.remove(QStringLiteral("global"));
        else
            candidate.insert(QStringLiteral("global"), scopeRoot);
    } else {
        if (!scope.hunt.isEmpty()) {
            // An empty hunt stays as `{}`: the name is the user's,
            // only Remove hunt deletes it.
            hunts.insert(scope.hunt, scopeRoot);
            characterRoot.insert(QStringLiteral("hunts"), hunts);
            scopeRoot = characterRoot;
        }
        if (scopeRoot.isEmpty())
            characters.remove(scope.character);
        else
            characters.insert(scope.character, scopeRoot);
        if (characters.isEmpty())
            candidate.remove(QStringLiteral("characters"));
        else
            candidate.insert(QStringLiteral("characters"), characters);
    }
    return candidate;
}

QJsonObject UserConfigurationService::previewDocument(
        const QString &scopeId, const QList<ConfigurationEdit> &edits,
        const QJsonObject *base) {
    QMutexLocker locker(&configMutex_);
    if (base == nullptr && !store_.document().valid()) return QJsonObject();
    const Scope scope = parseScope(scopeId);
    if (!scope.valid) return base ? *base : *store_.document().root;
    return applyEdits(base ? *base : *store_.document().root, scope, edits);
}

GearConfigurationParseResult UserConfigurationService::gearConfiguration(
        const QString &characterId) {
    QMutexLocker locker(&configMutex_);
    GearConfigurationParseResult result;
    if (!store_.document().valid()) {
        result.error = QStringLiteral("configuration has not been loaded");
        return result;
    }
    const QJsonObject characters = store_.document().root->value(
            QStringLiteral("characters")).toObject();
    const QJsonObject scopeRoot =
            characters.value(characterId).toObject();
    const QJsonValue gear = scopeRoot.value(QStringLiteral("gear"));
    if (!gear.isUndefined() && !gear.isNull() && !gear.isObject()) {
        result.error = QStringLiteral("'gear' must be a mapping");
        return result;
    }
    result = gear.isObject() ? parseGearConfiguration(gear.toObject())
                             : GearConfigurationParseResult();
    if (!gear.isObject()) result.ok = true;
    if (!result.ok) return result;

    // One-time compatibility projection: expose old combat_gear rows through
    // the single Gear model. The next Gear save writes these properties into
    // gear.items and removes combat_gear from the character document.
    const QJsonValue legacyValue = scopeRoot.value(QStringLiteral("combat_gear"));
    if (legacyValue.isArray()) {
        for (const QJsonValue &entry : legacyValue.toArray()) {
            if (!entry.isObject()) continue;
            const QJsonObject legacy = entry.toObject();
            const QString noun = legacy.value(QStringLiteral("name")).toString();
            const QString adjective = legacy.value(
                    QStringLiteral("adjective")).toString();
            if (noun.isEmpty()) continue;
            GearConfigurationItem *item = nullptr;
            for (GearConfigurationItem &candidate : result.configuration.items) {
                if (candidate.noun.compare(noun, Qt::CaseInsensitive) == 0 &&
                    candidate.adjective.compare(adjective,
                                                Qt::CaseInsensitive) == 0) {
                    item = &candidate;
                    break;
                }
            }
            if (!item) {
                GearConfigurationItem added;
                added.noun = noun;
                added.adjective = adjective;
                added.description = (adjective + QLatin1Char(' ') + noun).trimmed();
                added.category = QStringLiteral("other");
                result.configuration.items.append(added);
                item = &result.configuration.items.last();
            }
            item->normallyWorn = legacy.value(QStringLiteral("is_worn")).toBool();
            item->hindersLockpicking = legacy.value(
                    QStringLiteral("hinders_lockpicking")).toBool();
            item->swappable = legacy.value(QStringLiteral("swappable")).toBool();
            item->storageContainer = legacy.value(
                    QStringLiteral("container")).toString();
            const QString tied = legacy.value(QStringLiteral("tie_to")).toString();
            if (!tied.isEmpty()) item->belt = tied;
            if (legacy.value(QStringLiteral("skip_repair")).toBool())
                item->repairOverride = QStringLiteral("never");
        }
    }
    return result;
}

bool UserConfigurationService::commitGearConfiguration(
        const QString &characterId, const GearConfiguration &configuration,
        QString *error) {
    QMutexLocker locker(&configMutex_);
    if (!store_.document().valid()) {
        if (error) *error = QStringLiteral("configuration has not been loaded");
        return false;
    }
    if (characterId.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("character id is required");
        return false;
    }

    QJsonObject candidate = *store_.document().root;
    QJsonObject characters =
            candidate.value(QStringLiteral("characters")).toObject();
    QJsonObject scopeRoot = characters.value(characterId).toObject();

    if (configuration.isEmpty()) {
        scopeRoot.remove(QStringLiteral("gear"));
    } else {
        scopeRoot.insert(QStringLiteral("gear"),
                         gearConfigurationToJson(configuration));
    }
    scopeRoot.remove(QStringLiteral("combat_gear"));

    if (scopeRoot.isEmpty())
        characters.remove(characterId);
    else
        characters.insert(characterId, scopeRoot);
    if (characters.isEmpty())
        candidate.remove(QStringLiteral("characters"));
    else
        candidate.insert(QStringLiteral("characters"), characters);

    const UserConfigurationOperationResult saved = store_.save(
            candidate,
            [this](const QJsonObject &document) {
                return validateDocument(document);
            });
    if (!saved.ok) {
        if (error) *error = diagnosticText(saved.diagnostic);
        return false;
    }
    return true;
}

MasterTrainConfigurationParseResult
UserConfigurationService::masterTrainConfiguration(
        const QString &characterId) {
    QMutexLocker locker(&configMutex_);
    MasterTrainConfigurationParseResult result;
    if (!store_.document().valid()) {
        result.error = QStringLiteral("configuration has not been loaded");
        return result;
    }
    const QJsonObject characters = store_.document().root->value(
                QStringLiteral("characters")).toObject();
    const QJsonObject scopeRoot = characters.value(characterId).toObject();
    const QJsonValue masterTrain = scopeRoot.value(
                QStringLiteral("master_train"));
    if (masterTrain.isUndefined() || masterTrain.isNull()) {
        result.ok = true;
        return result;
    }
    if (!masterTrain.isObject()) {
        result.error = QStringLiteral("'master_train' must be a mapping");
        return result;
    }
    return parseMasterTrainConfiguration(masterTrain.toObject());
}

bool UserConfigurationService::commitMasterTrainConfiguration(
        const QString &characterId,
        const MasterTrainConfiguration &configuration,
        QString *error) {
    QMutexLocker locker(&configMutex_);
    if (!store_.document().valid()) {
        if (error) *error = QStringLiteral("configuration has not been loaded");
        return false;
    }
    if (characterId.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("character id is required");
        return false;
    }

    QJsonObject candidate = *store_.document().root;
    QJsonObject characters = candidate.value(
                QStringLiteral("characters")).toObject();
    QJsonObject scopeRoot = characters.value(characterId).toObject();

    if (configuration.isEmpty()) {
        scopeRoot.remove(QStringLiteral("master_train"));
    } else {
        scopeRoot.insert(QStringLiteral("master_train"),
                         masterTrainConfigurationToJson(configuration));
    }

    if (scopeRoot.isEmpty())
        characters.remove(characterId);
    else
        characters.insert(characterId, scopeRoot);
    if (characters.isEmpty())
        candidate.remove(QStringLiteral("characters"));
    else
        candidate.insert(QStringLiteral("characters"), characters);

    const UserConfigurationOperationResult saved = store_.save(
            candidate,
            [this](const QJsonObject &document) {
                return validateDocument(document);
            });
    if (!saved.ok) {
        if (error) *error = diagnosticText(saved.diagnostic);
        return false;
    }
    return true;
}

QString UserConfigurationService::diagnosticText(
        const UserYamlDiagnostic &diagnostic) const {
    QString location = diagnostic.sourceName;
    if (diagnostic.line > 0) {
        location += QStringLiteral(":%1").arg(diagnostic.line);
        if (diagnostic.column > 0)
            location += QStringLiteral(":%1").arg(diagnostic.column);
    }
    if (location.isEmpty())
        return diagnostic.message;
    return QStringLiteral("%1: %2").arg(location, diagnostic.message);
}

} // namespace GrayEngine
