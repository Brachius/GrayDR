#include "luaprojectionschema.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonValue>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace GrayEngine {

namespace {

// Metadata fields shared by every typed record (see domainstate.cpp
// addMetadata). Repeated per record via this macro so each record's
// field table stays a flat initializer.
#define GRAYDR_METADATA_SCHEMA_FIELDS                                   \
    { QStringLiteral("schema_version"), SchemaNode::Kind::Scalar, false, \
      nullptr, 0 },                                                     \
    { QStringLiteral("source_sequence"), SchemaNode::Kind::Scalar, false, \
      nullptr, 0 },                                                     \
    { QStringLiteral("provenance"), SchemaNode::Kind::Scalar, false,    \
      nullptr, 0 },                                                     \
    { QStringLiteral("complete"), SchemaNode::Kind::Scalar, false,      \
      nullptr, 0 }

const SchemaNode scalarElement[] = {
    { QString(), SchemaNode::Kind::Scalar, false, nullptr, 0 },
};

const SchemaNode roomEntityFields[] = {
    { QStringLiteral("display_name"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("noun"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("status_text"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("observed_id"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("prone"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("sitting"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("dead"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("flags"), SchemaNode::Kind::Array, false,
      scalarElement, 1 },
};

const SchemaNode roomEntityElement[] = {
    { QString(), SchemaNode::Kind::Object, false, roomEntityFields,
      static_cast<int>(sizeof(roomEntityFields) / sizeof(roomEntityFields[0])) },
};

const SchemaNode roomFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("title"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("number"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("description"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("objects"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("players"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("exits"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("exit_directions"), SchemaNode::Kind::Array, false,
      scalarElement, 1 },
    { QStringLiteral("extra"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("player_roster"), SchemaNode::Kind::Array, false,
      roomEntityElement, 1 },
    { QStringLiteral("npc_roster"), SchemaNode::Kind::Array, false,
      roomEntityElement, 1 },
    { QStringLiteral("object_roster"), SchemaNode::Kind::Array, false,
      roomEntityElement, 1 },
    { QStringLiteral("tags"), SchemaNode::Kind::Array, false, scalarElement, 1 },
};

const SchemaNode itemFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("display_name"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("observed_id"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("noun"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("quantity"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("parent_observed_id"), SchemaNode::Kind::Scalar, true,
      nullptr, 0 },
    { QStringLiteral("worn"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("held"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("depth"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("retrieval_command"), SchemaNode::Kind::Scalar, true,
      nullptr, 0 },
    { QStringLiteral("closed"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
};

const SchemaNode itemElement[] = {
    { QString(), SchemaNode::Kind::Object, false, itemFields,
      static_cast<int>(sizeof(itemFields) / sizeof(itemFields[0])) },
};

const SchemaNode collectionFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("kind"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("items"), SchemaNode::Kind::Array, false, itemElement, 1 },
};

const SchemaNode vitalFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("id"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("value"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("numeric_value"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
};

const SchemaNode vitalElement[] = {
    { QString(), SchemaNode::Kind::Object, false, vitalFields,
      static_cast<int>(sizeof(vitalFields) / sizeof(vitalFields[0])) },
};

const SchemaNode statusFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("id"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("value"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("active"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
};

const SchemaNode statusElement[] = {
    { QString(), SchemaNode::Kind::Object, false, statusFields,
      static_cast<int>(sizeof(statusFields) / sizeof(statusFields[0])) },
};

const SchemaNode skillFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("name"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("rank"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("percent"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("mindstate"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("mindstate_name"), SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("capped"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("modifier"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("modified_rank"), SchemaNode::Kind::Scalar, true,
      nullptr, 0 },
};

const SchemaNode worldFields[] = {
    { QStringLiteral("server_time"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("server_time_observed"), SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("time_period"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
    { QStringLiteral("daylight"), SchemaNode::Kind::Scalar, true, nullptr, 0 },
};

const SchemaNode skillElement[] = {
    { QString(), SchemaNode::Kind::Object, false, skillFields,
      static_cast<int>(sizeof(skillFields) / sizeof(skillFields[0])) },
};

const SchemaNode skillCollectionFields[] = {
    GRAYDR_METADATA_SCHEMA_FIELDS,
    { QStringLiteral("skills"), SchemaNode::Kind::Array, false, skillElement, 1 },
};

const SchemaNode stateFields[] = {
    { QStringLiteral("schema_version"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("sequence"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("prompt_visible"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("roundtime_ms"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("combat_text"), SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("world"), SchemaNode::Kind::Object, false, worldFields,
      static_cast<int>(sizeof(worldFields) / sizeof(worldFields[0])) },
    { QStringLiteral("room"), SchemaNode::Kind::Object, false, roomFields,
      static_cast<int>(sizeof(roomFields) / sizeof(roomFields[0])) },
    { QStringLiteral("inventory"), SchemaNode::Kind::Object, false,
      collectionFields,
      static_cast<int>(sizeof(collectionFields) / sizeof(collectionFields[0])) },
    { QStringLiteral("container"), SchemaNode::Kind::Object, false,
      collectionFields,
      static_cast<int>(sizeof(collectionFields) / sizeof(collectionFields[0])) },
    { QStringLiteral("vitals"), SchemaNode::Kind::Array, false, vitalElement, 1 },
    { QStringLiteral("statuses"), SchemaNode::Kind::Array, false, statusElement, 1 },
    { QStringLiteral("skills"), SchemaNode::Kind::Object, false,
      skillCollectionFields,
      static_cast<int>(sizeof(skillCollectionFields)
                       / sizeof(skillCollectionFields[0])) },
};

const SchemaNode stateRootNode = {
    QString(), SchemaNode::Kind::Object, false, stateFields,
    static_cast<int>(sizeof(stateFields) / sizeof(stateFields[0])),
};

#undef GRAYDR_METADATA_SCHEMA_FIELDS

struct SchemaFieldRuntime {
    const SchemaNode* node;
    QByteArray utf8Name;
};

using SchemaFieldLookup = QHash<QString, SchemaFieldRuntime>;
using StateSchemaIndex = QHash<const SchemaNode*, SchemaFieldLookup>;

void indexStateSchemaNode(StateSchemaIndex* index, const SchemaNode* node) {
    if (!node || index->contains(node)) return;

    SchemaFieldLookup fields;
    fields.reserve(node->childCount);
    for (int childIndex = 0; childIndex < node->childCount; ++childIndex) {
        const SchemaNode* child = &node->children[childIndex];
        fields.insert(child->name, {child, child->name.toUtf8()});
    }
    index->insert(node, fields);

    for (int childIndex = 0; childIndex < node->childCount; ++childIndex)
        indexStateSchemaNode(index, &node->children[childIndex]);
}

const StateSchemaIndex& stateSchemaIndex() {
    static const StateSchemaIndex index = []() {
        StateSchemaIndex result;
        indexStateSchemaNode(&result, &stateRootNode);
        return result;
    }();
    return index;
}

const SchemaFieldRuntime* stateSchemaField(const SchemaNode* node,
                                           const QString& name) {
    const auto nodeIterator = stateSchemaIndex().constFind(node);
    if (nodeIterator == stateSchemaIndex().constEnd()) return nullptr;
    const auto fieldIterator = nodeIterator.value().constFind(name);
    return fieldIterator == nodeIterator.value().constEnd()
        ? nullptr : &fieldIterator.value();
}

int strictIndex(lua_State* state) {
    const SchemaNode* node = static_cast<const SchemaNode*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const char* label = lua_tostring(state, lua_upvalueindex(2));
    if (node->kind == SchemaNode::Kind::Array) {
        if (lua_type(state, 2) == LUA_TNUMBER) {
            lua_pushnil(state);
            return 1;
        }
        return luaL_error(state, "%s is an array; index it numerically",
                          label ? label : "value");
    }
    const char* key = lua_tostring(state, 2);
    if (!key)
        return luaL_error(state, "invalid field key in %s",
                          label ? label : "value");
    if (node->kind == SchemaNode::Kind::OpenMap) {
        lua_pushnil(state);
        return 1;
    }
    if (node->find(QString::fromUtf8(key))) {
        lua_pushnil(state);  // declared, currently absent: "not right now"
        return 1;
    }
    return luaL_error(state, "unknown field '%s' in %s; see dr.schema()",
                      key, label ? label : "value");
}

// Fires only for keys absent from the table (Lua __newindex semantics):
// assigning an unknown or currently-absent field is almost certainly a
// typo, so it errors. Overwriting a present key merely edits the
// script's local copy of the snapshot, which is harmless.
int strictNewIndex(lua_State* state) {
    const char* key = lua_tostring(state, 2);
    return luaL_error(state, "cannot set unknown field '%s' in %s snapshot",
                      key ? key : "?",
                      lua_tostring(state, lua_upvalueindex(1)));
}

void attachStrictMetatable(lua_State* state, const SchemaNode* node,
                           const QByteArray& label) {
    lua_createtable(state, 0, 2);
    lua_pushlightuserdata(state, const_cast<SchemaNode*>(node));
    lua_pushlstring(state, label.constData(),
                    static_cast<size_t>(label.size()));
    lua_pushcclosure(state, strictIndex, 2);
    lua_setfield(state, -2, "__index");
    lua_pushlstring(state, label.constData(),
                    static_cast<size_t>(label.size()));
    lua_pushcclosure(state, strictNewIndex, 1);
    lua_setfield(state, -2, "__newindex");
    lua_setmetatable(state, -2);
}

void pushValidatedValue(lua_State* state, const QJsonValue& value,
                        const SchemaNode* node, const QByteArray& label);

void pushValidatedObject(lua_State* state, const QJsonObject& object,
                         const SchemaNode* node, const QByteArray& label) {
    lua_createtable(state, 0, object.size());
    for (auto iterator = object.constBegin(); iterator != object.constEnd();
         ++iterator) {
        const SchemaNode* child = nullptr;
        const SchemaFieldRuntime* runtimeField = nullptr;
        if (node->kind == SchemaNode::Kind::OpenMap) {
            child = node->children;
        } else {
            runtimeField = stateSchemaField(node, iterator.key());
            child = runtimeField ? runtimeField->node : node->find(iterator.key());
        }
        if (!child) {
            // The serializer emitted something the schema does not
            // declare: that is drift, and drift fails closed.
            luaL_error(state, "projection emitted undeclared field '%s' in %s",
                       iterator.key().toUtf8().constData(), label.constData());
            return;
        }
        const QByteArray fieldName = runtimeField
            ? runtimeField->utf8Name : iterator.key().toUtf8();
        if (iterator.value().isArray() || iterator.value().isObject()) {
            QByteArray childLabel;
            childLabel.reserve(label.size() + 1 + fieldName.size());
            childLabel.append(label);
            childLabel.append('.');
            childLabel.append(fieldName);
            pushValidatedValue(state, iterator.value(), child, childLabel);
        } else {
            // Scalar values never consume the diagnostic label. Avoid
            // allocating a dotted path for the normal successful case.
            pushValidatedValue(state, iterator.value(), child, label);
        }
        lua_setfield(state, -2, fieldName.constData());
    }
    attachStrictMetatable(state, node, label);
}

void pushValidatedValue(lua_State* state, const QJsonValue& value,
                        const SchemaNode* node, const QByteArray& label) {
    if (value.isNull() || value.isUndefined()) {
        lua_pushnil(state);
    } else if (value.isBool()) {
        lua_pushboolean(state, value.toBool());
    } else if (value.isDouble()) {
        // QJson stores every number as a double. Push exact integral
        // values as Lua integers so ids that scripts hand back to strict
        // integer options (e.g. search room_id -> dr.travel.start) keep
        // their integer subtype.
        const double number = value.toDouble();
        const lua_Integer integral = static_cast<lua_Integer>(number);
        if (static_cast<double>(integral) == number) {
            lua_pushinteger(state, integral);
        } else {
            lua_pushnumber(state, number);
        }
    } else if (value.isString()) {
        const QByteArray text = value.toString().toUtf8();
        lua_pushlstring(state, text.constData(),
                        static_cast<size_t>(text.size()));
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        lua_createtable(state, array.size(), 0);
        const SchemaNode* element =
            (node && node->children) ? node->children : nullptr;
        QByteArray elementLabel;
        elementLabel.reserve(label.size() + 2);
        elementLabel.append(label);
        elementLabel.append("[]");
        for (int index = 0; index < array.size(); ++index) {
            if (element && element->kind == SchemaNode::Kind::Object) {
                pushValidatedObject(state, array.at(index).toObject(), element,
                                    elementLabel);
            } else {
                pushValidatedValue(state, array.at(index), element,
                                   elementLabel);
            }
            lua_rawseti(state, -2, index + 1);
        }
        if (node)
            attachStrictMetatable(state, node, label);
    } else {
        pushValidatedObject(state, value.toObject(), node, label);
    }
}

void collectPaths(const SchemaNode* node, const QString& prefix,
                  QStringList* paths) {
    for (int index = 0; index < node->childCount; ++index) {
        const SchemaNode& child = node->children[index];
        if (node->kind == SchemaNode::Kind::Array
            || node->kind == SchemaNode::Kind::OpenMap) {
            // Element node: recurse without adding a name segment.
            if (child.kind == SchemaNode::Kind::Object
                || child.kind == SchemaNode::Kind::Array)
                collectPaths(&child, prefix, paths);
            continue;
        }
        QString path = prefix.isEmpty() ? child.name
                                        : prefix + QStringLiteral(".") + child.name;
        if (child.kind == SchemaNode::Kind::Array)
            path += QStringLiteral("[]");
        else if (child.kind == SchemaNode::Kind::OpenMap)
            path += QStringLiteral("{}");
        paths->append(path + (child.optional ? QStringLiteral("?") : QString()));
        if (child.childCount > 0)
            collectPaths(&child, path, paths);
    }
}

QJsonObject nodeJson(const SchemaNode& node) {
    QJsonObject object;
    switch (node.kind) {
    case SchemaNode::Kind::Object: object.insert(QStringLiteral("kind"), QStringLiteral("object")); break;
    case SchemaNode::Kind::Array: object.insert(QStringLiteral("kind"), QStringLiteral("array")); break;
    case SchemaNode::Kind::OpenMap: object.insert(QStringLiteral("kind"), QStringLiteral("open_map")); break;
    case SchemaNode::Kind::Scalar: object.insert(QStringLiteral("kind"), QStringLiteral("scalar")); break;
    }
    if (node.optional)
        object.insert(QStringLiteral("optional"), true);
    if (node.kind == SchemaNode::Kind::Object) {
        QJsonObject fields;
        for (int index = 0; index < node.childCount; ++index)
            fields.insert(node.children[index].name,
                          nodeJson(node.children[index]));
        object.insert(QStringLiteral("fields"), fields);
    } else if (node.childCount > 0) {
        object.insert(QStringLiteral("element"), nodeJson(node.children[0]));
    }
    return object;
}

} // namespace

const SchemaNode* SchemaNode::find(const QString& key) const {
    const SchemaFieldRuntime* runtimeField = stateSchemaField(this, key);
    if (runtimeField) return runtimeField->node;
    for (int index = 0; index < childCount; ++index) {
        if (children[index].name == key)
            return &children[index];
    }
    return nullptr;
}

const SchemaNode* LuaProjectionSchema::stateRoot() {
    return &stateRootNode;
}

void LuaProjectionSchema::pushValidated(lua_State* state, const QJsonValue& value,
                                        const SchemaNode* node,
                                        const QString& pathLabel) {
    pushValidatedValue(state, value, node, pathLabel.toUtf8());
}

bool LuaProjectionSchema::resolvePath(const QString& path,
                                      const SchemaNode** node, QString* error) {
    const SchemaNode* current = &stateRootNode;
    const QStringList segments = path.split(QLatin1Char('.'));
    QString walked;
    for (const QString& segment : segments) {
        if (segment.isEmpty()) {
            if (error) *error = QStringLiteral("empty path segment in '%1'").arg(path);
            return false;
        }
        if (current->kind == SchemaNode::Kind::Array) {
            if (error)
                *error = QStringLiteral(
                    "'%1' is an array; take it whole and index it in Lua")
                    .arg(walked);
            return false;
        }
        const SchemaNode* next = nullptr;
        if (current->kind == SchemaNode::Kind::OpenMap) {
            next = current->children;
        } else {
            next = current->find(segment);
        }
        if (!next) {
            if (error)
                *error = QStringLiteral(
                    "unknown field '%1' in dr.state()%2; see dr.schema()")
                    .arg(segment,
                         walked.isEmpty() ? QString()
                                          : QStringLiteral(".") + walked);
            return false;
        }
        walked = walked.isEmpty() ? segment
                                  : walked + QStringLiteral(".") + segment;
        current = next;
    }
    *node = current;
    return true;
}

QJsonValue LuaProjectionSchema::valueAt(const QJsonObject& projection,
                                        const QString& path) {
    QJsonValue value = projection;
    for (const QString& segment : path.split(QLatin1Char('.'))) {
        value = value.toObject().value(segment);
    }
    return value;
}

QStringList LuaProjectionSchema::declaredPaths() {
    QStringList paths;
    collectPaths(&stateRootNode, QString(), &paths);
    return paths;
}

QJsonObject LuaProjectionSchema::toJson() {
    QJsonObject object;
    object.insert(QStringLiteral("schema_version"), 1);
    object.insert(QStringLiteral("state"), nodeJson(stateRootNode));
    QJsonArray paths;
    for (const QString& path : declaredPaths())
        paths.append(path);
    object.insert(QStringLiteral("paths"), paths);
    return object;
}

} // namespace GrayEngine
