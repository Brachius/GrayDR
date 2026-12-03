#include "domainstate.h"

#include <QJsonArray>
#include <QJsonValue>

#include <algorithm>

#include "sessionstate.h"
#include "skillstateparser.h"

namespace {

void addMetadata(QJsonObject* object, const GrayEngine::DomainMetadata& metadata) {
    object->insert(QStringLiteral("schema_version"), metadata.schemaVersion);
    object->insert(QStringLiteral("source_sequence"),
                   static_cast<double>(metadata.sourceSequence));
    object->insert(QStringLiteral("provenance"), metadata.provenance);
    object->insert(QStringLiteral("complete"), metadata.complete);
}

QJsonValue nullableString(bool known, const QString& value) {
    return known ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonValue nullableInteger(bool known, int value) {
    return known ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonValue nullableBoolean(bool known, bool value) {
    return known ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonValue nullableDouble(bool known, double value) {
    return known ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonObject roomJson(const GrayEngine::RoomRecord& room) {
    QJsonObject object;
    addMetadata(&object, room.metadata);
    object.insert(QStringLiteral("title"), room.title);
    object.insert(QStringLiteral("number"), room.number);
    object.insert(QStringLiteral("description"), room.description);
    object.insert(QStringLiteral("objects"), room.objects);
    object.insert(QStringLiteral("players"), room.players);
    object.insert(QStringLiteral("exits"), room.exits);
    object.insert(QStringLiteral("exit_directions"),
                  QJsonArray::fromStringList(room.exitDirections));
    object.insert(QStringLiteral("extra"), room.extra);
    const auto roster = [](const QList<GrayEngine::RoomEntityRecord>& records) {
        QJsonArray values;
        for (const GrayEngine::RoomEntityRecord& record : records) {
            QJsonObject value;
            value.insert(QStringLiteral("display_name"), record.displayName);
            value.insert(QStringLiteral("noun"), record.noun);
            value.insert(QStringLiteral("status_text"), record.statusText);
            value.insert(QStringLiteral("observed_id"),
                         nullableString(record.observedIdKnown,
                                        record.observedId));
            value.insert(QStringLiteral("prone"), record.prone);
            value.insert(QStringLiteral("sitting"), record.sitting);
            value.insert(QStringLiteral("dead"), record.dead);
            value.insert(QStringLiteral("flags"),
                         QJsonArray::fromStringList(record.flags));
            values.append(value);
        }
        return values;
    };
    object.insert(QStringLiteral("player_roster"), roster(room.playerRoster));
    object.insert(QStringLiteral("npc_roster"), roster(room.npcRoster));
    object.insert(QStringLiteral("object_roster"), roster(room.objectRoster));
    object.insert(QStringLiteral("tags"), QJsonArray::fromStringList(room.tags));
    return object;
}

QJsonObject itemJson(const GrayEngine::ItemRecord& item) {
    QJsonObject object;
    addMetadata(&object, item.metadata);
    object.insert(QStringLiteral("display_name"), item.displayName);
    object.insert(QStringLiteral("observed_id"),
                  nullableString(item.observedIdKnown, item.observedId));
    object.insert(QStringLiteral("noun"), nullableString(item.nounKnown, item.noun));
    object.insert(QStringLiteral("quantity"), nullableInteger(item.quantityKnown, item.quantity));
    object.insert(QStringLiteral("parent_observed_id"),
                  nullableString(item.parentObservedIdKnown, item.parentObservedId));
    object.insert(QStringLiteral("worn"), nullableBoolean(item.wornKnown, item.worn));
    object.insert(QStringLiteral("held"), nullableBoolean(item.heldKnown, item.held));
    object.insert(QStringLiteral("depth"), nullableInteger(item.depthKnown, item.depth));
    object.insert(QStringLiteral("retrieval_command"),
                  nullableString(item.retrievalCommandKnown,
                                 item.retrievalCommand));
    object.insert(QStringLiteral("closed"),
                  nullableBoolean(item.closedKnown, item.closed));
    return object;
}

QJsonObject collectionJson(const GrayEngine::ItemCollectionRecord& collection) {
    QJsonObject object;
    addMetadata(&object, collection.metadata);
    object.insert(QStringLiteral("kind"), collection.kind);
    QJsonArray items;
    for (const GrayEngine::ItemRecord& item : collection.items) items.append(itemJson(item));
    object.insert(QStringLiteral("items"), items);
    return object;
}

QJsonObject vitalJson(const GrayEngine::VitalRecord& vital) {
    QJsonObject object;
    addMetadata(&object, vital.metadata);
    object.insert(QStringLiteral("id"), vital.id);
    object.insert(QStringLiteral("value"), vital.value);
    object.insert(QStringLiteral("numeric_value"),
                  nullableDouble(vital.numericValueKnown, vital.numericValue));
    return object;
}

QJsonObject statusJson(const GrayEngine::StatusRecord& status) {
    QJsonObject object;
    addMetadata(&object, status.metadata);
    object.insert(QStringLiteral("id"), status.id);
    object.insert(QStringLiteral("value"), status.value);
    object.insert(QStringLiteral("active"), nullableBoolean(status.activeKnown, status.active));
    return object;
}

QJsonObject skillJson(const GrayEngine::SkillRecord& skill) {
    QJsonObject object;
    addMetadata(&object, skill.metadata);
    object.insert(QStringLiteral("name"), skill.name);
    object.insert(QStringLiteral("rank"), skill.rank);
    object.insert(QStringLiteral("percent"), skill.percent);
    object.insert(QStringLiteral("mindstate"), skill.mindstate);
    object.insert(QStringLiteral("mindstate_name"),
                  GrayEngine::SkillStateParser::mindstateName(skill.mindstate));
    object.insert(QStringLiteral("capped"),
                  GrayEngine::isCappedSkillRank(skill.rank));
    object.insert(QStringLiteral("modifier"),
                  nullableInteger(skill.modifierKnown, skill.modifier));
    object.insert(QStringLiteral("modified_rank"),
                  nullableInteger(skill.modifierKnown,
                                  skill.rank + skill.modifier));
    return object;
}

QJsonObject skillCollectionJson(
        const GrayEngine::SkillCollectionRecord& collection) {
    QJsonObject object;
    addMetadata(&object, collection.metadata);
    QJsonArray skills;
    for (const GrayEngine::SkillRecord& skill : collection.skills)
        skills.append(skillJson(skill));
    object.insert(QStringLiteral("skills"), skills);
    return object;
}

} // namespace

namespace GrayEngine {

// Every top-level key of the projection, in one list so toJson and
// sectionJson can never disagree.
static const char* const kProjectionSections[] = {
    "schema_version", "sequence", "prompt_visible", "roundtime_ms",
    "combat_text", "world", "room", "inventory", "container", "vitals",
    "statuses", "skills",
};

QJsonObject DomainStateProjection::toJson(const SessionState& state) {
    // Additive within schema v1 (2026-08-13): the projection is the one
    // canonical read surface, so the values previously reachable only
    // through flat Lua accessors live here too.
    QJsonObject object;
    for (const char* name : kProjectionSections) {
        QJsonValue value;
        const QString key = QString::fromLatin1(name);
        sectionJson(state, key, &value);
        object.insert(key, value);
    }
    return object;
}

bool DomainStateProjection::sectionJson(const SessionState& state,
                                        const QString& name, QJsonValue* value) {
    if (name == QLatin1String("schema_version")) {
        *value = DomainStateSchemaVersion;
    } else if (name == QLatin1String("sequence")) {
        *value = static_cast<double>(state.latestDomainSequence());
    } else if (name == QLatin1String("prompt_visible")) {
        *value = state.promptVisible();
    } else if (name == QLatin1String("roundtime_ms")) {
        *value = state.roundtime();
    } else if (name == QLatin1String("combat_text")) {
        *value = state.combatText();
    } else if (name == QLatin1String("world")) {
        QJsonObject world;
        world.insert(QStringLiteral("server_time"),
                     state.serverTimeObserved()
                         ? QJsonValue(static_cast<double>(
                               state.serverTimeEpochSeconds()))
                         : QJsonValue(QJsonValue::Null));
        world.insert(QStringLiteral("server_time_observed"),
                     state.serverTimeObserved());
        world.insert(QStringLiteral("time_period"),
                     nullableString(state.daylightKnown(),
                                    state.worldTimePeriod()));
        world.insert(QStringLiteral("daylight"),
                     nullableBoolean(state.daylightKnown(), state.daylight()));
        *value = world;
    } else if (name == QLatin1String("room")) {
        *value = roomJson(state.roomRecord());
    } else if (name == QLatin1String("inventory")) {
        *value = collectionJson(state.inventoryRecord());
    } else if (name == QLatin1String("container")) {
        *value = collectionJson(state.containerRecord());
    } else if (name == QLatin1String("vitals")) {
        QList<VitalRecord> vitals = state.vitalRecords();
        std::sort(vitals.begin(), vitals.end(),
                  [](const VitalRecord& left, const VitalRecord& right) {
            return left.id < right.id;
        });
        QJsonArray vitalArray;
        for (const VitalRecord& vital : vitals) vitalArray.append(vitalJson(vital));
        *value = vitalArray;
    } else if (name == QLatin1String("statuses")) {
        QList<StatusRecord> statuses = state.statusRecords();
        std::sort(statuses.begin(), statuses.end(),
                  [](const StatusRecord& left, const StatusRecord& right) {
            return left.id < right.id;
        });
        QJsonArray statusArray;
        for (const StatusRecord& status : statuses) statusArray.append(statusJson(status));
        *value = statusArray;
    } else if (name == QLatin1String("skills")) {
        *value = skillCollectionJson(state.skillCollectionRecord());
    } else {
        return false;
    }
    return true;
}

} // namespace GrayEngine
