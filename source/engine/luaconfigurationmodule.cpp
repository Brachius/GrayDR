#include "luaconfigurationmodule.h"

#include "configurationservice.h"

#include <QByteArray>
#include <QVariantList>
#include <QVariantMap>
#include <QVariant>

#include <cmath>
#include <limits>
#include <utility>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace {

constexpr double MaximumExactIntegerFromDouble = 9007199254740991.0;

const char* errorName(GrayEngine::ConfigurationReadError error) {
    using GrayEngine::ConfigurationReadError;
    switch (error) {
    case ConfigurationReadError::None: return "none";
    case ConfigurationReadError::UnknownScope: return "unknown_scope";
    case ConfigurationReadError::UnknownField: return "unknown_setting";
    case ConfigurationReadError::Unavailable: return "unavailable";
    case ConfigurationReadError::InvalidValue: return "invalid_value";
    }
    return "invalid_value";
}

int pushFailure(lua_State* state, GrayEngine::ConfigurationReadError error) {
    lua_pushnil(state);
    lua_pushstring(state, errorName(error));
    return 2;
}

// YAML null arrives as an invalid QVariant (Qt 5.12's QJsonValue::Null
// conversion) or as a QMetaType::Nullptr variant on newer Qt.
bool isYamlNull(const QVariant& value) {
    return !value.isValid() || value.userType() == QMetaType::Nullptr;
}

bool pushValue(lua_State* state, const QVariant& value, int depth,
               int* remainingNodes) {
    if (depth > GrayEngine::LuaConfigurationModule::MaximumValueDepth
            || --(*remainingNodes) < 0)
        return false;
    switch (value.type()) {
    case QVariant::Bool:
        lua_pushboolean(state, value.toBool());
        return true;
    case QVariant::Int:
    case QVariant::UInt:
    case QVariant::LongLong:
        lua_pushinteger(state, static_cast<lua_Integer>(value.toLongLong()));
        return true;
    case QVariant::ULongLong: {
        const qulonglong number = value.toULongLong();
        if (number > static_cast<qulonglong>(
                std::numeric_limits<lua_Integer>::max()))
            return false;
        lua_pushinteger(state, static_cast<lua_Integer>(number));
        return true;
    }
    case QVariant::Double: {
        const double number = value.toDouble();
        if (!std::isfinite(number) ||
                number < -MaximumExactIntegerFromDouble ||
                number > MaximumExactIntegerFromDouble)
            return false;
        if (std::floor(number) == number)
            lua_pushinteger(state, static_cast<lua_Integer>(number));
        else
            lua_pushnumber(state, static_cast<lua_Number>(number));
        return true;
    }
    case QVariant::String: {
        const QByteArray encoded = value.toString().toUtf8();
        if (encoded.size() > GrayEngine::LuaConfigurationModule::MaximumValueUtf8Bytes)
            return false;
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        return true;
    }
    case QVariant::List:
    case QVariant::StringList: {
        const QVariantList values = value.toList();
        lua_createtable(state, values.size(), 0);
        for (int index = 0; index < values.size(); ++index) {
            if (!pushValue(state, values.at(index), depth + 1,
                           remainingNodes)) {
                lua_pop(state, 1);
                return false;
            }
            lua_rawseti(state, -2, index + 1);
        }
        return true;
    }
    case QVariant::Map: {
        const QVariantMap values = value.toMap();
        lua_createtable(state, 0, values.size());
        for (auto iterator = values.constBegin(); iterator != values.constEnd();
             ++iterator) {
            // YAML null (Lich's empty key) means ABSENT: skip the entry so
            // one null cannot poison the whole map read (live-caught
            // 2026-08-23: `dissect_priority: null` silently disabled every
            // skinning flag for every character).
            if (isYamlNull(iterator.value()))
                continue;
            const QByteArray key = iterator.key().toUtf8();
            if (key.size() > GrayEngine::LuaConfigurationModule::MaximumFieldIdUtf8Bytes
                    || !pushValue(state, iterator.value(), depth + 1,
                                  remainingNodes)) {
                lua_pop(state, 1);
                return false;
            }
            lua_pushlstring(state, key.constData(),
                            static_cast<size_t>(key.size()));
            lua_insert(state, -2);
            lua_settable(state, -3);
        }
        return true;
    }
    default:
        return false;
    }
}

} // namespace

namespace GrayEngine {

void LuaConfigurationModule::setService(
        ConfigurationService* service, QString scopeId) {
    service_ = service;
    scopeId_ = std::move(scopeId);
    huntId_.clear();
}

QString LuaConfigurationModule::characterId() const {
    const QString prefix = QStringLiteral("character:");
    if (!scopeId_.startsWith(prefix)) return QString();
    return scopeId_.mid(prefix.size());
}

QString LuaConfigurationModule::effectiveScopeId() const {
    if (huntId_.isEmpty()) return scopeId_;
    return ConfigurationService::huntScopeId(characterId(), huntId_);
}

// dr.settings.activate_hunt(name): select the named hunt's settings layer
// for every following get. Returns true, or nil plus "unknown_hunt" /
// "unavailable". The name must be one the character's Studio hunts list
// holds; there is no fallback to the main hunt on a typo (loud).
int LuaConfigurationModule::activateHunt(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TSTRING)
        return luaL_error(state, "dr.settings.activate_hunt requires a hunt name");
    size_t length = 0;
    const char* value = lua_tolstring(state, 1, &length);
    const QString huntId = QString::fromUtf8(value, static_cast<int>(length));
    if (module->service_ == nullptr || module->characterId().isEmpty()) {
        lua_pushnil(state);
        lua_pushstring(state, "unavailable");
        return 2;
    }
    if (!validHuntId(huntId)
            || !module->service_->huntIds(module->characterId()).contains(huntId)) {
        lua_pushnil(state);
        lua_pushstring(state, "unknown_hunt");
        return 2;
    }
    module->huntId_ = huntId;
    lua_pushboolean(state, true);
    return 1;
}

// dr.settings.deactivate_hunt(): back to the character's own settings.
int LuaConfigurationModule::deactivateHunt(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    module->huntId_.clear();
    lua_pushboolean(state, true);
    return 1;
}

// dr.settings.active_hunt(): the active hunt name or nil.
int LuaConfigurationModule::activeHuntName(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    if (module->huntId_.isEmpty()) {
        lua_pushnil(state);
    } else {
        const QByteArray encoded = module->huntId_.toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
    }
    return 1;
}

// dr.settings.hunts(): sorted list of the character's named hunts.
int LuaConfigurationModule::huntNames(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    lua_newtable(state);
    if (module->service_ == nullptr || module->characterId().isEmpty())
        return 1;
    const QStringList names = module->service_->huntIds(module->characterId());
    for (int index = 0; index < names.size(); ++index) {
        const QByteArray encoded = names.at(index).toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        lua_rawseti(state, -2, index + 1);
    }
    return 1;
}

// dr.settings.fields(): the schema METADATA of every setting in the active
// scope (id, section, section_label, label, type, scope, required, refers,
// keys_refer, and the nested value schema as `schema`), for the Lua
// configuration checks (2026-09-28). Metadata only: no values, no paths
// (the KB's "no bulk snapshot" decision stands). nil + "unavailable"
// without a service.
int LuaConfigurationModule::fields(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    if (module->service_ == nullptr || module->scopeId_.isEmpty())
        return pushFailure(state, ConfigurationReadError::Unavailable);
    QString error;
    const ConfigurationScopeSnapshot snapshot = module->service_->snapshot(
            module->effectiveScopeId(), &error);
    if (!error.isEmpty())
        return pushFailure(state, ConfigurationReadError::Unavailable);
    const auto typeName = [](ConfigurationFieldType type) -> const char* {
        switch (type) {
        case ConfigurationFieldType::Boolean: return "boolean";
        case ConfigurationFieldType::Integer: return "integer";
        case ConfigurationFieldType::Number: return "number";
        case ConfigurationFieldType::Text: return "text";
        case ConfigurationFieldType::Choice: return "choice";
        case ConfigurationFieldType::Structured: return "structured";
        }
        return "text";
    };
    const auto scopeName = [](ConfigurationFieldScope scope) -> const char* {
        switch (scope) {
        case ConfigurationFieldScope::GlobalOnly: return "global";
        case ConfigurationFieldScope::CharacterOnly: return "character";
        case ConfigurationFieldScope::GlobalAndCharacter: return "both";
        }
        return "both";
    };
    const auto setText = [state](const char* key, const QString& text) {
        if (text.isEmpty()) return;
        const QByteArray encoded = text.toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        lua_setfield(state, -2, key);
    };
    lua_createtable(state, snapshot.fields.size(), 0);
    int index = 0;
    for (const ConfigurationFieldSchema& field : snapshot.fields) {
        lua_createtable(state, 0, 10);
        setText("id", field.id);
        setText("section", field.sectionId);
        setText("section_label", field.sectionLabel);
        setText("label", field.label);
        setText("refers", field.refers);
        setText("keys_refer", field.keysRefer);
        lua_pushstring(state, typeName(field.type));
        lua_setfield(state, -2, "type");
        lua_pushstring(state, scopeName(field.scope));
        lua_setfield(state, -2, "scope");
        lua_pushboolean(state, field.required);
        lua_setfield(state, -2, "required");
        if (!field.valueSchema.isEmpty()) {
            int remainingNodes = MaximumValueNodes;
            if (pushValue(state, field.valueSchema.toVariantMap(), 0,
                          &remainingNodes)) {
                lua_setfield(state, -2, "schema");
            }
        }
        lua_rawseti(state, -2, ++index);
    }
    return 1;
}

void LuaConfigurationModule::refreshIfStale() {
    if (service_ == nullptr) return;
    service_->reloadIfFileChanged();
}

// dr.settings.refresh(): re-read engine.yaml if it changed on disk;
// returns true when a reload happened. Restores the Lich-observable
// freshness contract (user, 2026-08-29): in Lich every activity was its
// own script START and loaded settings fresh; our in-process activities
// deleted those starts, so master-train calls this at each activity
// boundary — the exact places the Lich script starts used to be. Never
// called mid-activity.
int LuaConfigurationModule::refresh(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
            lua_touserdata(state, lua_upvalueindex(1)));
    const bool reloaded = module->service_ != nullptr
            && module->service_->reloadIfFileChanged();
    lua_pushboolean(state, reloaded);
    return 1;
}

void LuaConfigurationModule::install(lua_State* state, int parentTableIndex) {
    parentTableIndex = lua_absindex(state, parentTableIndex);
    lua_newtable(state);
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::get, 1);
    lua_setfield(state, -2, "get");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::refresh, 1);
    lua_setfield(state, -2, "refresh");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::activateHunt, 1);
    lua_setfield(state, -2, "activate_hunt");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::deactivateHunt, 1);
    lua_setfield(state, -2, "deactivate_hunt");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::activeHuntName, 1);
    lua_setfield(state, -2, "active_hunt");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::huntNames, 1);
    lua_setfield(state, -2, "hunts");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaConfigurationModule::fields, 1);
    lua_setfield(state, -2, "fields");
    lua_pushvalue(state, -1);
    lua_setfield(state, parentTableIndex, "config");
    lua_setfield(state, parentTableIndex, "settings");
}

int LuaConfigurationModule::get(lua_State* state) {
    LuaConfigurationModule* module = static_cast<LuaConfigurationModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1)
        return luaL_error(state, "dr.settings.get requires one field id");
    if (lua_type(state, 1) != LUA_TSTRING)
        return luaL_error(state, "dr.settings.get field id must be a string");

    size_t length = 0;
    const char* value = lua_tolstring(state, 1, &length);
    if (length == 0 || length > MaximumFieldIdUtf8Bytes)
        return luaL_error(state, "dr.settings.get field id exceeds its bound");
    const QByteArray encoded(value, static_cast<int>(length));
    const QString fieldId = QString::fromUtf8(encoded);
    if (fieldId.toUtf8() != encoded)
        return luaL_error(state, "dr.settings.get field id must be valid UTF-8");
    if (fieldId.trimmed() != fieldId || fieldId.contains(QChar::Null))
        return luaL_error(state, "dr.settings.get field id is invalid");
    if (module->service_ == nullptr || module->scopeId_.isEmpty())
        return pushFailure(state, ConfigurationReadError::Unavailable);

    const ConfigurationLookupResult result = module->service_->lookup(
            module->effectiveScopeId(), fieldId);
    if (!result.ok())
        return pushFailure(state, result.error);
    int remainingNodes = MaximumValueNodes;
    if (!result.value.isValid()
            || !pushValue(state, result.value, 0, &remainingNodes))
        return pushFailure(state, ConfigurationReadError::InvalidValue);
    return 1;
}

} // namespace GrayEngine
