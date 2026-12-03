#include "luagamedatamodule.h"

#include "gamedataservice.h"

#include <QByteArray>
#include <QString>

#include <initializer_list>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace {

QString errorName(GrayEngine::GameDataError error) {
    using GrayEngine::GameDataError;
    switch (error) {
    case GameDataError::None: return QStringLiteral("none");
    case GameDataError::InvalidQuery: return QStringLiteral("invalid_query");
    case GameDataError::Unavailable: return QStringLiteral("unavailable");
    case GameDataError::IncompatiblePack:
        return QStringLiteral("incompatible_pack");
    case GameDataError::CorruptPack: return QStringLiteral("corrupt_pack");
    case GameDataError::ResultTooLarge:
        return QStringLiteral("result_too_large");
    }
    return QStringLiteral("corrupt_pack");
}

int pushFailure(lua_State* state, GrayEngine::GameDataError error) {
    lua_pushnil(state);
    const QByteArray encoded = errorName(error).toUtf8();
    lua_pushlstring(state, encoded.constData(),
                    static_cast<size_t>(encoded.size()));
    return 2;
}

void setString(lua_State* state, const char* field, const QString& value) {
    const QByteArray encoded = value.toUtf8();
    lua_pushlstring(state, encoded.constData(),
                    static_cast<size_t>(encoded.size()));
    lua_setfield(state, -2, field);
}

void setOptionalInteger(lua_State* state, const char* field, int value) {
    if (value < 0)
        lua_pushnil(state);
    else
        lua_pushinteger(state, static_cast<lua_Integer>(value));
    lua_setfield(state, -2, field);
}

void pushSpell(lua_State* state, const GrayEngine::SpellRecord& spell) {
    lua_createtable(state, 0, 14);
    setString(state, "name", spell.name);
    setString(state, "abbreviation", spell.abbreviation);
    setString(state, "skill", spell.skill);
    setString(state, "mana_type", spell.manaType);
    setString(state, "preparation", spell.preparation);
    setString(state, "guild", spell.guild);
    setOptionalInteger(state, "base_mana", spell.baseMana);
    setOptionalInteger(state, "minimum_mana", spell.minimumMana);
    setOptionalInteger(state, "maximum_mana", spell.maximumMana);
    setOptionalInteger(state, "minimum_rank", spell.minimumRank);
    setOptionalInteger(state, "maximum_rank", spell.maximumRank);
    lua_pushboolean(state, spell.harmless);
    lua_setfield(state, -2, "harmless");
    lua_pushboolean(state, spell.ritual);
    lua_setfield(state, -2, "ritual");
    lua_pushboolean(state, spell.cyclic);
    lua_setfield(state, -2, "cyclic");
}

void requireOnlyFields(lua_State* state, int tableIndex,
                       std::initializer_list<const char*> allowed,
                       const char* endpoint) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_pushnil(state);
    while (lua_next(state, tableIndex) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            luaL_error(state, "%s accepts only named string options", endpoint);
        }
        const QByteArray key(lua_tostring(state, -2));
        bool known = false;
        for (const char* candidate : allowed) {
            if (key == candidate) {
                known = true;
                break;
            }
        }
        if (!known)
            luaL_error(state, "%s unsupported option: %s",
                       endpoint, key.constData());
        lua_pop(state, 1);
    }
}

qint64 integerOption(lua_State* state, int tableIndex, const char* field,
                     qint64 fallback) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_getfield(state, tableIndex, field);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return fallback;
    }
    if (lua_type(state, -1) != LUA_TNUMBER || !lua_isinteger(state, -1)) {
        return luaL_error(state, "%s option %s must be an integer",
                          "dr.game_data.find_spells", field);
    }
    const qint64 value = static_cast<qint64>(lua_tointeger(state, -1));
    lua_pop(state, 1);
    return value;
}

QString stringOption(lua_State* state, int tableIndex,
                     const char* field, const char* endpoint) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_getfield(state, tableIndex, field);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return QString();
    }
    if (lua_type(state, -1) != LUA_TSTRING)
        luaL_error(state, "%s option %s must be a string", endpoint, field);
    size_t length = 0;
    const char* value = lua_tolstring(state, -1, &length);
    const QByteArray encoded(value, static_cast<int>(length));
    const QString decoded = QString::fromUtf8(encoded);
    if (decoded.toUtf8() != encoded)
        luaL_error(state, "%s option %s must be valid UTF-8", endpoint, field);
    lua_pop(state, 1);
    return decoded;
}

QByteArray continuationOption(lua_State* state, int tableIndex,
                              const char* endpoint) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_getfield(state, tableIndex, "continuation");
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return QByteArray();
    }
    if (lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "%s option continuation must be a string",
                   endpoint);
    }
    size_t length = 0;
    const char* value = lua_tolstring(state, -1, &length);
    const QByteArray result(value, static_cast<int>(length));
    lua_pop(state, 1);
    return result;
}

void pushRecipe(lua_State* state, const GrayEngine::RecipeRecord& recipe) {
    lua_createtable(state, 0, 20);
    setString(state, "name", recipe.name);
    setString(state, "noun", recipe.noun);
    setString(state, "type", recipe.type);
    setOptionalInteger(state, "chapter", recipe.chapter);
    setOptionalInteger(state, "volume", recipe.volume);
    setString(state, "material", recipe.material);
    lua_pushboolean(state, recipe.workOrder);
    lua_setfield(state, -2, "work_order");
    lua_createtable(state, recipe.parts.size(), 0);
    for (int index = 0; index < recipe.parts.size(); ++index) {
        const QByteArray encoded = recipe.parts.at(index).toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "part");
    setString(state, "herb1", recipe.herb1);
    setOptionalInteger(state, "herb1_stock", recipe.herb1Stock);
    setString(state, "herb2", recipe.herb2);
    setOptionalInteger(state, "herb2_stock", recipe.herb2Stock);
    setString(state, "container", recipe.container);
    setOptionalInteger(state, "item", recipe.item);
    setOptionalInteger(state, "enchant_stock1", recipe.enchantStock1);
    setString(state, "enchant_stock1_name", recipe.enchantStockName1);
    setOptionalInteger(state, "enchant_stock2", recipe.enchantStock2);
    setString(state, "enchant_stock2_name", recipe.enchantStockName2);
    setOptionalInteger(state, "enchant_stock3", recipe.enchantStock3);
    setString(state, "enchant_stock3_name", recipe.enchantStockName3);
    setOptionalInteger(state, "enchant_stock4", recipe.enchantStock4);
    setString(state, "enchant_stock4_name", recipe.enchantStockName4);
}

} // namespace

namespace GrayEngine {

void LuaGameDataModule::setService(GameDataService* service) {
    service_ = service;
}

void LuaGameDataModule::install(lua_State* state, int parentTableIndex) {
    parentTableIndex = lua_absindex(state, parentTableIndex);
    lua_newtable(state);
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaGameDataModule::spell, 1);
    lua_setfield(state, -2, "spell");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaGameDataModule::findSpells, 1);
    lua_setfield(state, -2, "find_spells");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaGameDataModule::findRecipes, 1);
    lua_setfield(state, -2, "find_recipes");
    lua_setfield(state, parentTableIndex, "game_data");
}

int LuaGameDataModule::spell(lua_State* state) {
    LuaGameDataModule* module = static_cast<LuaGameDataModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1)
        return luaL_error(state, "dr.game_data.spell requires one lookup term");
    if (lua_type(state, 1) != LUA_TSTRING) {
        return luaL_error(
            state, "dr.game_data.spell lookup term must be a string");
    }
    size_t length = 0;
    const char* value = lua_tolstring(state, 1, &length);
    const QByteArray encoded(value, static_cast<int>(length));
    const QString decoded = QString::fromUtf8(encoded);
    if (decoded.toUtf8() != encoded) {
        return luaL_error(
            state, "dr.game_data.spell lookup must be valid UTF-8");
    }
    const SpellLookupQuery query(decoded);
    const GameDataValidationResult request = GameDataQueryPolicy::validate(query);
    if (!request.valid) {
        return luaL_error(state, "dr.game_data.spell lookup is invalid: %s",
                          request.diagnostic.toUtf8().constData());
    }
    if (module->service_ == nullptr)
        return pushFailure(state, GameDataError::Unavailable);

    const SpellLookupResult result = module->service_->lookupSpell(query);
    const GameDataValidationResult response =
        GameDataQueryPolicy::validate(result, query);
    if (!response.valid)
        return pushFailure(state, response.error);
    if (!result.ok())
        return pushFailure(state, result.error);
    if (!result.found) {
        lua_pushnil(state);
        return 1;
    }
    pushSpell(state, result.spell);
    return 1;
}

int LuaGameDataModule::findSpells(lua_State* state) {
    LuaGameDataModule* module = static_cast<LuaGameDataModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) > 1) {
        return luaL_error(
            state, "dr.game_data.find_spells accepts at most one options table");
    }

    SpellPageQuery query;
    if (lua_gettop(state) == 1 && !lua_isnil(state, 1)) {
        luaL_checktype(state, 1, LUA_TTABLE);
        requireOnlyFields(state, 1,
                          {"name_prefix", "skill", "guild", "mana_type",
                           "continuation", "limit"},
                          "dr.game_data.find_spells");
        query.namePrefix = stringOption(
            state, 1, "name_prefix", "dr.game_data.find_spells");
        query.skill = stringOption(
            state, 1, "skill", "dr.game_data.find_spells");
        query.guild = stringOption(
            state, 1, "guild", "dr.game_data.find_spells");
        query.manaType = stringOption(
            state, 1, "mana_type", "dr.game_data.find_spells");
        query.continuation = continuationOption(
            state, 1, "dr.game_data.find_spells");
        const GameDataQueryLimits limits;
        const qint64 requestedLimit = integerOption(
            state, 1, "limit", limits.defaultPageRows);
        if (requestedLimit < 1 || requestedLimit > limits.maximumPageRows) {
            return luaL_error(
                state, "dr.game_data.find_spells page size exceeds its bound");
        }
        query.limit = static_cast<int>(requestedLimit);
    }
    const GameDataValidationResult request = GameDataQueryPolicy::validate(query);
    if (!request.valid) {
        return luaL_error(state, "dr.game_data.find_spells query is invalid: %s",
                          request.diagnostic.toUtf8().constData());
    }
    if (module->service_ == nullptr)
        return pushFailure(state, GameDataError::Unavailable);

    const SpellPageResult result = module->service_->findSpells(query);
    const GameDataValidationResult response =
        GameDataQueryPolicy::validate(result, query);
    if (!response.valid)
        return pushFailure(state, response.error);
    if (!result.ok())
        return pushFailure(state, result.error);

    lua_createtable(state, 0, 3);
    lua_createtable(state, result.spells.size(), 0);
    int index = 1;
    for (const SpellRecord& spell : result.spells) {
        pushSpell(state, spell);
        lua_rawseti(state, -2, index++);
    }
    lua_setfield(state, -2, "spells");
    lua_pushboolean(state, result.hasMore);
    lua_setfield(state, -2, "has_more");
    if (result.continuation.isEmpty()) {
        lua_pushnil(state);
    } else {
        lua_pushlstring(state, result.continuation.constData(),
                        static_cast<size_t>(result.continuation.size()));
    }
    lua_setfield(state, -2, "continuation");
    return 1;
}

int LuaGameDataModule::findRecipes(lua_State* state) {
    LuaGameDataModule* module = static_cast<LuaGameDataModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) > 1) {
        return luaL_error(
            state, "dr.game_data.find_recipes accepts at most one options table");
    }
    RecipePageQuery query;
    if (lua_gettop(state) == 1 && !lua_isnil(state, 1)) {
        luaL_checktype(state, 1, LUA_TTABLE);
        requireOnlyFields(state, 1,
                          {"name_contains", "types", "material",
                           "work_order", "continuation", "limit"},
                          "dr.game_data.find_recipes");
        query.nameContains = stringOption(
            state, 1, "name_contains", "dr.game_data.find_recipes");
        query.material = stringOption(
            state, 1, "material", "dr.game_data.find_recipes");
        lua_getfield(state, 1, "types");
        if (!lua_isnil(state, -1)) {
            if (lua_type(state, -1) != LUA_TTABLE) {
                return luaL_error(
                    state, "dr.game_data.find_recipes option types must be a list");
            }
            const lua_Integer count = luaL_len(state, -1);
            if (count < 1 || count > 4) {
                return luaL_error(
                    state, "dr.game_data.find_recipes accepts one to four types");
            }
            for (lua_Integer index = 1; index <= count; ++index) {
                lua_rawgeti(state, -1, index);
                if (lua_type(state, -1) != LUA_TSTRING) {
                    return luaL_error(
                        state, "dr.game_data.find_recipes types must be strings");
                }
                size_t length = 0;
                const char* value = lua_tolstring(state, -1, &length);
                query.types.append(QString::fromUtf8(
                    value, static_cast<int>(length)));
                lua_pop(state, 1);
            }
        }
        lua_pop(state, 1);
        lua_getfield(state, 1, "work_order");
        if (!lua_isnil(state, -1)) {
            if (!lua_isboolean(state, -1)) {
                return luaL_error(
                    state,
                    "dr.game_data.find_recipes option work_order must be boolean");
            }
            query.workOrderOnly = lua_toboolean(state, -1) != 0;
        }
        lua_pop(state, 1);
        query.continuation = continuationOption(
            state, 1, "dr.game_data.find_recipes");
        const GameDataQueryLimits limits;
        const qint64 requestedLimit = integerOption(
            state, 1, "limit", limits.defaultPageRows);
        if (requestedLimit < 1 || requestedLimit > limits.maximumPageRows) {
            return luaL_error(
                state, "dr.game_data.find_recipes page size exceeds its bound");
        }
        query.limit = static_cast<int>(requestedLimit);
    }
    const GameDataValidationResult request = GameDataQueryPolicy::validate(query);
    if (!request.valid) {
        return luaL_error(state, "dr.game_data.find_recipes query is invalid: %s",
                          request.diagnostic.toUtf8().constData());
    }
    if (module->service_ == nullptr)
        return pushFailure(state, GameDataError::Unavailable);

    const RecipePageResult result = module->service_->findRecipes(query);
    if (!result.ok())
        return pushFailure(state, result.error);

    lua_createtable(state, 0, 3);
    lua_createtable(state, result.recipes.size(), 0);
    int index = 1;
    for (const RecipeRecord& recipe : result.recipes) {
        pushRecipe(state, recipe);
        lua_rawseti(state, -2, index++);
    }
    lua_setfield(state, -2, "recipes");
    lua_pushboolean(state, result.hasMore);
    lua_setfield(state, -2, "has_more");
    if (result.continuation.isEmpty()) {
        lua_pushnil(state);
    } else {
        lua_pushlstring(state, result.continuation.constData(),
                        static_cast<size_t>(result.continuation.size()));
    }
    lua_setfield(state, -2, "continuation");
    return 1;
}

} // namespace GrayEngine
