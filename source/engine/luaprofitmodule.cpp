#include "luaprofitmodule.h"

#include "financialledgerstore.h"

#include <QByteArray>
#include <QJsonObject>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace {

QString checkedString(lua_State* state, int table, const char* field,
                      bool required = true) {
    table = lua_absindex(state, table);
    lua_getfield(state, table, field);
    if (lua_isnil(state, -1) && !required) {
        lua_pop(state, 1);
        return QString();
    }
    if (lua_type(state, -1) != LUA_TSTRING)
        luaL_error(state, "dr.profit field %s must be a string", field);
    size_t length = 0;
    const char* text = lua_tolstring(state, -1, &length);
    if (length > 4096) luaL_error(state, "dr.profit field %s is too long", field);
    const QByteArray encoded(text, static_cast<int>(length));
    const QString value = QString::fromUtf8(encoded);
    if (value.toUtf8() != encoded)
        luaL_error(state, "dr.profit field %s must be valid UTF-8", field);
    lua_pop(state, 1);
    return value;
}

qint64 checkedInteger(lua_State* state, int table, const char* field,
                      qint64 fallback = 0, bool required = false) {
    table = lua_absindex(state, table);
    lua_getfield(state, table, field);
    if (lua_isnil(state, -1) && !required) {
        lua_pop(state, 1);
        return fallback;
    }
    if (!lua_isinteger(state, -1))
        luaL_error(state, "dr.profit field %s must be an integer", field);
    const qint64 value = static_cast<qint64>(lua_tointeger(state, -1));
    lua_pop(state, 1);
    return value;
}

bool checkedBoolean(lua_State* state, int table, const char* field,
                    bool fallback = false) {
    table = lua_absindex(state, table);
    lua_getfield(state, table, field);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return fallback;
    }
    if (lua_type(state, -1) != LUA_TBOOLEAN)
        luaL_error(state, "dr.profit field %s must be a boolean", field);
    const bool value = lua_toboolean(state, -1) != 0;
    lua_pop(state, 1);
    return value;
}

QJsonObject checkedDetails(lua_State* state, int table) {
    table = lua_absindex(state, table);
    QJsonObject result;
    lua_getfield(state, table, "details");
    if (lua_isnil(state, -1)) { lua_pop(state, 1); return result; }
    if (!lua_istable(state, -1)) luaL_error(state, "dr.profit details must be a table");
    const int details = lua_absindex(state, -1);
    int count = 0;
    lua_pushnil(state);
    while (lua_next(state, details) != 0) {
        if (++count > 32 || lua_type(state, -2) != LUA_TSTRING)
            luaL_error(state, "dr.profit details exceeds its bound");
        const QString key = QString::fromUtf8(lua_tostring(state, -2));
        switch (lua_type(state, -1)) {
        case LUA_TSTRING: result.insert(key, QString::fromUtf8(lua_tostring(state, -1))); break;
        case LUA_TBOOLEAN: result.insert(key, lua_toboolean(state, -1) != 0); break;
        case LUA_TNUMBER:
            if (!lua_isinteger(state, -1)) luaL_error(state, "dr.profit detail numbers must be integers");
            result.insert(key, static_cast<double>(lua_tointeger(state, -1)));
            break;
        default: luaL_error(state, "dr.profit detail values must be scalar");
        }
        lua_pop(state, 1);
    }
    lua_pop(state, 1);
    return result;
}

void pushHash(lua_State* state, const char* field,
              const QHash<QString, qint64>& values) {
    lua_newtable(state);
    for (auto iterator = values.constBegin(); iterator != values.constEnd(); ++iterator) {
        const QByteArray key = iterator.key().toUtf8();
        lua_pushinteger(state, static_cast<lua_Integer>(iterator.value()));
        lua_setfield(state, -2, key.constData());
    }
    lua_setfield(state, -2, field);
}

int unavailable(lua_State* state, const GrayEngine::LuaProfitModule* module) {
    Q_UNUSED(module)
    lua_pushnil(state);
    lua_pushliteral(state, "unavailable");
    return 2;
}

int failure(lua_State* state, const QString& error) {
    lua_pushnil(state);
    const QByteArray encoded = error.toUtf8();
    lua_pushlstring(state, encoded.constData(), static_cast<size_t>(encoded.size()));
    return 2;
}

} // namespace

namespace GrayEngine {

LuaProfitModule::LuaProfitModule() = default;
LuaProfitModule::~LuaProfitModule() = default;

void LuaProfitModule::setDirectory(QString directory) {
    directory_ = std::move(directory);
    store_.reset(new FinancialLedgerStore(directory_));
}

void LuaProfitModule::install(lua_State* state, int parentTableIndex) {
    parentTableIndex = lua_absindex(state, parentTableIndex);
    lua_newtable(state);
#define INSTALL_PROFIT(name, method) \
    lua_pushlightuserdata(state, this); \
    lua_pushcclosure(state, &LuaProfitModule::method, 1); \
    lua_setfield(state, -2, name)
    INSTALL_PROFIT("add_event", addEvent);
    INSTALL_PROFIT("identifier_exists", identifierExists);
    INSTALL_PROFIT("next_pouch_id", nextPouchIdentifier);
    INSTALL_PROFIT("recover_open_runtimes", recoverOpenRuntimes);
    INSTALL_PROFIT("start_runtime", startRuntime);
    INSTALL_PROFIT("touch_runtime", touchRuntime);
    INSTALL_PROFIT("end_runtime", endRuntime);
    INSTALL_PROFIT("summary", summary);
#undef INSTALL_PROFIT
    lua_setfield(state, parentTableIndex, "profit");
}

int LuaProfitModule::addEvent(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 1, LUA_TTABLE);
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    FinancialEvent event;
    event.eventId = checkedString(state, 1, "event_id", false);
    event.occurredAt = checkedInteger(state, 1, "occurred_at", 0);
    event.character = checkedString(state, 1, "character");
    event.category = checkedString(state, 1, "category");
    event.source = checkedString(state, 1, "source");
    event.subtype = checkedString(state, 1, "subtype");
    event.creature = checkedString(state, 1, "creature", false);
    event.amountOriginal = checkedInteger(state, 1, "amount", 0, true);
    event.currencyOriginal = checkedString(state, 1, "currency");
    event.duringMaster = checkedBoolean(state, 1, "during_master");
    event.details = checkedDetails(state, 1);
    QString identifier;
    QString error;
    if (!module->store_->addEvent(event, &identifier, &error)) return failure(state, error);
    const QByteArray encoded = identifier.toUtf8();
    lua_pushlstring(state, encoded.constData(), static_cast<size_t>(encoded.size()));
    return 1;
}

int LuaProfitModule::identifierExists(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    size_t length = 0; const char* value = luaL_checklstring(state, 1, &length);
    bool exists = false; QString error;
    if (!module->store_->identifierExists(QString::fromUtf8(value, static_cast<int>(length)), &exists, &error))
        return failure(state, error);
    lua_pushboolean(state, exists); return 1;
}

int LuaProfitModule::nextPouchIdentifier(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    size_t length = 0; const char* value = luaL_checklstring(state, 1, &length);
    QString identifier, error;
    if (!module->store_->nextPouchIdentifier(QString::fromUtf8(value, static_cast<int>(length)), &identifier, &error))
        return failure(state, error);
    const QByteArray encoded = identifier.toUtf8();
    lua_pushlstring(state, encoded.constData(), static_cast<size_t>(encoded.size())); return 1;
}

int LuaProfitModule::recoverOpenRuntimes(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    size_t length = 0; const char* value = luaL_checklstring(state, 1, &length); QString error;
    if (!module->store_->recoverOpenRuntimes(QString::fromUtf8(value, static_cast<int>(length)), &error))
        return failure(state, error);
    lua_pushboolean(state, true); return 1;
}

int LuaProfitModule::startRuntime(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 1, LUA_TTABLE);
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    const QString character = checkedString(state, 1, "character");
    const QString script = checkedString(state, 1, "script");
    const QString detail = checkedString(state, 1, "detail", false);
    const QString creature = checkedString(state, 1, "creature", false);
    const qint64 now = checkedInteger(state, 1, "now", 0, true);
    qint64 identifier = 0; QString error;
    if (!module->store_->startRuntime(character, script, detail, creature, now, &identifier, &error))
        return failure(state, error);
    lua_pushinteger(state, static_cast<lua_Integer>(identifier)); return 1;
}

int LuaProfitModule::touchRuntime(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    const qint64 identifier = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 now = static_cast<qint64>(luaL_checkinteger(state, 2)); QString error;
    if (!module->store_->touchRuntime(identifier, now, &error)) return failure(state, error);
    lua_pushboolean(state, true); return 1;
}

int LuaProfitModule::endRuntime(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    const qint64 identifier = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 now = static_cast<qint64>(luaL_checkinteger(state, 2)); QString error;
    if (!module->store_->endRuntime(identifier, now, &error)) return failure(state, error);
    lua_pushboolean(state, true); return 1;
}

int LuaProfitModule::summary(lua_State* state) {
    auto* module = static_cast<LuaProfitModule*>(lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 1, LUA_TTABLE);
    if (!module->store_ || !module->store_->ready()) return unavailable(state, module);
    FinancialSummary summary;
    QString error;
    if (!module->store_->summary(checkedString(state, 1, "character"),
            checkedInteger(state, 1, "from", 0, true),
            checkedString(state, 1, "creature", false),
            checkedInteger(state, 1, "now", 0, true), &summary, &error))
        return failure(state, error);
    lua_createtable(state, 0, 16);
#define SET_INT(field, value) lua_pushinteger(state, static_cast<lua_Integer>(value)); lua_setfield(state, -2, field)
    SET_INT("overall", summary.overall); SET_INT("fees", summary.fees);
    SET_INT("hunting", summary.hunting); SET_INT("workorders", summary.workorders);
    SET_INT("workorder_payments", summary.workorderPayments);
    SET_INT("material_expenses", summary.materialExpenses);
    SET_INT("burgle", summary.burgle); SET_INT("unassigned", summary.unassigned);
#undef SET_INT
    pushHash(state, "hunting_subtypes", summary.huntingSubtypes);
    pushHash(state, "hunting_sources", summary.huntingSources);
    pushHash(state, "runtimes", summary.runtimes);
    pushHash(state, "material_totals", summary.materialTotals);
    pushHash(state, "discipline_amounts", summary.disciplineAmounts);
    pushHash(state, "discipline_seconds", summary.disciplineSeconds);
    return 1;
}

} // namespace GrayEngine
