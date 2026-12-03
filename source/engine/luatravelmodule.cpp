#include "luatravelmodule.h"

#include "crossingprocedures.h"
#include "luaprojectionschema.h"
#include "travelgraph.h"
#include "travelsession.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace {

using GrayEngine::TravelAction;
using GrayEngine::TravelActionKind;
using GrayEngine::TravelCostProvenance;
using GrayEngine::TravelDestinationReason;
using GrayEngine::TravelDirection;
using GrayEngine::TravelRouteReason;

const char* destinationReasonName(TravelDestinationReason reason) {
    switch (reason) {
    case TravelDestinationReason::Resolved: return "resolved";
    case TravelDestinationReason::UnknownRoom: return "unknown_room";
    case TravelDestinationReason::UnknownTag: return "unknown_tag";
    case TravelDestinationReason::AmbiguousTag: return "ambiguous_tag";
    case TravelDestinationReason::InvalidRequest: return "invalid_request";
    }
    return "invalid_request";
}

const char* routeReasonName(TravelRouteReason reason) {
    switch (reason) {
    case TravelRouteReason::RouteFound: return "route_found";
    case TravelRouteReason::AlreadyAtDestination:
        return "already_at_destination";
    case TravelRouteReason::UnknownStartRoom: return "unknown_start_room";
    case TravelRouteReason::UnknownDestinationRoom:
        return "unknown_destination_room";
    case TravelRouteReason::Unreachable: return "unreachable";
    case TravelRouteReason::RouteTooLong: return "route_too_long";
    case TravelRouteReason::Cancelled: return "cancelled";
    case TravelRouteReason::InvalidRequest: return "invalid_request";
    }
    return "invalid_request";
}

const char* actionKindName(TravelActionKind kind) {
    switch (kind) {
    case TravelActionKind::Unspecified: return "unspecified";
    case TravelActionKind::Direction: return "direction";
    case TravelActionKind::Go: return "go";
    case TravelActionKind::Climb: return "climb";
    case TravelActionKind::Wait: return "wait";
    case TravelActionKind::Say: return "say";
    case TravelActionKind::Interact: return "interact";
    case TravelActionKind::Compound: return "compound";
    case TravelActionKind::Procedure: return "procedure";
    case TravelActionKind::Unsupported: return "unsupported";
    }
    return "unspecified";
}

const char* directionName(TravelDirection direction) {
    switch (direction) {
    case TravelDirection::North: return "north";
    case TravelDirection::South: return "south";
    case TravelDirection::East: return "east";
    case TravelDirection::West: return "west";
    case TravelDirection::Northeast: return "northeast";
    case TravelDirection::Northwest: return "northwest";
    case TravelDirection::Southeast: return "southeast";
    case TravelDirection::Southwest: return "southwest";
    case TravelDirection::Up: return "up";
    case TravelDirection::Down: return "down";
    case TravelDirection::Out: return "out";
    case TravelDirection::Aft: return "aft";
    case TravelDirection::Forward: return "forward";
    case TravelDirection::Port: return "port";
    case TravelDirection::Starboard: return "starboard";
    }
    return "north";
}

const char* startReasonName(GrayEngine::TravelStartReason reason) {
    using GrayEngine::TravelStartReason;
    switch (reason) {
    case TravelStartReason::Started: return "started";
    case TravelStartReason::Unavailable: return "unavailable";
    case TravelStartReason::Busy: return "busy";
    case TravelStartReason::UnknownLocation: return "unknown_location";
    case TravelStartReason::Unresolved: return "unresolved";
    case TravelStartReason::AmbiguousDestination: return "ambiguous_destination";
    case TravelStartReason::AlreadyThere: return "already_there";
    case TravelStartReason::NoRoute: return "no_route";
    case TravelStartReason::RouteNotExecutable: return "route_not_executable";
    case TravelStartReason::Dead: return "dead";
    case TravelStartReason::InvalidRequest: return "invalid_request";
    }
    return "invalid_request";
}

const char* executionReasonName(GrayEngine::TravelExecutionReason reason) {
    using GrayEngine::TravelExecutionReason;
    switch (reason) {
    case TravelExecutionReason::NotStarted: return "not_started";
    case TravelExecutionReason::InProgress: return "in_progress";
    case TravelExecutionReason::Arrived: return "arrived";
    case TravelExecutionReason::InvalidRoute: return "invalid_route";
    case TravelExecutionReason::StartMismatch: return "start_mismatch";
    case TravelExecutionReason::UnsupportedEdge: return "unsupported_edge";
    case TravelExecutionReason::CommandFailure: return "command_failure";
    case TravelExecutionReason::Timeout: return "timeout";
    case TravelExecutionReason::WrongRoom: return "wrong_room";
    case TravelExecutionReason::CrossingUnavailable:
        return "crossing_unavailable";
    case TravelExecutionReason::Interrupted: return "interrupted";
    case TravelExecutionReason::Disconnected: return "disconnected";
    case TravelExecutionReason::Cancelled: return "cancelled";
    }
    return "not_started";
}

const char* searchReasonName(GrayEngine::TravelSearchReason reason) {
    using GrayEngine::TravelSearchReason;
    switch (reason) {
    case TravelSearchReason::Matched: return "matched";
    case TravelSearchReason::NoMatches: return "no_matches";
    case TravelSearchReason::UnknownStartRoom: return "unknown_start_room";
    case TravelSearchReason::Cancelled: return "cancelled";
    case TravelSearchReason::InvalidRequest: return "invalid_request";
    }
    return "invalid_request";
}

// Strict result schema for dr.travel.search (2026-08-13 read discipline):
// declared-but-absent fields (matched_tag on a title match, costs on an
// unreachable candidate) read as nil; a typo raises naming the field.
const char* searchMatchKindName(GrayEngine::TravelSearchMatchKind kind) {
    using GrayEngine::TravelSearchMatchKind;
    switch (kind) {
    case TravelSearchMatchKind::Tag: return "tag";
    case TravelSearchMatchKind::Title: return "title";
    case TravelSearchMatchKind::Description: return "description";
    }
    return "title";
}

const GrayEngine::SchemaNode searchCandidateFields[] = {
    { QStringLiteral("room_id"), GrayEngine::SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("title"), GrayEngine::SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("matched"), GrayEngine::SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("matched_tag"), GrayEngine::SchemaNode::Kind::Scalar,
      true, nullptr, 0 },
    { QStringLiteral("reachable"), GrayEngine::SchemaNode::Kind::Scalar,
      false, nullptr, 0 },
    { QStringLiteral("total_cost_ms"), GrayEngine::SchemaNode::Kind::Scalar,
      true, nullptr, 0 },
    { QStringLiteral("step_count"), GrayEngine::SchemaNode::Kind::Scalar,
      true, nullptr, 0 },
};

const GrayEngine::SchemaNode searchCandidateElement[] = {
    { QString(), GrayEngine::SchemaNode::Kind::Object, false,
      searchCandidateFields,
      static_cast<int>(sizeof(searchCandidateFields)
                       / sizeof(searchCandidateFields[0])) },
};

const GrayEngine::SchemaNode searchResultFields[] = {
    { QStringLiteral("ok"), GrayEngine::SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("reason"), GrayEngine::SchemaNode::Kind::Scalar, false,
      nullptr, 0 },
    { QStringLiteral("generation"), GrayEngine::SchemaNode::Kind::Scalar,
      false, nullptr, 0 },
    { QStringLiteral("total_match_count"),
      GrayEngine::SchemaNode::Kind::Scalar, false, nullptr, 0 },
    { QStringLiteral("candidates"), GrayEngine::SchemaNode::Kind::Array,
      false, searchCandidateElement, 1 },
};

const GrayEngine::SchemaNode searchResultRoot = {
    QString(), GrayEngine::SchemaNode::Kind::Object, false,
    searchResultFields,
    static_cast<int>(sizeof(searchResultFields)
                     / sizeof(searchResultFields[0])),
};

const char* provenanceName(TravelCostProvenance provenance) {
    switch (provenance) {
    case TravelCostProvenance::Unknown: return "unknown";
    case TravelCostProvenance::Estimated: return "estimated";
    case TravelCostProvenance::Measured: return "measured";
    }
    return "unknown";
}

void setStringField(lua_State* state, const char* field, const QString& value) {
    const QByteArray encoded = value.toUtf8();
    lua_pushlstring(state, encoded.constData(),
                    static_cast<size_t>(encoded.size()));
    lua_setfield(state, -2, field);
}

int pushUnavailable(lua_State* state) {
    lua_pushnil(state);
    lua_pushliteral(state, "unavailable");
    return 2;
}

qint64 requiredIntegerField(lua_State* state, int tableIndex,
                            const char* field, const char* endpoint) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_getfield(state, tableIndex, field);
    if (lua_type(state, -1) != LUA_TNUMBER || !lua_isinteger(state, -1)) {
        luaL_error(state, "%s requires integer option %s", endpoint, field);
    }
    const qint64 value = static_cast<qint64>(lua_tointeger(state, -1));
    lua_pop(state, 1);
    return value;
}

// One route step as a bounded table. Compound sub-steps are summarized by
// count and kind list only; the engine executes routes natively, so Lua
// never needs the full nested command material.
void pushRouteStep(lua_State* state, const GrayEngine::TravelRouteStep& step) {
    lua_createtable(state, 0, 7);
    lua_pushinteger(state, static_cast<lua_Integer>(step.fromRoomId));
    lua_setfield(state, -2, "from");
    lua_pushinteger(state, static_cast<lua_Integer>(step.toRoomId));
    lua_setfield(state, -2, "to");
    lua_pushstring(state, actionKindName(step.action.kind));
    lua_setfield(state, -2, "kind");
    switch (step.action.kind) {
    case TravelActionKind::Direction:
        lua_pushstring(state, directionName(step.action.direction));
        lua_setfield(state, -2, "direction");
        break;
    case TravelActionKind::Go:
    case TravelActionKind::Climb:
    case TravelActionKind::Say:
    case TravelActionKind::Interact:
    case TravelActionKind::Procedure:
    case TravelActionKind::Unsupported:
        setStringField(state, "text", step.action.text);
        break;
    case TravelActionKind::Wait:
        lua_pushinteger(state, static_cast<lua_Integer>(step.action.waitMs));
        lua_setfield(state, -2, "wait_ms");
        break;
    case TravelActionKind::Compound:
        lua_pushinteger(state,
                        static_cast<lua_Integer>(step.action.steps.size()));
        lua_setfield(state, -2, "sub_steps");
        break;
    case TravelActionKind::Unspecified:
        break;
    }
    lua_pushinteger(state, static_cast<lua_Integer>(step.cost.ms));
    lua_setfield(state, -2, "cost_ms");
    lua_pushstring(state, provenanceName(step.cost.provenance));
    lua_setfield(state, -2, "cost_provenance");
}

} // namespace

namespace GrayEngine {

void LuaTravelModule::setGraph(const TravelGraph* graph) {
    graph_ = graph;
}

void LuaTravelModule::setSession(TravelSession* session) {
    session_ = session;
}

void LuaTravelModule::setTravelerFactsProvider(
    std::function<QHash<QString, QString>()> provider) {
    travelerFactsProvider_ = std::move(provider);
}

QHash<QString, QString> LuaTravelModule::travelerFacts() const {
    return travelerFactsProvider_ ? travelerFactsProvider_()
                                  : QHash<QString, QString>();
}

// dr.travel.room_name(key) -> "h12" for an event room, else the number
// as text; dr.travel.room_key("h12" or "10190") -> the room key, or nil
// (Brachius 2026-11-01: event-island rooms carry our own h-names).
static int travelRoomName(lua_State* state) {
    const lua_Integer key = luaL_checkinteger(state, 1);
    const QByteArray label = GrayEngine::roomLabel(static_cast<qint64>(key)).toUtf8();
    lua_pushlstring(state, label.constData(), static_cast<size_t>(label.size()));
    return 1;
}

static int travelRoomKey(lua_State* state) {
    size_t length = 0;
    const char* text = luaL_checklstring(state, 1, &length);
    const QString value = QString::fromUtf8(text, static_cast<int>(length)).trimmed();
    qint64 key = 0;
    bool numeric = false;
    const qint64 number = value.toLongLong(&numeric);
    if (numeric && number > 0)
        key = number;
    else if (!GrayEngine::eventRoomKeyFromName(value, &key))
        key = 0;
    if (key <= 0) {
        lua_pushnil(state);
        return 1;
    }
    lua_pushinteger(state, static_cast<lua_Integer>(key));
    return 1;
}

void LuaTravelModule::install(lua_State* state, int parentTableIndex) {
    parentTableIndex = lua_absindex(state, parentTableIndex);
    lua_newtable(state);
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::resolve, 1);
    lua_setfield(state, -2, "resolve");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::route, 1);
    lua_setfield(state, -2, "route");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::search, 1);
    lua_setfield(state, -2, "search");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::room, 1);
    lua_setfield(state, -2, "room");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::start, 1);
    lua_setfield(state, -2, "start");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::status, 1);
    lua_setfield(state, -2, "status");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::cancelTravel, 1);
    lua_setfield(state, -2, "cancel");
    lua_pushlightuserdata(state, this);
    lua_pushcclosure(state, &LuaTravelModule::automap, 1);
    lua_setfield(state, -2, "automap");
    lua_pushcfunction(state, &travelRoomName);
    lua_setfield(state, -2, "room_name");
    lua_pushcfunction(state, &travelRoomKey);
    lua_setfield(state, -2, "room_key");
    lua_setfield(state, parentTableIndex, "travel");
}

int LuaTravelModule::automap(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    QString word;
    if (lua_gettop(state) >= 1 && lua_type(state, 1) == LUA_TSTRING) {
        size_t length = 0;
        const char* value = lua_tolstring(state, 1, &length);
        word = QString::fromUtf8(value, static_cast<int>(length));
    }
    lua_createtable(state, 0, 2);
    if (module->session_ == nullptr) {
        lua_pushboolean(state, 0);
        lua_setfield(state, -2, "ok");
        setStringField(state, "message",
                       QStringLiteral("automap cannot record here: this session has no travel map."));
        return 1;
    }
    const QString message = module->session_->automap(word);
    lua_pushboolean(state, 1);
    lua_setfield(state, -2, "ok");
    setStringField(state, "message", message);
    return 1;
}

int LuaTravelModule::room(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TNUMBER
            || !lua_isinteger(state, 1)) {
        return luaL_error(state, "dr.travel.room requires one integer room id");
    }
    if (module->graph_ == nullptr) return pushUnavailable(state);
    const qint64 roomId = static_cast<qint64>(lua_tointeger(state, 1));
    if (!module->graph_->containsRoom(roomId)) {
        lua_pushnil(state);
        lua_pushliteral(state, "unknown_room");
        return 2;
    }
    const TravelRoom room = module->graph_->room(roomId);
    lua_createtable(state, 0, 6);
    lua_pushinteger(state, static_cast<lua_Integer>(room.roomId));
    lua_setfield(state, -2, "room_id");
    setStringField(state, "title", room.title);
    lua_createtable(state, room.extraTitles.size(), 0);
    for (int index = 0; index < room.extraTitles.size(); ++index) {
        const QByteArray text = room.extraTitles.at(index).toUtf8();
        lua_pushlstring(state, text.constData(),
                        static_cast<size_t>(text.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "extra_titles");
    lua_createtable(state, room.descriptions.size(), 0);
    for (int index = 0; index < room.descriptions.size(); ++index) {
        const QByteArray text = room.descriptions.at(index).toUtf8();
        lua_pushlstring(state, text.constData(),
                        static_cast<size_t>(text.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "descriptions");
    lua_createtable(state, room.tags.size(), 0);
    for (int index = 0; index < room.tags.size(); ++index) {
        const QByteArray text = room.tags.at(index).toUtf8();
        lua_pushlstring(state, text.constData(),
                        static_cast<size_t>(text.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "tags");
    lua_pushinteger(state,
                    static_cast<lua_Integer>(module->graph_->generation()));
    lua_setfield(state, -2, "generation");
    return 1;
}

// The movement call. Asynchronous by design: start() begins one attempt,
// status() reports typed progress, cancel() stops it. Blocking/retry policy
// stays in Lua where the script owns it.
int LuaTravelModule::start(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TTABLE)
        return luaL_error(state, "dr.travel.start requires one options table");
    lua_getfield(state, 1, "room_id");
    const bool hasRoomId = !lua_isnil(state, -1);
    lua_pop(state, 1);
    lua_getfield(state, 1, "tag");
    const bool hasTag = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (hasRoomId == hasTag) {
        return luaL_error(
            state, "dr.travel.start requires exactly one of room_id or tag");
    }
    if (module->session_ == nullptr)
        return pushUnavailable(state);

    TravelStartResult result;
    if (hasRoomId) {
        const qint64 roomId = requiredIntegerField(
            state, 1, "room_id", "dr.travel.start");
        result = module->session_->startToRoom(roomId);
    } else {
        lua_getfield(state, 1, "tag");
        if (lua_type(state, -1) != LUA_TSTRING)
            return luaL_error(state, "dr.travel.start option tag must be a string");
        size_t length = 0;
        const char* value = lua_tolstring(state, -1, &length);
        const QByteArray encoded(value, static_cast<int>(length));
        const QString decoded = QString::fromUtf8(encoded);
        if (decoded.toUtf8() != encoded)
            return luaL_error(state, "dr.travel.start option tag must be valid UTF-8");
        lua_pop(state, 1);
        result = module->session_->startToTag(decoded);
    }

    lua_createtable(state, 0, 7);
    lua_pushboolean(state, result.started);
    lua_setfield(state, -2, "started");
    lua_pushstring(state, startReasonName(result.reason));
    lua_setfield(state, -2, "reason");
    if (!result.diagnostic.isEmpty())
        setStringField(state, "diagnostic", result.diagnostic);
    if (result.resolution.resolved) {
        lua_pushinteger(state,
                        static_cast<lua_Integer>(result.resolution.roomId));
        lua_setfield(state, -2, "destination");
    }
    if (!result.resolution.candidateRoomIds.isEmpty()) {
        lua_createtable(state, result.resolution.candidateRoomIds.size(), 0);
        for (int index = 0;
             index < result.resolution.candidateRoomIds.size(); ++index) {
            lua_pushinteger(state, static_cast<lua_Integer>(
                result.resolution.candidateRoomIds.at(index)));
            lua_rawseti(state, -2, index + 1);
        }
        lua_setfield(state, -2, "candidates");
    }
    if (result.started || result.route.ok) {
        lua_pushinteger(state,
                        static_cast<lua_Integer>(result.route.steps.size()));
        lua_setfield(state, -2, "step_count");
        lua_pushinteger(state,
                        static_cast<lua_Integer>(result.route.totalCostMs));
        lua_setfield(state, -2, "total_cost_ms");
    }
    return 1;
}

int LuaTravelModule::status(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (module->session_ == nullptr)
        return pushUnavailable(state);
    const TravelSessionStatus value = module->session_->status();
    lua_createtable(state, 0, 8);
    lua_pushboolean(state, value.active);
    lua_setfield(state, -2, "active");
    lua_pushstring(state, executionReasonName(value.execution.reason));
    lua_setfield(state, -2, "reason");
    lua_pushboolean(state, value.execution.ok);
    lua_setfield(state, -2, "ok");
    lua_pushinteger(state,
                    static_cast<lua_Integer>(value.execution.completedSteps));
    lua_setfield(state, -2, "completed_steps");
    lua_pushinteger(state,
                    static_cast<lua_Integer>(value.execution.totalSteps));
    lua_setfield(state, -2, "total_steps");
    lua_pushinteger(state, static_cast<lua_Integer>(
                        value.execution.verifiedArrivals));
    lua_setfield(state, -2, "verified_arrivals");
    lua_pushinteger(state, static_cast<lua_Integer>(
                        value.execution.unverifiedArrivals));
    lua_setfield(state, -2, "unverified_arrivals");
    if (value.destinationRoomId >= 0) {
        lua_pushinteger(state,
                        static_cast<lua_Integer>(value.destinationRoomId));
        lua_setfield(state, -2, "destination");
    }
    if (!value.execution.diagnostic.isEmpty())
        setStringField(state, "diagnostic", value.execution.diagnostic);
    if (value.lastResponse.matched) {
        lua_pushstring(state, GrayEngine::travelResponseCategoryName(
                                  value.lastResponse.category));
        lua_setfield(state, -2, "response_category");
        lua_pushstring(state, GrayEngine::travelResponseRecoveryName(
                                  value.lastResponse.recovery));
        lua_setfield(state, -2, "response_recovery");
        setStringField(state, "response_text", value.lastResponse.matchedText);
    }
    return 1;
}

int LuaTravelModule::cancelTravel(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (module->session_ == nullptr)
        return pushUnavailable(state);
    const bool wasActive = module->session_->active();
    module->session_->cancel();
    lua_pushboolean(state, wasActive);
    return 1;
}

int LuaTravelModule::resolve(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TTABLE) {
        return luaL_error(
            state, "dr.travel.resolve requires one options table");
    }
    lua_getfield(state, 1, "room_id");
    const bool hasRoomId = !lua_isnil(state, -1);
    lua_pop(state, 1);
    lua_getfield(state, 1, "tag");
    const bool hasTag = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (hasRoomId == hasTag) {
        return luaL_error(
            state,
            "dr.travel.resolve requires exactly one of room_id or tag");
    }
    if (module->graph_ == nullptr)
        return pushUnavailable(state);

    TravelDestinationResult result;
    if (hasRoomId) {
        const qint64 roomId = requiredIntegerField(
            state, 1, "room_id", "dr.travel.resolve");
        result = module->graph_->resolveRoom(roomId);
    } else {
        lua_getfield(state, 1, "tag");
        if (lua_type(state, -1) != LUA_TSTRING) {
            return luaL_error(
                state, "dr.travel.resolve option tag must be a string");
        }
        size_t length = 0;
        const char* value = lua_tolstring(state, -1, &length);
        const QByteArray encoded(value, static_cast<int>(length));
        const QString decoded = QString::fromUtf8(encoded);
        if (decoded.toUtf8() != encoded) {
            return luaL_error(
                state, "dr.travel.resolve option tag must be valid UTF-8");
        }
        lua_pop(state, 1);
        result = module->graph_->resolveTag(decoded);
    }

    lua_createtable(state, 0, 6);
    lua_pushboolean(state, result.resolved);
    lua_setfield(state, -2, "resolved");
    lua_pushstring(state, destinationReasonName(result.reason));
    lua_setfield(state, -2, "reason");
    if (result.resolved) {
        lua_pushinteger(state, static_cast<lua_Integer>(result.roomId));
        lua_setfield(state, -2, "room_id");
    }
    if (!result.candidateRoomIds.isEmpty()) {
        lua_createtable(state, result.candidateRoomIds.size(), 0);
        for (int index = 0; index < result.candidateRoomIds.size(); ++index) {
            lua_pushinteger(state, static_cast<lua_Integer>(
                                       result.candidateRoomIds.at(index)));
            lua_rawseti(state, -2, index + 1);
        }
        lua_setfield(state, -2, "candidates");
        lua_pushinteger(state,
                        static_cast<lua_Integer>(result.totalCandidateCount));
        lua_setfield(state, -2, "total_candidates");
    }
    lua_pushinteger(state, static_cast<lua_Integer>(result.generation));
    lua_setfield(state, -2, "generation");
    return 1;
}

// Distance-ranked destination search: dr.travel.search{ text = "bank",
// from = <room_id, defaults to the session's observed room>, limit = N }.
// Tags and titles are DATA (the pack's community vocabulary); the engine
// owns only the matching and ranking mechanics.
int LuaTravelModule::search(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TTABLE)
        return luaL_error(state, "dr.travel.search requires one options table");

    lua_getfield(state, 1, "text");
    if (lua_type(state, -1) != LUA_TSTRING)
        return luaL_error(state,
                          "dr.travel.search option text must be a string");
    size_t length = 0;
    const char* value = lua_tolstring(state, -1, &length);
    const QByteArray encoded(value, static_cast<int>(length));
    const QString text = QString::fromUtf8(encoded);
    if (text.toUtf8() != encoded)
        return luaL_error(state,
                          "dr.travel.search option text must be valid UTF-8");
    lua_pop(state, 1);

    lua_getfield(state, 1, "limit");
    qint64 limit = 10;
    if (!lua_isnil(state, -1)) {
        if (lua_type(state, -1) != LUA_TNUMBER || !lua_isinteger(state, -1))
            return luaL_error(
                state, "dr.travel.search option limit must be an integer");
        limit = static_cast<qint64>(lua_tointeger(state, -1));
        if (limit < 1 || limit > TravelGraph::maximumSearchResults())
            return luaL_error(state,
                              "dr.travel.search option limit must be 1..%d",
                              TravelGraph::maximumSearchResults());
    }
    lua_pop(state, 1);

    if (module->graph_ == nullptr)
        return pushUnavailable(state);

    lua_getfield(state, 1, "from");
    qint64 from = -1;
    const bool hasFrom = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (hasFrom) {
        from = requiredIntegerField(state, 1, "from", "dr.travel.search");
    } else {
        from = module->session_ ? module->session_->observedRoomId() : -1;
        if (from < 0) {
            QJsonObject object;
            object.insert(QStringLiteral("ok"), false);
            object.insert(QStringLiteral("reason"),
                          QStringLiteral("no_observed_room"));
            object.insert(QStringLiteral("generation"),
                          static_cast<double>(module->graph_->generation()));
            object.insert(QStringLiteral("total_match_count"), 0);
            object.insert(QStringLiteral("candidates"), QJsonArray());
            LuaProjectionSchema::pushValidated(
                state, object, &searchResultRoot,
                QStringLiteral("dr.travel.search()"));
            return 1;
        }
    }

    const QHash<QString, QString> facts = module->travelerFacts();
    const QSet<QPair<qint64, qint64>>* refused =
        module->session_ != nullptr ? &module->session_->refusedCrossings()
                                    : nullptr;
    const TravelSearchResult result = module->graph_->searchDestinations(
        text, from, static_cast<int>(limit), {}, &facts, refused);

    QJsonObject object;
    object.insert(QStringLiteral("ok"), result.ok);
    object.insert(QStringLiteral("reason"), searchReasonName(result.reason));
    object.insert(QStringLiteral("generation"),
                  static_cast<double>(result.generation));
    object.insert(QStringLiteral("total_match_count"), result.totalMatchCount);
    QJsonArray candidates;
    for (const TravelSearchCandidate& candidate : result.candidates) {
        QJsonObject entry;
        entry.insert(QStringLiteral("room_id"),
                     static_cast<double>(candidate.roomId));
        entry.insert(QStringLiteral("title"), candidate.title);
        entry.insert(QStringLiteral("matched"),
                     QString::fromLatin1(
                         searchMatchKindName(candidate.matchKind)));
        entry.insert(QStringLiteral("matched_tag"),
                     candidate.matchedTag.isEmpty()
                         ? QJsonValue(QJsonValue::Null)
                         : QJsonValue(candidate.matchedTag));
        entry.insert(QStringLiteral("reachable"), candidate.reachable);
        entry.insert(QStringLiteral("total_cost_ms"),
                     candidate.reachable
                         ? QJsonValue(static_cast<double>(candidate.totalCostMs))
                         : QJsonValue(QJsonValue::Null));
        entry.insert(QStringLiteral("step_count"),
                     candidate.reachable ? QJsonValue(candidate.stepCount)
                                         : QJsonValue(QJsonValue::Null));
        candidates.append(entry);
    }
    object.insert(QStringLiteral("candidates"), candidates);
    LuaProjectionSchema::pushValidated(state, object, &searchResultRoot,
                                       QStringLiteral("dr.travel.search()"));
    return 1;
}

int LuaTravelModule::route(lua_State* state) {
    LuaTravelModule* module = static_cast<LuaTravelModule*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1 || lua_type(state, 1) != LUA_TTABLE)
        return luaL_error(state, "dr.travel.route requires one options table");
    const qint64 from = requiredIntegerField(state, 1, "from",
                                             "dr.travel.route");
    const qint64 to = requiredIntegerField(state, 1, "to", "dr.travel.route");
    if (module->graph_ == nullptr)
        return pushUnavailable(state);

    const QHash<QString, QString> facts = module->travelerFacts();
    const QSet<QPair<qint64, qint64>>* refused =
        module->session_ != nullptr ? &module->session_->refusedCrossings()
                                    : nullptr;
    const TravelRouteResult result = module->graph_->planRoute(
        from, to, {}, &facts, refused);

    lua_createtable(state, 0, 8);
    lua_pushboolean(state, result.ok);
    lua_setfield(state, -2, "ok");
    lua_pushstring(state, routeReasonName(result.reason));
    lua_setfield(state, -2, "reason");
    lua_pushinteger(state, static_cast<lua_Integer>(result.generation));
    lua_setfield(state, -2, "generation");
    lua_pushinteger(state, static_cast<lua_Integer>(result.totalCostMs));
    lua_setfield(state, -2, "total_cost_ms");
    lua_pushinteger(state, static_cast<lua_Integer>(result.steps.size()));
    lua_setfield(state, -2, "step_count");

    int unsupportedSteps = 0;
    for (const TravelRouteStep& step : result.steps) {
        if (step.action.kind == TravelActionKind::Unsupported)
            ++unsupportedSteps;
    }
    lua_pushinteger(state, static_cast<lua_Integer>(unsupportedSteps));
    lua_setfield(state, -2, "unsupported_steps");

    // Every crossing procedure on the route (the detailed step list below
    // is truncated on long routes), and the fares among them from the
    // crossing catalog, so the walk scripts can settle a toll before
    // leaving (2026-09-16, Segoltha ferry).
    const CrossingProcedureCatalog* catalog =
        module->session_ != nullptr ? module->session_->crossingCatalog() : nullptr;
    lua_newtable(state);
    int procedureCount = 0;
    lua_newtable(state);
    int fareCount = 0;
    for (const TravelRouteStep& step : result.steps) {
        if (step.action.kind != TravelActionKind::Procedure)
            continue;
        const QString name = step.action.text;
        lua_pushstring(state, name.toUtf8().constData());
        lua_rawseti(state, -3, ++procedureCount);
        if (catalog == nullptr || !catalog->contains(name))
            continue;
        const CrossingFare fare = catalog->procedure(name).fare;
        if (!fare.present())
            continue;
        lua_createtable(state, 0, 6);
        setStringField(state, "procedure", name);
        lua_pushinteger(state, static_cast<lua_Integer>(step.fromRoomId));
        lua_setfield(state, -2, "from");
        lua_pushinteger(state, static_cast<lua_Integer>(step.toRoomId));
        lua_setfield(state, -2, "to");
        setStringField(state, "currency", fare.currency);
        lua_pushinteger(state, static_cast<lua_Integer>(fare.copper));
        lua_setfield(state, -2, "copper");
        lua_pushboolean(state, fare.roundTrip);
        lua_setfield(state, -2, "round_trip");
        if (!fare.exchangeSpend.isEmpty()) {
            lua_createtable(state, 0, 3);
            setStringField(state, "spend", fare.exchangeSpend);
            lua_pushinteger(state, static_cast<lua_Integer>(fare.exchangeMinimumCopper));
            lua_setfield(state, -2, "minimum_copper");
            if (!fare.exchangeWithdraw.isEmpty())
                setStringField(state, "withdraw", fare.exchangeWithdraw);
            lua_setfield(state, -2, "exchange");
        }
        lua_rawseti(state, -2, ++fareCount);
    }
    lua_setfield(state, -3, "fares");
    lua_setfield(state, -2, "procedures");

    const int detailed = qMin(result.steps.size(), maximumDetailedRouteSteps());
    lua_createtable(state, detailed, 0);
    for (int index = 0; index < detailed; ++index) {
        pushRouteStep(state, result.steps.at(index));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "steps");
    lua_pushboolean(state, result.steps.size() > detailed);
    lua_setfield(state, -2, "steps_truncated");
    return 1;
}

} // namespace GrayEngine
