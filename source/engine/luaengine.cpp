#include "luaengine.h"

#include "commandresponseowner.h"
#include "datafilecache.h"
#include "commandrouter.h"
#include "cooperativetasks.h"
#include "domainstate.h"
#include "luaconfigurationmodule.h"
#include "luagamedatamodule.h"
#include "luaprofitmodule.h"
#include "luaprojectionschema.h"
#include "luatravelmodule.h"
#include "luaexecutionguard.h"
#include "clockdebug.h"
#include "modulestatusregistry.h"
#include "resourceleases.h"
#include "sessionstate.h"
#include "skillstateparser.h"
#include "workflowclient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <cmath>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QTimer>

#include <cstdlib>
#include <initializer_list>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace {

QString localFileRejection(const char* endpoint, const QString& reason) {
    return QStringLiteral("%1 requires a local regular file path: %2")
        .arg(QString::fromLatin1(endpoint), reason);
}

bool isWindowsReservedFileName(const QString& component) {
    QString name = component;
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    name = name.section(QLatin1Char('.'), 0, 0).toUpper();
    if (name == QStringLiteral("CON") || name == QStringLiteral("PRN")
            || name == QStringLiteral("AUX") || name == QStringLiteral("NUL"))
        return true;
    if (name.size() == 4
            && (name.startsWith(QStringLiteral("COM"))
                || name.startsWith(QStringLiteral("LPT")))) {
        const QChar suffix = name.at(3);
        return suffix >= QLatin1Char('1') && suffix <= QLatin1Char('9');
    }
    return false;
}

bool validateLocalRegularFilePath(const QByteArray& encodedPath,
                                  QString* reason) {
    if (encodedPath.isEmpty()) {
        *reason = QStringLiteral("path is empty");
        return false;
    }
    if (encodedPath.contains('\0')) {
        *reason = QStringLiteral("path contains a null byte");
        return false;
    }

    const QString decoded = QString::fromUtf8(encodedPath.constData(),
                                              encodedPath.size());
    if (decoded.toUtf8() != encodedPath) {
        *reason = QStringLiteral("path is not valid UTF-8");
        return false;
    }

    QString path = QDir::fromNativeSeparators(decoded);
    if (path.startsWith(QStringLiteral("//"))
            || path.startsWith(QLatin1Char('/'))) {
        *reason = QStringLiteral("network, device, and root-relative paths are disabled");
        return false;
    }
    if (path.contains(QLatin1Char('*')) || path.contains(QLatin1Char('?'))) {
        *reason = QStringLiteral("wildcards are disabled");
        return false;
    }

    const bool driveAbsolute = path.size() >= 3 && path.at(0).isLetter()
        && path.at(1) == QLatin1Char(':') && path.at(2) == QLatin1Char('/');
    if (path.contains(QLatin1Char(':')) && !driveAbsolute) {
        *reason = QStringLiteral("drive-relative paths and alternate data streams are disabled");
        return false;
    }
    if (driveAbsolute && path.indexOf(QLatin1Char(':'), 2) >= 0) {
        *reason = QStringLiteral("alternate data streams are disabled");
        return false;
    }

    path = driveAbsolute
        ? QDir::cleanPath(path)
        : QDir::cleanPath(QDir::current().absoluteFilePath(path));
    const QStringList components = path.split(QLatin1Char('/'),
                                               QString::SkipEmptyParts);
    for (int index = driveAbsolute ? 1 : 0; index < components.size(); ++index) {
        if (isWindowsReservedFileName(components.at(index))) {
            *reason = QStringLiteral("reserved Windows device names are disabled");
            return false;
        }
    }

#ifdef Q_OS_WIN
    if (path.size() < 3 || !path.at(0).isLetter()
            || path.at(1) != QLatin1Char(':') || path.at(2) != QLatin1Char('/')) {
        *reason = QStringLiteral("path did not resolve to a local drive");
        return false;
    }
    const QString nativePath = QDir::toNativeSeparators(path);
    const QString driveRoot = nativePath.left(3);
    const UINT driveType = GetDriveTypeW(
        reinterpret_cast<LPCWSTR>(driveRoot.utf16()));
    if (driveType != DRIVE_FIXED && driveType != DRIVE_RAMDISK) {
        *reason = QStringLiteral("path is not on a fixed local drive");
        return false;
    }

    QString probe = driveRoot.left(2);
    for (int index = 1; index < components.size(); ++index) {
        probe += QLatin1Char('\\');
        probe += components.at(index);
        const DWORD attributes = GetFileAttributesW(
            reinterpret_cast<LPCWSTR>(probe.utf16()));
        if (attributes == INVALID_FILE_ATTRIBUTES) break;
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            *reason = QStringLiteral("reparse-point paths are disabled");
            return false;
        }
    }
#else
    const QFileInfo info(path);
    if (info.exists() && info.isSymLink()) {
        *reason = QStringLiteral("symbolic-link paths are disabled");
        return false;
    }
#endif
    return true;
}

bool validateLuaPathArgument(lua_State* state, int index,
                             const char* endpoint, QString* rejection) {
    size_t length = 0;
    const char* bytes = luaL_checklstring(state, index, &length);
    QString reason;
    if (validateLocalRegularFilePath(
            QByteArray(bytes, static_cast<int>(length)), &reason))
        return true;
    *rejection = localFileRejection(endpoint, reason);
    return false;
}

int callOriginalLuaFunction(lua_State* state) {
    const int argumentCount = lua_gettop(state);
    lua_pushvalue(state, lua_upvalueindex(1));
    lua_insert(state, 1);
    lua_call(state, argumentCount, LUA_MULTRET);
    return lua_gettop(state);
}

int rejectNativeCpuCall(lua_State* state, const QString& detail) {
    const QByteArray encoded = QStringLiteral("native CPU safety limit: %1")
        .arg(detail).toUtf8();
    return luaL_error(state, "%s", encoded.constData());
}

bool containsLuaPatternSyntax(const QByteArray& pattern) {
    static const QByteArray specials("^$()%.[]*+-?");
    for (const char value : pattern) {
        if (specials.contains(value)) return true;
    }
    return false;
}

int guardedStringCall(lua_State* state, const char* endpoint,
                      bool findSupportsPlain) {
    size_t inputLength = 0;
    size_t patternLength = 0;
    luaL_checklstring(state, 1, &inputLength);
    const char* patternBytes = luaL_checklstring(state, 2, &patternLength);
    if (inputLength > static_cast<size_t>(
            GrayEngine::LuaEngine::MaximumNativeStringInputBytes)) {
        return rejectNativeCpuCall(state, QStringLiteral(
            "%1 input exceeds %2 bytes")
            .arg(QString::fromLatin1(endpoint))
            .arg(GrayEngine::LuaEngine::MaximumNativeStringInputBytes));
    }
    if (patternLength > static_cast<size_t>(
            GrayEngine::LuaEngine::MaximumNativeStringPatternBytes)) {
        return rejectNativeCpuCall(state, QStringLiteral(
            "%1 pattern exceeds %2 bytes")
            .arg(QString::fromLatin1(endpoint))
            .arg(GrayEngine::LuaEngine::MaximumNativeStringPatternBytes));
    }

    const bool explicitlyPlain = findSupportsPlain
        && lua_gettop(state) >= 4 && lua_toboolean(state, 4);
    if (!explicitlyPlain && containsLuaPatternSyntax(
            QByteArray(patternBytes, static_cast<int>(patternLength)))) {
        return rejectNativeCpuCall(state, QStringLiteral(
            "%1 Lua pattern syntax is disabled; use dr.match, dr.captures, "
            "or dr.wait_regex")
            .arg(QString::fromLatin1(endpoint)));
    }
    return callOriginalLuaFunction(state);
}

int guardedStringFind(lua_State* state) {
    return guardedStringCall(state, "string.find", true);
}

int guardedStringMatch(lua_State* state) {
    return guardedStringCall(state, "string.match", false);
}

int guardedStringGmatch(lua_State* state) {
    return guardedStringCall(state, "string.gmatch", false);
}

int guardedStringGsub(lua_State* state) {
    return guardedStringCall(state, "string.gsub", false);
}

int guardedTableSort(lua_State* state) {
    luaL_checktype(state, 1, LUA_TTABLE);
    const lua_Integer count = luaL_len(state, 1);
    if (count > GrayEngine::LuaEngine::MaximumNativeSortItems) {
        return rejectNativeCpuCall(state, QStringLiteral(
            "table.sort supports at most %1 items")
            .arg(GrayEngine::LuaEngine::MaximumNativeSortItems));
    }
    return callOriginalLuaFunction(state);
}

int pushFileRejection(lua_State* state, const QString& rejection,
                      bool includeErrorCode = false) {
    lua_pushnil(state);
    const QByteArray encoded = rejection.toUtf8();
    lua_pushlstring(state, encoded.constData(), static_cast<size_t>(encoded.size()));
    if (includeErrorCode) {
        lua_pushinteger(state, 0);
        return 3;
    }
    return 2;
}

int guardedIoOpen(lua_State* state) {
    QString rejection;
    if (!validateLuaPathArgument(state, 1, "io.open", &rejection))
        return pushFileRejection(state, rejection);
    return callOriginalLuaFunction(state);
}

int guardedIoOutput(lua_State* state) {
    if (lua_gettop(state) == 0 || lua_isnoneornil(state, 1)
            || luaL_testudata(state, 1, LUA_FILEHANDLE) != nullptr)
        return callOriginalLuaFunction(state);
    QString rejection;
    if (!validateLuaPathArgument(state, 1, "io.output", &rejection)) {
        const QByteArray encoded = rejection.toUtf8();
        return luaL_error(state, "%s", encoded.constData());
    }
    return callOriginalLuaFunction(state);
}

int guardedLoadFile(lua_State* state) {
    if (lua_gettop(state) == 0 || lua_isnoneornil(state, 1))
        return pushFileRejection(
            state, localFileRejection("loadfile", QStringLiteral("a path is required")));
    QString rejection;
    if (!validateLuaPathArgument(state, 1, "loadfile", &rejection))
        return pushFileRejection(state, rejection);
    return callOriginalLuaFunction(state);
}

int guardedDoFile(lua_State* state) {
    QString rejection;
    if (lua_gettop(state) == 0 || lua_isnoneornil(state, 1)) {
        rejection = localFileRejection("dofile", QStringLiteral("a path is required"));
    } else if (validateLuaPathArgument(state, 1, "dofile", &rejection)) {
        return callOriginalLuaFunction(state);
    }
    const QByteArray encoded = rejection.toUtf8();
    return luaL_error(state, "%s", encoded.constData());
}

int guardedOsRemove(lua_State* state) {
    QString rejection;
    if (!validateLuaPathArgument(state, 1, "os.remove", &rejection))
        return pushFileRejection(state, rejection, true);
    return callOriginalLuaFunction(state);
}

int guardedOsRename(lua_State* state) {
    QString rejection;
    if (!validateLuaPathArgument(state, 1, "os.rename", &rejection)
            || !validateLuaPathArgument(state, 2, "os.rename", &rejection))
        return pushFileRejection(state, rejection, true);
    return callOriginalLuaFunction(state);
}

bool validateSearchPathArguments(lua_State* state, QString* rejection) {
    size_t nameLength = 0;
    size_t pathLength = 0;
    const char* nameBytes = luaL_checklstring(state, 1, &nameLength);
    const char* pathBytes = luaL_checklstring(state, 2, &pathLength);
    QString name = QString::fromUtf8(nameBytes, static_cast<int>(nameLength));
    const QString path = QString::fromUtf8(pathBytes, static_cast<int>(pathLength));
    const QString separator = QString::fromUtf8(luaL_optstring(state, 3, "."));
    const QString replacement = QString::fromUtf8(luaL_optstring(state, 4, "\\"));
    if (!separator.isEmpty()) name.replace(separator, replacement);

    const QStringList templates = path.split(QLatin1Char(';'),
                                             QString::KeepEmptyParts);
    for (const QString& pathTemplate : templates) {
        if (pathTemplate.isEmpty()) continue;
        QString candidate = pathTemplate;
        candidate.replace(QLatin1Char('?'), name);
        QString reason;
        if (!validateLocalRegularFilePath(candidate.toUtf8(), &reason)) {
            *rejection = localFileRejection("package.searchpath", reason);
            return false;
        }
    }
    return true;
}

int guardedPackageSearchPath(lua_State* state) {
    QString rejection;
    if (!validateSearchPathArguments(state, &rejection))
        return pushFileRejection(state, rejection);
    return callOriginalLuaFunction(state);
}

int guardedLuaFileSearcher(lua_State* state) {
    luaL_checkstring(state, 1);
    lua_pushvalue(state, lua_upvalueindex(1));
    lua_pushvalue(state, 1);
    lua_getglobal(state, "package");
    lua_getfield(state, -1, "path");
    lua_remove(state, -2);
    lua_call(state, 2, 2);
    if (lua_isnil(state, 2)) {
        lua_pushvalue(state, 3);
        return 1;
    }

    lua_pushvalue(state, lua_upvalueindex(2));
    lua_pushvalue(state, 2);
    lua_call(state, 1, 2);
    if (lua_isnil(state, 4)) {
        const char* moduleName = lua_tostring(state, 1);
        const char* fileName = lua_tostring(state, 2);
        const char* loadError = lua_tostring(state, 5);
        return luaL_error(state, "error loading module '%s' from file '%s':\n\t%s",
                          moduleName ? moduleName : "?",
                          fileName ? fileName : "?",
                          loadError ? loadError : "unknown load error");
    }
    lua_pushvalue(state, 4);
    lua_pushvalue(state, 2);
    return 2;
}

void pushJsonValue(lua_State* state, const QJsonValue& value) {
    if (value.isNull() || value.isUndefined()) {
        lua_pushnil(state);
    } else if (value.isBool()) {
        lua_pushboolean(state, value.toBool());
    } else if (value.isDouble()) {
        lua_pushnumber(state, value.toDouble());
    } else if (value.isString()) {
        const QByteArray text = value.toString().toUtf8();
        lua_pushlstring(state, text.constData(), static_cast<size_t>(text.size()));
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        lua_createtable(state, array.size(), 0);
        for (int index = 0; index < array.size(); ++index) {
            pushJsonValue(state, array.at(index));
            lua_rawseti(state, -2, index + 1);
        }
    } else {
        const QJsonObject object = value.toObject();
        lua_createtable(state, 0, object.size());
        for (auto iterator = object.constBegin(); iterator != object.constEnd(); ++iterator) {
            pushJsonValue(state, iterator.value());
            lua_setfield(state, -2, iterator.key().toUtf8().constData());
        }
    }
}

GrayEngine::CommandClass commandClassFromName(lua_State* state, const QString& name) {
    if (name == QStringLiteral("general")) return GrayEngine::CommandClass::General;
    if (name == QStringLiteral("movement")) return GrayEngine::CommandClass::Movement;
    if (name == QStringLiteral("combat")) return GrayEngine::CommandClass::Combat;
    if (name == QStringLiteral("hands")) return GrayEngine::CommandClass::Hands;
    if (name == QStringLiteral("inventory")) return GrayEngine::CommandClass::Inventory;
    if (name == QStringLiteral("spell_preparation")
            || name == QStringLiteral("spell-preparation"))
        return GrayEngine::CommandClass::SpellPreparation;
    luaL_error(state, "command class must be general, movement, combat, hands, inventory, or spell_preparation");
    return GrayEngine::CommandClass::General;
}

GrayEngine::CommandResource commandResourceFromName(lua_State* state, const QString& name) {
    if (name == QStringLiteral("movement")) return GrayEngine::CommandResource::Movement;
    if (name == QStringLiteral("combat")) return GrayEngine::CommandResource::Combat;
    if (name == QStringLiteral("hands")) return GrayEngine::CommandResource::Hands;
    if (name == QStringLiteral("inventory")) return GrayEngine::CommandResource::Inventory;
    if (name == QStringLiteral("spell_preparation")
            || name == QStringLiteral("spell-preparation"))
        return GrayEngine::CommandResource::SpellPreparation;
    luaL_error(state, "lease resource must be movement, combat, hands, inventory, or spell_preparation");
    return GrayEngine::CommandResource::None;
}

GrayEngine::CommandPriority commandPriorityFromName(lua_State* state, const QString& name) {
    if (name == QStringLiteral("background")) return GrayEngine::CommandPriority::Background;
    if (name == QStringLiteral("normal")) return GrayEngine::CommandPriority::Normal;
    if (name == QStringLiteral("foreground")) return GrayEngine::CommandPriority::Foreground;
    if (name == QStringLiteral("urgent")) return GrayEngine::CommandPriority::Urgent;
    luaL_error(state, "command priority must be background, normal, foreground, or urgent");
    return GrayEngine::CommandPriority::Normal;
}

GrayEngine::CommandCompletionPolicy commandCompletionFromName(lua_State* state,
                                                               const QString& name) {
    if (name == QStringLiteral("immediate"))
        return GrayEngine::CommandCompletionPolicy::Immediate;
    if (name == QStringLiteral("prompt"))
        return GrayEngine::CommandCompletionPolicy::Prompt;
    luaL_error(state, "dr.send completion must be immediate or prompt; use dr.command for a response transaction");
    return GrayEngine::CommandCompletionPolicy::Immediate;
}

qint64 optionInteger(lua_State* state, int tableIndex, const char* field,
                     qint64 defaultValue) {
    if (lua_isnoneornil(state, tableIndex)) return defaultValue;
    luaL_checktype(state, tableIndex, LUA_TTABLE);
    lua_getfield(state, tableIndex, field);
    const qint64 value = lua_isnil(state, -1)
        ? defaultValue : static_cast<qint64>(luaL_checkinteger(state, -1));
    lua_pop(state, 1);
    return value;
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
        if (!known) luaL_error(state, "%s unsupported option: %s", endpoint, key.constData());
        lua_pop(state, 1);
    }
}

bool strictBooleanField(lua_State* state, int tableIndex, const char* field,
                        bool fallback, const char* endpoint) {
    tableIndex = lua_absindex(state, tableIndex);
    lua_getfield(state, tableIndex, field);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        return fallback;
    }
    if (lua_type(state, -1) != LUA_TBOOLEAN) {
        luaL_error(state, "%s option %s must be boolean", endpoint, field);
    }
    const bool value = lua_toboolean(state, -1) != 0;
    lua_pop(state, 1);
    return value;
}

GrayEngine::NativeRegexOptions watchRegexOptions(
        lua_State* state, int tableIndex,
        GrayEngine::NativeRegexOptions fallback, const char* endpoint,
        bool allowPatternField = false) {
    tableIndex = lua_absindex(state, tableIndex);
    if (allowPatternField) {
        requireOnlyFields(state, tableIndex,
                          {"pattern", "case_insensitive", "dot_all",
                           "multiline", "extended"}, endpoint);
    } else {
        requireOnlyFields(state, tableIndex,
                          {"case_insensitive", "dot_all", "multiline", "extended"},
                          endpoint);
    }
    fallback.caseInsensitive = strictBooleanField(
        state, tableIndex, "case_insensitive", fallback.caseInsensitive, endpoint);
    fallback.dotAll = strictBooleanField(
        state, tableIndex, "dot_all", fallback.dotAll, endpoint);
    fallback.multiline = strictBooleanField(
        state, tableIndex, "multiline", fallback.multiline, endpoint);
    fallback.extended = strictBooleanField(
        state, tableIndex, "extended", fallback.extended, endpoint);
    return fallback;
}

GrayEngine::ResponsePattern watchPattern(
        lua_State* state, int index,
        const GrayEngine::NativeRegexOptions& fallback) {
    index = lua_absindex(state, index);
    GrayEngine::ResponsePattern result;
    if (lua_type(state, index) == LUA_TSTRING) {
        size_t length = 0;
        const char* value = lua_tolstring(state, index, &length);
        if (length == 0) luaL_error(state, "dr.watch pattern must not be empty");
        if (length > GrayEngine::LuaEngine::MaximumNativeStringPatternBytes) {
            luaL_error(state, "dr.watch pattern must contain at most %d UTF-8 bytes",
                       GrayEngine::LuaEngine::MaximumNativeStringPatternBytes);
        }
        result.pattern = QString::fromUtf8(value, static_cast<int>(length));
        result.options = fallback;
        return result;
    }
    luaL_checktype(state, index, LUA_TTABLE);
    result.options = watchRegexOptions(
        state, index, fallback, "dr.watch pattern", true);
    lua_getfield(state, index, "pattern");
    if (lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "dr.watch pattern table requires a string pattern");
    }
    size_t length = 0;
    const char* value = lua_tolstring(state, -1, &length);
    if (length == 0) luaL_error(state, "dr.watch pattern must not be empty");
    if (length > GrayEngine::LuaEngine::MaximumNativeStringPatternBytes) {
        luaL_error(state, "dr.watch pattern must contain at most %d UTF-8 bytes",
                   GrayEngine::LuaEngine::MaximumNativeStringPatternBytes);
    }
    result.pattern = QString::fromUtf8(value, static_cast<int>(length));
    lua_pop(state, 1);
    return result;
}

QList<GrayEngine::ResponsePattern> watchPatterns(
        lua_State* state, int index,
        const GrayEngine::NativeRegexOptions& fallback) {
    index = lua_absindex(state, index);
    if (lua_type(state, index) == LUA_TSTRING) {
        return {watchPattern(state, index, fallback)};
    }
    luaL_checktype(state, index, LUA_TTABLE);

    lua_getfield(state, index, "pattern");
    const bool singleSpec = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (singleSpec) return {watchPattern(state, index, fallback)};

    const int count = static_cast<int>(lua_rawlen(state, index));
    if (count < 1 || count > 64) {
        luaL_error(state, "dr.watch patterns must contain 1 through 64 entries");
    }
    QList<GrayEngine::ResponsePattern> patterns;
    for (int patternIndex = 1; patternIndex <= count; ++patternIndex) {
        lua_rawgeti(state, index, patternIndex);
        patterns.append(watchPattern(state, -1, fallback));
        lua_pop(state, 1);
    }
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        if (!lua_isinteger(state, -2)) {
            luaL_error(state, "dr.watch patterns must be a dense array");
        }
        const lua_Integer key = lua_tointeger(state, -2);
        if (key < 1 || key > count) {
            luaL_error(state, "dr.watch patterns must be a dense array");
        }
        lua_pop(state, 1);
    }
    return patterns;
}

QString watchName(lua_State* state, int index) {
    size_t length = 0;
    const char* value = luaL_checklstring(state, index, &length);
    if (length == 0 || length > 128) {
        luaL_error(state, "dr.watch name must contain 1 through 128 UTF-8 bytes");
    }
    return QString::fromUtf8(value, static_cast<int>(length));
}

qint64 workflowTtl(lua_State* state, int tableIndex, const char* field,
                   qint64 defaultValue) {
    const qint64 value = optionInteger(state, tableIndex, field, defaultValue);
    if (value < 1 || value > GrayEngine::WorkflowLeaseRegistry::maximumTtlMs())
        luaL_error(state, "%s must be between 1 and 3600000", field);
    return value;
}

void setLuaString(lua_State* state, const char* field, const QString& value) {
    const QByteArray text = value.toUtf8();
    lua_pushlstring(state, text.constData(), static_cast<size_t>(text.size()));
    lua_setfield(state, -2, field);
}

void setLuaInteger(lua_State* state, const char* field, qint64 value) {
    lua_pushinteger(state, static_cast<lua_Integer>(value));
    lua_setfield(state, -2, field);
}

void pushWorkflowOwner(lua_State* state,
                       const GrayEngine::WorkflowOwnerIdentity& owner) {
    lua_newtable(state);
    setLuaString(state, "character_id", owner.characterId);
    setLuaInteger(state, "session_generation", owner.sessionGeneration);
    setLuaInteger(state, "script_id", owner.scriptId);
    setLuaString(state, "script_name", owner.scriptName);
    setLuaString(state, "key", owner.key());
}

QString workflowLeaseReason(GrayEngine::WorkflowLeaseReason reason) {
    using GrayEngine::WorkflowLeaseReason;
    switch (reason) {
    case WorkflowLeaseReason::Acquired: return QStringLiteral("acquired");
    case WorkflowLeaseReason::Renewed: return QStringLiteral("renewed");
    case WorkflowLeaseReason::Busy: return QStringLiteral("busy");
    case WorkflowLeaseReason::InvalidRequest: return QStringLiteral("invalid_request");
    case WorkflowLeaseReason::Capacity: return QStringLiteral("capacity");
    }
    return QStringLiteral("invalid_request");
}

QString workflowWaitReason(GrayEngine::WorkflowLeaseWaitReason reason) {
    using GrayEngine::WorkflowLeaseWaitReason;
    switch (reason) {
    case WorkflowLeaseWaitReason::Acquired: return QStringLiteral("acquired");
    case WorkflowLeaseWaitReason::TimedOut: return QStringLiteral("timeout");
    case WorkflowLeaseWaitReason::Cancelled: return QStringLiteral("cancelled");
    case WorkflowLeaseWaitReason::OwnerEnded: return QStringLiteral("owner_ended");
    }
    return QStringLiteral("cancelled");
}

QString workflowHandoffReason(GrayEngine::WorkflowHandoffReason reason) {
    using GrayEngine::WorkflowHandoffReason;
    switch (reason) {
    case WorkflowHandoffReason::Requested: return QStringLiteral("requested");
    case WorkflowHandoffReason::Acknowledged: return QStringLiteral("acknowledged");
    case WorkflowHandoffReason::InvalidRequest: return QStringLiteral("invalid_request");
    case WorkflowHandoffReason::WrongOwner: return QStringLiteral("wrong_owner");
    case WorkflowHandoffReason::StaleLease: return QStringLiteral("stale_lease");
    case WorkflowHandoffReason::AlreadyPending: return QStringLiteral("already_pending");
    case WorkflowHandoffReason::Capacity: return QStringLiteral("capacity");
    case WorkflowHandoffReason::NotFound: return QStringLiteral("not_found");
    case WorkflowHandoffReason::RequestExpired: return QStringLiteral("request_expired");
    case WorkflowHandoffReason::LeaseEnded: return QStringLiteral("lease_ended");
    case WorkflowHandoffReason::SourceEnded: return QStringLiteral("source_ended");
    case WorkflowHandoffReason::TargetEnded: return QStringLiteral("target_ended");
    case WorkflowHandoffReason::Cancelled: return QStringLiteral("cancelled");
    }
    return QStringLiteral("invalid_request");
}

QString workflowMessageReason(GrayEngine::WorkflowMessageReason reason) {
    using GrayEngine::WorkflowMessageReason;
    switch (reason) {
    case WorkflowMessageReason::Sent: return QStringLiteral("sent");
    case WorkflowMessageReason::InvalidRequest:
        return QStringLiteral("invalid_request");
    case WorkflowMessageReason::Capacity: return QStringLiteral("capacity");
    }
    return QStringLiteral("invalid_request");
}

void pushWorkflowLeaseResult(
        lua_State* state,
        const GrayEngine::WorkflowLeaseAcquireResult& result) {
    lua_newtable(state);
    setLuaString(state, "reason", workflowLeaseReason(result.reason));
    lua_pushboolean(state, result.acquired);
    lua_setfield(state, -2, "acquired");
    setLuaString(state, "resource", result.resource);
    setLuaInteger(state, "fencing_token", result.fencingToken);
    setLuaInteger(state, "expires_at_ms", result.expiresAtMs);
    pushWorkflowOwner(state, result.owner);
    lua_setfield(state, -2, "owner");
    pushWorkflowOwner(state, result.blockingOwner);
    lua_setfield(state, -2, "blocking_owner");
    setLuaInteger(state, "blocking_expires_at_ms", result.expiresAtMs);
}

void pushWorkflowWaitResult(
        lua_State* state, const GrayEngine::WorkflowLeaseWaitResult& result) {
    lua_newtable(state);
    setLuaString(state, "reason", workflowWaitReason(result.reason));
    setLuaInteger(state, "wait_id", result.waitId);
    setLuaString(state, "resource", result.resource);
    setLuaInteger(state, "fencing_token", result.fencingToken);
    setLuaInteger(state, "expires_at_ms", result.expiresAtMs);
    pushWorkflowOwner(state, result.owner);
    lua_setfield(state, -2, "owner");
    pushWorkflowOwner(state, result.blockingOwner);
    lua_setfield(state, -2, "blocking_owner");
    setLuaInteger(state, "blocking_expires_at_ms", result.blockingExpiresAtMs);
}

void pushWorkflowHandoffResult(
        lua_State* state, const GrayEngine::WorkflowHandoffResult& result) {
    lua_newtable(state);
    setLuaString(state, "reason", workflowHandoffReason(result.reason));
    setLuaInteger(state, "handoff_id", result.handoffId);
    setLuaString(state, "resource", result.resource);
    setLuaInteger(state, "source_fencing_token", result.sourceFencingToken);
    setLuaInteger(state, "fencing_token", result.fencingToken);
    setLuaInteger(state, "request_expires_at_ms", result.requestExpiresAtMs);
    setLuaInteger(state, "lease_expires_at_ms", result.leaseExpiresAtMs);
    pushWorkflowOwner(state, result.sourceOwner);
    lua_setfield(state, -2, "source_owner");
    pushWorkflowOwner(state, result.targetOwner);
    lua_setfield(state, -2, "target_owner");
}

void pushWorkflowHandoff(lua_State* state,
                         const GrayEngine::WorkflowHandoff& handoff) {
    GrayEngine::WorkflowHandoffResult result;
    result.handoffId = handoff.handoffId;
    result.reason = GrayEngine::WorkflowHandoffReason::Requested;
    result.resource = handoff.resource;
    result.sourceFencingToken = handoff.sourceFencingToken;
    result.sourceOwner = handoff.sourceOwner;
    result.targetOwner = handoff.targetOwner;
    result.requestExpiresAtMs = handoff.requestExpiresAtMs;
    pushWorkflowHandoffResult(state, result);
}

void pushWorkflowMessage(lua_State* state,
                         const GrayEngine::WorkflowMessage& message) {
    lua_newtable(state);
    setLuaString(state, "reason", QStringLiteral("message"));
    setLuaInteger(state, "message_id", message.messageId);
    setLuaString(state, "text", message.text);
    setLuaInteger(state, "sent_at_ms", message.sentAtMs);
    setLuaInteger(state, "expires_at_ms", message.expiresAtMs);
    pushWorkflowOwner(state, message.sourceOwner);
    lua_setfield(state, -2, "source_owner");
    pushWorkflowOwner(state, message.targetOwner);
    lua_setfield(state, -2, "target_owner");
}

void pushWorkflowMessageSendResult(
        lua_State* state,
        const GrayEngine::WorkflowMessageSendResult& result) {
    lua_newtable(state);
    setLuaString(state, "reason", workflowMessageReason(result.reason));
    lua_pushboolean(state,
                    result.reason == GrayEngine::WorkflowMessageReason::Sent);
    lua_setfield(state, -2, "sent");
    setLuaInteger(state, "message_id", result.messageId);
    setLuaString(state, "text", result.text);
    setLuaInteger(state, "sent_at_ms", result.sentAtMs);
    setLuaInteger(state, "expires_at_ms", result.expiresAtMs);
    pushWorkflowOwner(state, result.sourceOwner);
    lua_setfield(state, -2, "source_owner");
    pushWorkflowOwner(state, result.targetOwner);
    lua_setfield(state, -2, "target_owner");
}

void pushWorkflowStatus(lua_State* state, const QString& reason,
                        const char* booleanField = nullptr,
                        bool booleanValue = false) {
    lua_newtable(state);
    setLuaString(state, "reason", reason);
    if (booleanField != nullptr) {
        lua_pushboolean(state, booleanValue);
        lua_setfield(state, -2, booleanField);
    }
}

void pushCooperativeTaskRecord(
        lua_State* state, const GrayEngine::CooperativeTaskRecord& record) {
    lua_newtable(state);
    setLuaInteger(state, "task_id", record.id);
    setLuaString(state, "owner", record.owner);
    setLuaString(state, "name", record.name);
    setLuaString(state, "after_interrupt",
                 GrayEngine::cooperativeTaskPolicyName(record.policy));
    setLuaString(state, "state",
                 GrayEngine::cooperativeTaskStateName(record.state));
    setLuaInteger(state, "started_at_ms", record.startedAtMs);
    setLuaInteger(state, "updated_at_ms", record.updatedAtMs);
    setLuaInteger(state, "finished_at_ms", record.finishedAtMs);
    setLuaInteger(state, "interrupt_requested_at_ms",
                  record.interruptRequestedAtMs);
    setLuaString(state, "interrupt_reason", record.interruptReason);
    setLuaString(state, "last_checkpoint", record.lastCheckpoint);
    setLuaString(state, "error", record.error);
}

void pushCooperativeCheckpointResult(
        lua_State* state,
        const GrayEngine::CooperativeCheckpointResult& result) {
    lua_newtable(state);
    lua_pushboolean(state, result.accepted);
    lua_setfield(state, -2, "accepted");
    setLuaString(state, "reason",
                 GrayEngine::cooperativeCheckpointReasonName(result.reason));
    setLuaInteger(state, "task_id", result.taskId);
    setLuaString(state, "after_interrupt",
                 GrayEngine::cooperativeTaskPolicyName(result.policy));
    setLuaString(state, "state",
                 GrayEngine::cooperativeTaskStateName(result.state));
    setLuaString(state, "checkpoint", result.checkpoint);
    setLuaString(state, "interrupt_reason", result.interruptReason);
}

void pushSkillRecord(lua_State* state, const GrayEngine::SkillRecord& record) {
    lua_createtable(state, 0, 9);
    setLuaString(state, "name", record.name);
    setLuaInteger(state, "rank", record.rank);
    setLuaInteger(state, "percent", record.percent);
    setLuaInteger(state, "mindstate", record.mindstate);
    setLuaString(state, "mindstate_name",
                 GrayEngine::SkillStateParser::mindstateName(record.mindstate));
    lua_pushboolean(state, GrayEngine::isCappedSkillRank(record.rank));
    lua_setfield(state, -2, "capped");
    setLuaInteger(state, "modifier", record.modifier);
    lua_pushboolean(state, record.modifierKnown);
    lua_setfield(state, -2, "modifier_known");
    setLuaInteger(state, "modified_rank", record.rank + record.modifier);
}

} // namespace

namespace GrayEngine {

LuaEngine::LuaEngine(CommandRouter* router, SessionState* state, QObject* parent)
    : LuaEngine(router, state, nullptr, parent) {}

LuaEngine::LuaEngine(CommandRouter* router, SessionState* state,
                     ResponseJournal* responseJournal, QObject* parent)
    : QObject(parent), responseJournal_(responseJournal ? responseJournal : &ownedResponseJournal_),
      router_(router), sessionState_(state) {
    configurationModule_.reset(new LuaConfigurationModule);
    gameDataModule_.reset(new LuaGameDataModule);
    profitModule_.reset(new LuaProfitModule);
    travelModule_.reset(new LuaTravelModule);
    luaMemoryBudget_.maximumBytes = static_cast<size_t>(MaximumLuaMemoryBytes);
    lua_ = lua_newstate(&LuaEngine::allocateLuaMemory, &luaMemoryBudget_);
    if (lua_ == nullptr) qFatal("Unable to create bounded Lua state");
    luaL_openlibs(lua_);
    installCapabilityPolicy();
    executionGuard_.bind(lua_);
    executionGuard_.protectHook(lua_);
    responseTimer_ = new QTimer(this);
    responseTimer_->setSingleShot(true);
    connect(responseTimer_, &QTimer::timeout, this, [this]() {
        evaluateResponseTransaction(QDateTime::currentMSecsSinceEpoch());
    });
    lifecycleTimer_ = new QTimer(this);
    lifecycleTimer_->setSingleShot(true);
    connect(lifecycleTimer_, &QTimer::timeout, this, [this]() {
        if (finishingAfterCommand_) completeLifecycle();
    });
    waitTimer_ = new QTimer(this);
    waitTimer_->setSingleShot(true);
    connect(waitTimer_, &QTimer::timeout, this, [this]() {
        if (coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD)
            return;
        if (waitingForTimer_) {
            waitingForTimer_ = false;
            resume(nullptr);
            return;
        }
        if (waitingForRoundtime_) {
            // A fresh roundtime may have started while we waited;
            // keep sleeping until the CURRENT expiry passes.
            const int remaining = sessionState_->roundtimeWithSafety();
            if (remaining > 0) {
                waitTimer_->start(remaining);
                return;
            }
            waitingForRoundtime_ = false;
            {
                const qint64 localNowMs = QDateTime::currentMSecsSinceEpoch();
                ClockDebug::log("resume", QStringLiteral(
                    "rt-end=%1 est=%2 offset=%3ms")
                    .arg(sessionState_->roundtimeEndpointSeconds())
                    .arg(ClockDebug::serverStamp(
                        localNowMs + sessionState_->serverTimeOffsetMs()))
                    .arg(sessionState_->serverTimeOffsetMs()));
            }
            resume(nullptr);
            return;
        }
        if (waitingForCastRoundtime_) {
            const int remaining = sessionState_->castRoundtime();
            if (remaining > 0) {
                waitTimer_->start(remaining + 250);
                return;
            }
            waitingForCastRoundtime_ = false;
            resume(nullptr);
            return;
        }
        if (waitingForInput_) {
            waitingForInput_ = false;
            inputClaimPattern_.clear();
            lua_pushnil(coroutine_);
            lua_pushliteral(coroutine_, "timeout");
            resume(nullptr, 2);
            return;
        }
        if (!waitingForWorkflowHandoff_ && workflowHandoffResultId_ == 0
                && !waitingForWorkflowMessage_)
            return;
        waitingForWorkflowHandoff_ = false;
        workflowHandoffResultId_ = 0;
        waitingForWorkflowMessage_ = false;
        pushWorkflowStatus(coroutine_, QStringLiteral("timeout"));
        resume(nullptr, 1);
    });
    installApi();
}

LuaEngine::~LuaEngine() {
    if (lua_ != nullptr) {
        // Destruction is the hard-stop boundary. Ordinary stop() remains
        // cooperative so hooks may wait for roundtime/prompt/text, but a
        // QObject being destroyed cannot keep those asynchronous waits alive.
        cancelCommandResponseTransaction();
        clearTimedWaitState();
        if (coroutine_ != nullptr) destroyCoroutine();
        if (currentStopHookReference_ != LUA_NOREF)
            luaL_unref(lua_, LUA_REGISTRYINDEX, currentStopHookReference_);
        currentStopHookReference_ = LUA_NOREF;
        clearStopHooks();
        lua_close(lua_);
    }
}

void LuaEngine::setScriptVarsDirectory(QString directory,
                                       QString characterId) {
    scriptVarsDirectory_ = directory;
    scriptVars_.reset(new ScriptVarsStore(std::move(directory)));
    scriptVarsCharacter_ = std::move(characterId);
    if (characterNameObserver_) characterNameObserver_(scriptVarsCharacter_);
}

void LuaEngine::setCharacterNameObserver(
        std::function<void(QString)> observer) {
    characterNameObserver_ = std::move(observer);
    if (characterNameObserver_ && !scriptVarsCharacter_.isEmpty())
        characterNameObserver_(scriptVarsCharacter_);
}

void LuaEngine::setRemoteScriptStarter(
        std::function<QString(QString, QString, QStringList, QString,
                              QString*)> starter) {
    remoteScriptStarter_ = std::move(starter);
}

void LuaEngine::setProfitLedgerDirectory(QString directory) {
    profitLedgerDirectory_ = directory;
    profitModule_->setDirectory(std::move(directory));
}

void LuaEngine::setGearProvider(
        std::function<GearConfigurationParseResult()> provider) {
    gearProvider_ = std::move(provider);
}

void LuaEngine::setMasterTrainProvider(
        std::function<MasterTrainConfigurationParseResult()> provider) {
    masterTrainProvider_ = std::move(provider);
}

void LuaEngine::beginMasterTrainRuntime() {
    pendingMasterTrainControl_.clear();
    masterTrainStatus_ = QStringLiteral("starting");
}

void LuaEngine::finishMasterTrainRuntime(bool success, const QString &error) {
    pendingMasterTrainControl_.clear();
    if (success) {
        masterTrainStatus_ = QStringLiteral("finished");
    } else if (error.isEmpty()) {
        masterTrainStatus_ = QStringLiteral("stopped");
    } else {
        masterTrainStatus_ = QStringLiteral("failed: %1").arg(error);
    }
}

void LuaEngine::requestMasterTrainControl(const QString &action) {
    pendingMasterTrainControl_ = action.trimmed().toLower();
}

QString LuaEngine::masterTrainStatusText() const {
    return masterTrainStatus_;
}

void LuaEngine::setLibraryDirectory(QString directory) {
    libraryDirectory_ = std::move(directory);
}

bool LuaEngine::loadLibraries(QString* error) {
    if (libraryDirectory_.isEmpty()) return true;
    QDir directory(libraryDirectory_);
    if (!directory.exists()) return true;

    // Publish the package-local scripts root before loading shared Lua
    // libraries. Large activities can then be loaded lazily with loadfile()
    // inside the current coroutine instead of being retained by every Lua
    // run. The guarded file APIs still enforce local regular-file paths.
    lua_getglobal(lua_, "dr");
    if (lua_istable(lua_, -1)) {
        lua_getfield(lua_, -1, "paths");
        if (!lua_istable(lua_, -1)) {
            lua_pop(lua_, 1);
            lua_newtable(lua_);
        }
        const QDir scriptsDirectory(QDir::cleanPath(
            directory.absoluteFilePath(QStringLiteral(".."))));
        const QByteArray scriptsRoot = scriptsDirectory.absolutePath().toUtf8();
        lua_pushlstring(lua_, scriptsRoot.constData(),
                        static_cast<size_t>(scriptsRoot.size()));
        lua_setfield(lua_, -2, "scripts");

        // Warlock-style runtime discovery: filenames are data, not compiled
        // engine registrations. The Lua activity layer remains responsible
        // for aliases and execution behavior.
        const QStringList discoveredFiles = QDir(scriptsDirectory.filePath(
                QStringLiteral("activities"))).entryList(
                QStringList() << QStringLiteral("*.lua"),
                QDir::Files | QDir::Readable, QDir::Name);
        QStringList activityFiles;
        for (const QString &file : discoveredFiles) {
            const QString name = QFileInfo(file).completeBaseName();
            // Top-level support modules use a data/f2p suffix. Keeping the
            // convention out of the activity registry prevents loadable data
            // chunks from appearing as runnable Master Train activities.
            if (name.endsWith(QStringLiteral("-data"))
                    || name.endsWith(QStringLiteral("-f2p")))
                continue;
            activityFiles.append(file);
        }
        lua_createtable(lua_, activityFiles.size(), 0);
        for (int index = 0; index < activityFiles.size(); ++index) {
            const QByteArray name = activityFiles.at(index).toUtf8();
            lua_pushlstring(lua_, name.constData(),
                            static_cast<size_t>(name.size()));
            lua_rawseti(lua_, -2, index + 1);
        }
        lua_setfield(lua_, -2, "activity_files");
        lua_setfield(lua_, -2, "paths");
    }
    lua_pop(lua_, 1);

    const QStringList files = directory.entryList(
        QStringList() << QStringLiteral("*.lua"), QDir::Files, QDir::Name);
    for (const QString& name : files) {
        QFile file(directory.filePath(name));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            setError(error, QStringLiteral("library %1: %2")
                                .arg(name, file.errorString()));
            return false;
        }
        const QByteArray source = file.readAll();
        const QByteArray chunk = name.toUtf8();
        if (luaL_loadbuffer(lua_, source.constData(),
                            static_cast<size_t>(source.size()),
                            chunk.constData()) != LUA_OK ||
            lua_pcall(lua_, 0, 0, 0) != LUA_OK) {
            setError(error, QStringLiteral("library %1: %2")
                                .arg(name,
                                     QString::fromUtf8(
                                         lua_tostring(lua_, -1))));
            lua_settop(lua_, 0);
            return false;
        }
    }
    return true;
}

void LuaEngine::clearStopHooks() {
    for (int reference : stopHookReferences_) {
        luaL_unref(lua_, LUA_REGISTRYINDEX, reference);
    }
    stopHookReferences_.clear();
}

void LuaEngine::destroyCoroutine() {
    if (coroutine_ == nullptr) return;
    executionGuard_.clear(coroutine_);
    lua_settop(coroutine_, 0);
    if (coroutineReference_ != LUA_NOREF)
        luaL_unref(lua_, LUA_REGISTRYINDEX, coroutineReference_);
    coroutineReference_ = LUA_NOREF;
    coroutine_ = nullptr;
}

void LuaEngine::startStopHooks(bool explicitStop, bool success, QString error) {
    lifecycleExplicitStop_ = explicitStop;
    lifecycleSuccess_ = success;
    lifecycleError_ = std::move(error);
    if (runningStopHooks_) return;
    if (stopHookReferences_.isEmpty()) {
        finishLifecycle();
        return;
    }
    runningStopHooks_ = true;
    startNextStopHook();
}

void LuaEngine::startNextStopHook() {
    if (!runningStopHooks_) return;
    if (stopHookReferences_.isEmpty()) {
        runningStopHooks_ = false;
        finishLifecycle();
        return;
    }

    currentStopHookReference_ = stopHookReferences_.takeFirst();
    coroutine_ = lua_newthread(lua_);
    coroutineReference_ = luaL_ref(lua_, LUA_REGISTRYINDEX);
    lua_rawgeti(coroutine_, LUA_REGISTRYINDEX, currentStopHookReference_);
    resume(nullptr);
}

bool LuaEngine::finalCommandBoundarySeen() const {
    if (pendingCommandDispatches_ > 0) return false;
    if (lastCommandBoundaryClosed_) return true;
    const QList<ResponseEvent> events =
        responseJournal_->eventsAfter(lastCommandJournalSequence_);
    for (const ResponseEvent& event : events) {
        if (event.kind == ResponseEventKind::Prompt) return true;
    }
    return false;
}

void LuaEngine::finishLifecycle() {
    if (!lifecycleExplicitStop_ && lifecycleSuccess_ && commandIssuedThisRun_
            && !finalCommandBoundarySeen()) {
        // The final command's response has not closed yet: announce after
        // its prompt, but never later than the cap.
        finishingAfterCommand_ = true;
        lifecycleTimer_->start(kLifecycleBoundaryCapMs);
        return;
    }
    completeLifecycle();
}

void LuaEngine::completeLifecycle() {
    const bool explicitStop = lifecycleExplicitStop_;
    const bool success = lifecycleSuccess_;
    const QString error = lifecycleError_;
    lifecycleExplicitStop_ = false;
    lifecycleSuccess_ = false;
    lifecycleError_.clear();
    commandIssuedThisRun_ = false;
    pendingCommandDispatches_ = 0;
    finishingAfterCommand_ = false;
    lastCommandJournalSequence_ = 0;
    lastCommandBoundaryClosed_ = false;
    if (lifecycleTimer_) lifecycleTimer_->stop();
    if (explicitStop)
        emit scriptStopped();
    else
        emit scriptFinished(success, error);
}

bool LuaEngine::run(QString source, QString* error, QStringList arguments) {
    if (isRunning()) {
        setError(error, "script is already waiting for an event");
        return false;
    }

    commandIssuedThisRun_ = false;
    pendingCommandDispatches_ = 0;
    finishingAfterCommand_ = false;
    lastCommandJournalSequence_ = 0;
    lastCommandBoundaryClosed_ = false;
    if (lifecycleTimer_) lifecycleTimer_->stop();
    protectedFromKillAll_ = false;
    responseWatches_.clear();
    clearStopHooks();
    executionGuard_.resetStrikes();
    if (!loadLibraries(error)) {
        return false;
    }
    // Invocation arguments as the plain global `script_args` (array of
    // strings), always present so scripts can rely on it.
    lua_createtable(lua_, arguments.size(), 0);
    for (int index = 0; index < arguments.size(); ++index) {
        const QByteArray value = arguments.at(index).toUtf8();
        lua_pushlstring(lua_, value.constData(),
                        static_cast<size_t>(value.size()));
        lua_rawseti(lua_, -2, index + 1);
    }
    lua_setglobal(lua_, "script_args");

    coroutine_ = lua_newthread(lua_);
    coroutineReference_ = luaL_ref(lua_, LUA_REGISTRYINDEX);
    const QByteArray utf8 = source.toUtf8();
    if (luaL_loadbuffer(coroutine_, utf8.constData(), utf8.size(), "engine-script") != LUA_OK) {
        setError(error, QString::fromUtf8(lua_tostring(coroutine_, -1)));
        lua_settop(coroutine_, 0);
        luaL_unref(lua_, LUA_REGISTRYINDEX, coroutineReference_);
        coroutineReference_ = -2;
        coroutine_ = nullptr;
        return false;
    }

    return resume(error);
}

bool LuaEngine::runFile(QString path, QString* error, QStringList arguments) {
    // Lich's rule (user, 2026-08-29): a settings change takes effect the
    // next time the script starts. Refresh here, before the script's first
    // line, so a save from a standalone Configuration Studio process is
    // seen without relaunching the frontend — and never mid-run, so a
    // running script keeps the values it began with.
    if (configurationModule_) configurationModule_->refreshIfStale();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QString("unable to open script: ") + file.errorString());
        return false;
    }

    return run(QString::fromUtf8(file.readAll()), error, std::move(arguments));
}

bool LuaEngine::isRunning() const {
    return coroutine_ != nullptr || finishingAfterCommand_;
}

int LuaEngine::maximumExecutionSliceMs() const {
    return executionGuard_.maximumSliceMs();
}

quint64 LuaEngine::luaMemoryBytes() const {
    return static_cast<quint64>(luaMemoryBudget_.currentBytes);
}

quint64 LuaEngine::peakLuaMemoryBytes() const {
    return static_cast<quint64>(luaMemoryBudget_.peakBytes);
}

void* LuaEngine::allocateLuaMemory(void* context, void* pointer,
                                  size_t oldSize, size_t newSize) {
    LuaMemoryBudget* budget = static_cast<LuaMemoryBudget*>(context);
    if (budget == nullptr) return nullptr;

    const size_t accountedOldSize = pointer == nullptr ? 0 : oldSize;
    const size_t retainedBytes = accountedOldSize <= budget->currentBytes
        ? budget->currentBytes - accountedOldSize : 0;
    if (newSize == 0) {
        std::free(pointer);
        budget->currentBytes = retainedBytes;
        return nullptr;
    }
    if (retainedBytes > budget->maximumBytes ||
        newSize > budget->maximumBytes - retainedBytes) {
        return nullptr;
    }

    void* resized = std::realloc(pointer, newSize);
    if (resized == nullptr) return nullptr;
    budget->currentBytes = retainedBytes + newSize;
    budget->peakBytes = qMax(budget->peakBytes, budget->currentBytes);
    return resized;
}

void LuaEngine::setCommandResponseOwner(CommandResponseOwner* owner) {
    if (commandResponseOwner_ == owner) return;
    cancelCommandResponseTransaction();
    commandResponseOwner_ = owner;
}

void LuaEngine::setCommandContext(QString owner, QString cancellationContext,
                                  CommandPriority priority) {
    commandOwner_ = owner.isEmpty() ? QStringLiteral("lua") : std::move(owner);
    commandCancellationContext_ = cancellationContext.isEmpty()
        ? QStringLiteral("lua-script") : std::move(cancellationContext);
    commandPriority_ = priority;
}

void LuaEngine::setCooperativeTaskOrchestrator(
        CooperativeTaskOrchestrator* tasks) {
    cooperativeTasks_ = tasks;
}

void LuaEngine::setConfigurationService(
        ConfigurationService* service, QString scopeId) {
    configurationService_ = service;
    configurationScopeId_ = scopeId;
    configurationModule_->setService(service, std::move(scopeId));
}

void LuaEngine::setTravelGraph(const TravelGraph* graph) {
    travelGraph_ = graph;
    travelModule_->setGraph(graph);
}

void LuaEngine::setTravelSession(TravelSession* session) {
    travelSession_ = session;
    travelModule_->setSession(session);
}

void LuaEngine::setTravelerFactsProvider(
        std::function<QHash<QString, QString>()> provider) {
    travelerFactsProvider_ = provider;
    travelModule_->setTravelerFactsProvider(std::move(provider));
}

void LuaEngine::setGameDataService(GameDataService* service) {
    gameDataService_ = service;
    gameDataModule_->setService(service);
}

void LuaEngine::copyRuntimeBindingsFrom(const LuaEngine& source) {
    setCommandResponseOwner(source.commandResponseOwner_);
    setConfigurationService(source.configurationService_,
                            source.configurationScopeId_);
    setCooperativeTaskOrchestrator(source.cooperativeTasks_);
    setGameDataService(source.gameDataService_);
    setTravelGraph(source.travelGraph_);
    setTravelSession(source.travelSession_);
    setTravelerFactsProvider(source.travelerFactsProvider_);
    setResourceLeaseManager(source.resourceLeases_);
    setWorkflowClient(source.workflowClient_);
    if (source.scriptVars_)
        setScriptVarsDirectory(source.scriptVarsDirectory_,
                               source.scriptVarsCharacter_);
    if (!source.profitLedgerDirectory_.isEmpty())
        setProfitLedgerDirectory(source.profitLedgerDirectory_);
    gearProvider_ = source.gearProvider_;
    masterTrainProvider_ = source.masterTrainProvider_;
    libraryDirectory_ = source.libraryDirectory_;
    scriptStarter_ = source.scriptStarter_;
    scriptStopper_ = source.scriptStopper_;
    scriptListProvider_ = source.scriptListProvider_;
    characterNameObserver_ = source.characterNameObserver_;
    remoteScriptStarter_ = source.remoteScriptStarter_;
}

void LuaEngine::setScriptHostCallbacks(
        std::function<qint64(QString, QStringList, QString*)> starter,
        std::function<int(QString)> stopper,
        std::function<QJsonArray()> listProvider) {
    scriptStarter_ = std::move(starter);
    scriptStopper_ = std::move(stopper);
    scriptListProvider_ = std::move(listProvider);
}

void LuaEngine::setResourceLeaseManager(ResourceLeaseManager* leases) {
    resourceLeases_ = leases;
}

void LuaEngine::setWorkflowClient(WorkflowClient* client) {
    if (workflowClient_ == client) return;
    if (workflowClient_ != nullptr)
        disconnect(workflowClient_, nullptr, this, nullptr);
    clearTimedWaitState();
    workflowClient_ = client;
    if (workflowClient_ == nullptr) return;
    connect(workflowClient_, &WorkflowClient::waitCompleted,
            this, &LuaEngine::notifyWorkflowWaitCompleted);
    connect(workflowClient_, &WorkflowClient::handoffRequested,
            this, &LuaEngine::notifyWorkflowHandoffRequested);
    connect(workflowClient_, &WorkflowClient::handoffCompleted,
            this, &LuaEngine::notifyWorkflowHandoffCompleted);
    connect(workflowClient_, &WorkflowClient::messageAvailable,
            this, &LuaEngine::notifyWorkflowMessageAvailable);
}

int LuaEngine::send(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    size_t length = 0;
    const char* text = luaL_checklstring(state, 1, &length);
    CommandIntent intent;
    intent.text = QString::fromUtf8(text, static_cast<int>(length));
    intent.source = CommandSource::Script;
    intent.owner = engine->commandOwner_;
    intent.cancellationContext = engine->commandCancellationContext_;
    intent.priority = engine->commandPriority_;
    if (!lua_isnoneornil(state, 2)) {
        luaL_checktype(state, 2, LUA_TTABLE);
        lua_getfield(state, 2, "class");
        if (!lua_isnil(state, -1))
            intent.commandClass = commandClassFromName(
                state, QString::fromUtf8(luaL_checkstring(state, -1)));
        lua_pop(state, 1);

        lua_getfield(state, 2, "priority");
        if (!lua_isnil(state, -1))
            intent.priority = commandPriorityFromName(
                state, QString::fromUtf8(luaL_checkstring(state, -1)));
        lua_pop(state, 1);

        lua_getfield(state, 2, "completion");
        if (!lua_isnil(state, -1))
            intent.completionPolicy = commandCompletionFromName(
                state, QString::fromUtf8(luaL_checkstring(state, -1)));
        lua_pop(state, 1);

        lua_getfield(state, 2, "lease_token");
        if (!lua_isnil(state, -1))
            intent.leaseToken = static_cast<qint64>(luaL_checkinteger(state, -1));
        lua_pop(state, 1);
    }
    ++engine->pendingCommandDispatches_;
    const qint64 commandId = engine->router_->submit(std::move(intent));
    if (commandId == 0) {
        --engine->pendingCommandDispatches_;
        return luaL_error(state, "%s",
                          engine->router_->lastRejection().toUtf8().constData());
    }
    engine->commandIssuedThisRun_ = true;
    engine->lastCommandJournalSequence_ = engine->responseJournal_->sequence();
    engine->lastCommandBoundaryClosed_ = false;
    lua_pushinteger(state, static_cast<lua_Integer>(commandId));
    return 1;
}

int LuaEngine::acquireLease(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->resourceLeases_ == nullptr)
        return luaL_error(state, "dr.acquire_lease requires an EngineSession lease owner");
    const CommandResource resource = commandResourceFromName(
        state, QString::fromUtf8(luaL_checkstring(state, 1)));
    const qint64 ttlMs = static_cast<qint64>(luaL_optinteger(state, 2, 15000));
    if (ttlMs < 1 || ttlMs > 3600000)
        return luaL_error(state, "lease ttl_ms must be between 1 and 3600000");
    const LeaseAcquireResult result = engine->resourceLeases_->acquire(
        resource, engine->commandOwner_, QDateTime::currentMSecsSinceEpoch(), ttlMs);
    lua_createtable(state, 0, 4);
    lua_pushboolean(state, result.acquired);
    lua_setfield(state, -2, "acquired");
    lua_pushinteger(state, static_cast<lua_Integer>(result.token));
    lua_setfield(state, -2, "token");
    const QByteArray blocker = result.blockingOwner.toUtf8();
    lua_pushlstring(state, blocker.constData(), static_cast<size_t>(blocker.size()));
    lua_setfield(state, -2, "blocking_owner");
    lua_pushinteger(state, static_cast<lua_Integer>(result.expiresAtMs));
    lua_setfield(state, -2, "expires_at_ms");
    return 1;
}

int LuaEngine::renewLease(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->resourceLeases_ == nullptr)
        return luaL_error(state, "dr.renew_lease requires an EngineSession lease owner");
    const qint64 token = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 ttlMs = static_cast<qint64>(luaL_optinteger(state, 2, 15000));
    if (ttlMs < 1 || ttlMs > 3600000)
        return luaL_error(state, "lease ttl_ms must be between 1 and 3600000");
    lua_pushboolean(state, engine->resourceLeases_->renew(
        token, engine->commandOwner_, QDateTime::currentMSecsSinceEpoch(), ttlMs));
    return 1;
}

int LuaEngine::releaseLease(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->resourceLeases_ == nullptr)
        return luaL_error(state, "dr.release_lease requires an EngineSession lease owner");
    const qint64 token = static_cast<qint64>(luaL_checkinteger(state, 1));
    lua_pushboolean(state, engine->resourceLeases_->release(token, engine->commandOwner_));
    return 1;
}

int LuaEngine::command(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->commandResponseOwner_ == nullptr) {
        return luaL_error(state, "dr.command requires an EngineSession response owner");
    }

    size_t length = 0;
    const char* text = luaL_checklstring(state, 1, &length);
    QList<ResponsePattern> patterns;
    if (!lua_isnoneornil(state, 2)) {
        if (lua_istable(state, 2)) {
            const int count = static_cast<int>(lua_rawlen(state, 2));
            if (count > 64) {
                return luaL_error(state,
                                  "dr.command pattern table must contain at most 64 strings");
            }
            for (int index = 1; index <= count; ++index) {
                lua_rawgeti(state, 2, index);
                size_t patternLength = 0;
                const char* value = luaL_checklstring(state, -1, &patternLength);
                ResponsePattern pattern;
                pattern.pattern = QString::fromUtf8(value, static_cast<int>(patternLength));
                patterns.append(pattern);
                lua_pop(state, 1);
            }
        } else {
            size_t patternLength = 0;
            const char* value = luaL_checklstring(state, 2, &patternLength);
            ResponsePattern pattern;
            pattern.pattern = QString::fromUtf8(value, static_cast<int>(patternLength));
            patterns.append(pattern);
        }
    }

    ResponseTransactionOptions transactionOptions;
    transactionOptions.scope = ResponseMatchScope::Buffer;
    transactionOptions.timeoutMs = 15000;
    // A script command waits its turn in the lane: behind another script's
    // command, a roundtime, a stun. Its answer clock starts when it is SENT,
    // never at submission (Matza 2026-09-22: a stow queued behind the afk
    // script's stuck "health" expired unsent and the hand stayed full).
    transactionOptions.dispatchTimeoutMs = 0;
    // ...and that clock only runs while the game is talking: a game-side
    // freeze no longer times out an answer that is merely delayed.
    transactionOptions.timeoutStartsOnGameActivity = true;
    // Match waits in both Lich and Warlock are settled by their requested
    // text, not by an intervening prompt. A command with no text patterns is
    // the distinct send-and-wait-for-prompt form.
    transactionOptions.completeOnPrompt = patterns.isEmpty();
    CommandIntent commandIntent;
    commandIntent.text = QString::fromUtf8(text, static_cast<int>(length));
    commandIntent.source = CommandSource::Script;
    commandIntent.owner = engine->commandOwner_;
    commandIntent.cancellationContext = engine->commandCancellationContext_;
    commandIntent.priority = engine->commandPriority_;
    commandIntent.completionPolicy = CommandCompletionPolicy::Response;
    NativeRegexOptions regexOptions;
    if (lua_isboolean(state, 3)) {
        regexOptions.caseInsensitive = lua_toboolean(state, 3) != 0;
    } else if (!lua_isnoneornil(state, 3)) {
        luaL_checktype(state, 3, LUA_TTABLE);
        auto booleanOption = [state](const char* name, bool fallback) {
            lua_getfield(state, 3, name);
            const bool value = lua_isnil(state, -1) ? fallback : lua_toboolean(state, -1) != 0;
            lua_pop(state, 1);
            return value;
        };
        auto integerOption = [state](const char* name, int fallback) {
            lua_getfield(state, 3, name);
            const int value = lua_isnil(state, -1)
                ? fallback : static_cast<int>(luaL_checkinteger(state, -1));
            lua_pop(state, 1);
            return value;
        };
        regexOptions.caseInsensitive = booleanOption("case_insensitive", false);
        regexOptions.dotAll = booleanOption("dot_all", false);
        regexOptions.multiline = booleanOption("multiline", false);
        regexOptions.extended = booleanOption("extended", false);
        transactionOptions.completeOnPrompt = booleanOption(
            "complete_on_prompt", patterns.isEmpty());
        transactionOptions.completeOnRoom = booleanOption("complete_on_room", false);
        transactionOptions.timeoutMs = integerOption("timeout_ms", 15000);
        transactionOptions.dispatchTimeoutMs = integerOption("dispatch_timeout_ms", 0);
        transactionOptions.maximumBufferCharacters =
            integerOption("maximum_buffer_characters", 8192);
        transactionOptions.maximumDiagnosticLines =
            integerOption("maximum_diagnostic_lines", 40);
        // prompt_after = "<regex>": complete on the prompt that FOLLOWS a
        // line matching it, never on an earlier one (Lich issue_command).
        lua_getfield(state, 3, "prompt_after");
        if (!lua_isnil(state, -1)) {
            transactionOptions.promptAfterPattern =
                QString::fromUtf8(luaL_checkstring(state, -1));
            if (transactionOptions.promptAfterPattern.isEmpty()) {
                lua_pop(state, 1);
                return luaL_error(state, "dr.command prompt_after must not be empty");
            }
            transactionOptions.completeOnPrompt = true;
        }
        lua_pop(state, 1);
        lua_getfield(state, 3, "class");
        if (!lua_isnil(state, -1))
            commandIntent.commandClass = commandClassFromName(
                state, QString::fromUtf8(luaL_checkstring(state, -1)));
        lua_pop(state, 1);
        lua_getfield(state, 3, "priority");
        if (!lua_isnil(state, -1))
            commandIntent.priority = commandPriorityFromName(
                state, QString::fromUtf8(luaL_checkstring(state, -1)));
        lua_pop(state, 1);
        lua_getfield(state, 3, "lease_token");
        if (!lua_isnil(state, -1))
            commandIntent.leaseToken = static_cast<qint64>(
                luaL_checkinteger(state, -1));
        lua_pop(state, 1);
        lua_getfield(state, 3, "scope");
        if (!lua_isnil(state, -1)) {
            const QString scope = QString::fromUtf8(luaL_checkstring(state, -1));
            if (scope == QStringLiteral("line")) {
                transactionOptions.scope = ResponseMatchScope::Line;
            } else if (scope == QStringLiteral("buffer")) {
                transactionOptions.scope = ResponseMatchScope::Buffer;
            } else {
                lua_pop(state, 1);
                return luaL_error(state, "dr.command scope must be 'line' or 'buffer'");
            }
        }
        lua_pop(state, 1);
    }

    if (transactionOptions.timeoutMs < 0 || transactionOptions.timeoutMs > 3600000) {
        return luaL_error(state, "dr.command timeout_ms must be between 0 and 3600000");
    }
    if (transactionOptions.dispatchTimeoutMs < 0
            || transactionOptions.dispatchTimeoutMs > 3600000) {
        return luaL_error(
            state, "dr.command dispatch_timeout_ms must be between 0 and 3600000");
    }
    if (transactionOptions.maximumBufferCharacters < 1
            || transactionOptions.maximumBufferCharacters > 1048576) {
        return luaL_error(state,
                          "dr.command maximum_buffer_characters must be between 1 and 1048576");
    }
    if (transactionOptions.maximumDiagnosticLines < 1
            || transactionOptions.maximumDiagnosticLines > 10000) {
        return luaL_error(state,
                          "dr.command maximum_diagnostic_lines must be between 1 and 10000");
    }
    for (ResponsePattern& pattern : patterns) pattern.options = regexOptions;
    transactionOptions.promptAfterOptions = regexOptions;

    QString error;
    ++engine->pendingCommandDispatches_;
    // LOAD-BEARING std::move (see LONGJMP CONTRACT on waitRegex): this is
    // the hottest yield site in the engine, and it is leak-free ONLY
    // because both arguments are moved from — the husks own no heap when
    // lua_yield longjmps past their destructors at the end of this
    // function. Changing this callee to take const references would
    // silently make every dr.command call leak its patterns.
    const qint64 transactionId = engine->commandResponseOwner_->submitCommandResponseIntent(
        std::move(commandIntent), std::move(patterns), transactionOptions, &error);
    if (transactionId == 0) {
        --engine->pendingCommandDispatches_;
        return luaL_error(state, "%s", error.toUtf8().constData());
    }
    engine->commandIssuedThisRun_ = true;
    engine->lastCommandJournalSequence_ = engine->responseJournal_->sequence();
    engine->lastCommandBoundaryClosed_ = false;
    engine->commandResponseTransactionId_ = transactionId;

    ResponseTransactionResult immediateResult;
    if (engine->commandResponseOwner_->takeResponseTransactionResult(
            transactionId, &immediateResult)) {
        engine->commandResponseTransactionId_ = 0;
        engine->noteCommandResponse(immediateResult);
        engine->pushResponseResult(state, immediateResult);
        return 1;
    }
    return lua_yield(state, 0);
}

int LuaEngine::history(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    ResponseHistoryOptions options;
    if (!lua_isnoneornil(state, 1)) {
        luaL_checktype(state, 1, LUA_TTABLE);
        const qint64 maximumLines = optionInteger(state, 1, "maximum_lines", 0);
        options.maximumLines = maximumLines < 0 ? -1
            : maximumLines > 1024 ? 1025 : static_cast<int>(maximumLines);

        lua_getfield(state, 1, "patterns");
        if (lua_type(state, -1) == LUA_TSTRING) {
            size_t length = 0;
            const char* value = lua_tolstring(state, -1, &length);
            ResponsePattern pattern;
            pattern.pattern = QString::fromUtf8(value, static_cast<int>(length));
            options.patterns.append(std::move(pattern));
        } else if (lua_istable(state, -1)) {
            const int count = static_cast<int>(lua_rawlen(state, -1));
            if (count > 64) {
                for (int index = 0; index < 65; ++index) {
                    options.patterns.append(ResponsePattern());
                }
            } else {
                for (int index = 1; index <= count; ++index) {
                    lua_rawgeti(state, -1, index);
                    if (lua_type(state, -1) != LUA_TSTRING) {
                        return luaL_error(
                            state, "dr.history patterns must contain only strings");
                    }
                    size_t length = 0;
                    const char* value = luaL_checklstring(state, -1, &length);
                    ResponsePattern pattern;
                    pattern.pattern = QString::fromUtf8(value, static_cast<int>(length));
                    options.patterns.append(std::move(pattern));
                    lua_pop(state, 1);
                }
                lua_pushnil(state);
                while (lua_next(state, -2) != 0) {
                    if (!lua_isinteger(state, -2)) {
                        return luaL_error(state, "dr.history patterns must be a dense array");
                    }
                    const lua_Integer key = lua_tointeger(state, -2);
                    if (key < 1 || key > count) {
                        return luaL_error(state, "dr.history patterns must be a dense array");
                    }
                    lua_pop(state, 1);
                }
            }
        } else if (!lua_isnil(state, -1)) {
            return luaL_error(state, "dr.history patterns must be a string or array of strings");
        }
        lua_pop(state, 1);

        auto booleanOption = [state](const char* field, bool fallback) {
            lua_getfield(state, 1, field);
            if (lua_isnil(state, -1)) {
                lua_pop(state, 1);
                return fallback;
            }
            luaL_checktype(state, -1, LUA_TBOOLEAN);
            const bool value = lua_toboolean(state, -1) != 0;
            lua_pop(state, 1);
            return value;
        };
        NativeRegexOptions regex;
        regex.caseInsensitive = booleanOption("case_insensitive", false);
        regex.dotAll = booleanOption("dot_all", false);
        regex.multiline = booleanOption("multiline", false);
        regex.extended = booleanOption("extended", false);
        for (ResponsePattern& pattern : options.patterns) pattern.options = regex;
    }

    engine->pushHistoryResult(state, engine->responseJournal_->queryTextHistory(options));
    return 1;
}

int LuaEngine::watchAdd(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const QString name = watchName(state, 1);
    const bool replacing = engine->responseWatches_.contains(name);
    if (!replacing && engine->responseWatches_.size() >= MaximumResponseWatches) {
        return luaL_error(state, "dr.watch supports at most %d active names",
                          MaximumResponseWatches);
    }

    NativeRegexOptions fallback;
    if (!lua_isnoneornil(state, 3)) {
        luaL_checktype(state, 3, LUA_TTABLE);
        fallback = watchRegexOptions(state, 3, fallback, "dr.watch.add");
    }
    const QList<ResponsePattern> patterns = watchPatterns(state, 2, fallback);
    ResponseTransactionResult failure;
    if (!engine->responseWatches_.add(
            name, patterns, *engine->responseJournal_,
            QDateTime::currentMSecsSinceEpoch(), &failure)) {
        return luaL_error(state, "%s", failure.error.toUtf8().constData());
    }
    lua_pushboolean(state, true);
    return 1;
}

int LuaEngine::watchGet(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    bool found = false;
    const ResponseTransactionResult result = engine->responseWatches_.poll(
        watchName(state, 1), *engine->responseJournal_,
        QDateTime::currentMSecsSinceEpoch(), &found);
    if (!found) {
        lua_pushnil(state);
        return 1;
    }
    engine->pushResponseResult(state, result);
    return 1;
}

int LuaEngine::watchReset(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushboolean(state, engine->responseWatches_.reset(
        watchName(state, 1), *engine->responseJournal_,
        QDateTime::currentMSecsSinceEpoch()));
    return 1;
}

int LuaEngine::watchSet(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 2, LUA_TBOOLEAN);
    lua_pushboolean(state, engine->responseWatches_.set(
        watchName(state, 1), lua_toboolean(state, 2) != 0,
        *engine->responseJournal_));
    return 1;
}

int LuaEngine::watchRemove(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushboolean(state, engine->responseWatches_.remove(watchName(state, 1)));
    return 1;
}

int LuaEngine::log(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const int count = lua_gettop(state);
    if (count > MaximumLogArguments) {
        return luaL_error(state, "dr.log accepts at most %d arguments", MaximumLogArguments);
    }

    QStringList parts;
    size_t totalBytes = 0;
    for (int index = 1; index <= count; ++index) {
        size_t length = 0;
        const char* value = luaL_tolstring(state, index, &length);
        const size_t separatorBytes = index > 1 ? 1 : 0;
        const size_t maximumBytes = static_cast<size_t>(MaximumLogUtf8Bytes);
        if (totalBytes + separatorBytes > maximumBytes ||
            length > maximumBytes - totalBytes - separatorBytes) {
            lua_pop(state, 1);
            return luaL_error(state, "dr.log output exceeds %d UTF-8 bytes",
                              MaximumLogUtf8Bytes);
        }
        totalBytes += separatorBytes + length;
        parts << QString::fromUtf8(value, static_cast<int>(length));
        lua_pop(state, 1);
    }
    emit engine->scriptOutput(parts.join('\t'));
    return 0;
}

int LuaEngine::connected(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushboolean(state, engine->router_->isConnected());
    return 1;
}

int LuaEngine::pending(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushinteger(state, engine->router_->pendingCount());
    return 1;
}

int LuaEngine::stateSnapshot(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    // Strict tables: an undeclared field read raises immediately instead
    // of silently returning nil (2026-08-13 decision; see dr.schema()).
    LuaProjectionSchema::pushValidated(
        state, DomainStateProjection::toJson(*engine->sessionState_),
        LuaProjectionSchema::stateRoot(), QStringLiteral("dr.state()"));
    return 1;
}

int LuaEngine::fieldValue(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    const char* rawPath = luaL_checkstring(state, 1);
    const QString path = QString::fromUtf8(rawPath);
    const SchemaNode* node = nullptr;
    QString error;
    if (!LuaProjectionSchema::resolvePath(path, &node, &error))
        return luaL_error(state, "dr.field: %s", error.toUtf8().constData());
    // Build only the top-level section the path names (Brachius 2026-10-14:
    // a room read must not copy the inventory and skills too).
    const QString section = path.section(QLatin1Char('.'), 0, 0);
    QJsonObject projection;
    QJsonValue sectionValue;
    if (DomainStateProjection::sectionJson(*engine->sessionState_, section,
                                           &sectionValue)) {
        projection.insert(section, sectionValue);
    } else {
        projection = DomainStateProjection::toJson(*engine->sessionState_);
    }
    LuaProjectionSchema::pushValidated(
        state, LuaProjectionSchema::valueAt(projection, path), node,
        QStringLiteral("dr.field(\"%1\")").arg(path));
    return 1;
}

int LuaEngine::schemaSnapshot(lua_State* state) {
    pushJsonValue(state, LuaProjectionSchema::toJson());
    return 1;
}

int LuaEngine::skillsGet(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 1)
        return luaL_error(state, "dr.skills.get requires one skill name");
    if (lua_type(state, 1) != LUA_TSTRING)
        return luaL_error(state, "dr.skills.get skill name must be a string");

    size_t length = 0;
    const char* value = lua_tolstring(state, 1, &length);
    if (length == 0 || length > MaximumSkillNameUtf8Bytes) {
        return luaL_error(
            state, "dr.skills.get skill name must contain 1 through 128 UTF-8 bytes");
    }
    const QByteArray encoded(value, static_cast<int>(length));
    const QString name = QString::fromUtf8(encoded);
    if (name.toUtf8() != encoded)
        return luaL_error(state, "dr.skills.get skill name must be valid UTF-8");
    if (name.trimmed() != name || name.contains(QChar::Null))
        return luaL_error(state, "dr.skills.get skill name is invalid");

    bool found = false;
    const SkillRecord record = engine->sessionState_->skillRecord(name, &found);
    if (!found) {
        lua_pushnil(state);
        lua_pushstring(state,
            engine->sessionState_->skillCollectionMetadata().complete
                ? "not_found" : "not_observed");
        return 2;
    }
    pushSkillRecord(state, record);
    return 1;
}

int LuaEngine::skillsSnapshot(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    if (lua_gettop(state) != 0)
        return luaL_error(state, "dr.skills.snapshot does not accept arguments");

    const QList<SkillRecord> records = engine->sessionState_->skillRecords();
    lua_createtable(state, 0, 2);
    lua_pushboolean(state,
                    engine->sessionState_->skillCollectionMetadata().complete);
    lua_setfield(state, -2, "complete");
    lua_createtable(state, records.size(), 0);
    for (int index = 0; index < records.size(); ++index) {
        pushSkillRecord(state, records.at(index));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "skills");
    return 1;
}

// dr.skills.gains([since]) -> { serial = N, gains = { {serial, skill, change,
// from, to}, ... } }: the upward mind state steps recorded after `since`
// (0 or absent = everything still kept). `serial` is the newest one.
int LuaEngine::skillsGains(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    if (lua_gettop(state) > 1)
        return luaL_error(state, "dr.skills.gains accepts at most one serial");
    const qint64 since = static_cast<qint64>(luaL_optinteger(state, 1, 0));

    const QList<SkillGainRecord> records =
        engine->sessionState_->skillGainsSince(since);
    lua_createtable(state, 0, 2);
    setLuaInteger(state, "serial",
                  engine->sessionState_->latestSkillGainSerial());
    lua_createtable(state, records.size(), 0);
    for (int index = 0; index < records.size(); ++index) {
        const SkillGainRecord& record = records.at(index);
        lua_createtable(state, 0, 5);
        setLuaInteger(state, "serial", record.serial);
        setLuaString(state, "skill", record.name);
        setLuaInteger(state, "change", record.change);
        setLuaInteger(state, "from", record.from);
        setLuaInteger(state, "to", record.from + record.change);
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "gains");
    return 1;
}

int LuaEngine::vital(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const char* id = luaL_checkstring(state, 1);
    lua_pushstring(state, engine->sessionState_->vital(QString::fromUtf8(id)).toUtf8().constData());
    return 1;
}

int LuaEngine::status(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const char* id = luaL_checkstring(state, 1);
    lua_pushstring(state, engine->sessionState_->status(QString::fromUtf8(id)).toUtf8().constData());
    return 1;
}

namespace {

// Lua <-> JSON conversion for persistent script vars. Depth-limited;
// tables with consecutive integer keys become arrays, everything else
// becomes an object with string keys.
constexpr int kMaximumVarsDepth = 8;

void pushJsonValueToLua(lua_State* state, const QJsonValue& value) {
    switch (value.type()) {
    case QJsonValue::Bool:
        lua_pushboolean(state, value.toBool());
        return;
    case QJsonValue::Double:
        lua_pushnumber(state, value.toDouble());
        return;
    case QJsonValue::String: {
        const QByteArray encoded = value.toString().toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        return;
    }
    case QJsonValue::Array: {
        const QJsonArray array = value.toArray();
        lua_createtable(state, array.size(), 0);
        for (int index = 0; index < array.size(); ++index) {
            pushJsonValueToLua(state, array.at(index));
            lua_rawseti(state, -2, index + 1);
        }
        return;
    }
    case QJsonValue::Object: {
        const QJsonObject object = value.toObject();
        lua_createtable(state, 0, object.size());
        for (auto iterator = object.begin(); iterator != object.end();
             ++iterator) {
            const QByteArray key = iterator.key().toUtf8();
            pushJsonValueToLua(state, iterator.value());
            lua_setfield(state, -2, key.constData());
        }
        return;
    }
    default:
        lua_pushnil(state);
        return;
    }
}

bool luaValueToJson(lua_State* state, int index, int depth,
                    QJsonValue* out, QString* error) {
    if (depth > kMaximumVarsDepth) {
        *error = QStringLiteral("value nests deeper than %1 levels")
                     .arg(kMaximumVarsDepth);
        return false;
    }
    index = lua_absindex(state, index);
    switch (lua_type(state, index)) {
    case LUA_TBOOLEAN:
        *out = QJsonValue(lua_toboolean(state, index) != 0);
        return true;
    case LUA_TNUMBER:
        *out = QJsonValue(lua_tonumber(state, index));
        return true;
    case LUA_TSTRING: {
        size_t length = 0;
        const char* text = lua_tolstring(state, index, &length);
        *out = QJsonValue(
            QString::fromUtf8(text, static_cast<int>(length)));
        return true;
    }
    case LUA_TTABLE: {
        // Array when keys are 1..n; object otherwise.
        const lua_Integer length = luaL_len(state, index);
        bool isArray = length > 0;
        if (isArray) {
            int keyCount = 0;
            lua_pushnil(state);
            while (lua_next(state, index) != 0) {
                lua_pop(state, 1);
                ++keyCount;
            }
            isArray = keyCount == static_cast<int>(length);
        }
        if (isArray) {
            QJsonArray array;
            for (lua_Integer position = 1; position <= length; ++position) {
                lua_rawgeti(state, index, position);
                QJsonValue element;
                if (!luaValueToJson(state, -1, depth + 1, &element, error)) {
                    lua_pop(state, 1);
                    return false;
                }
                lua_pop(state, 1);
                array.append(element);
            }
            *out = array;
            return true;
        }
        QJsonObject object;
        lua_pushnil(state);
        while (lua_next(state, index) != 0) {
            if (lua_type(state, -2) != LUA_TSTRING) {
                lua_pop(state, 2);
                *error = QStringLiteral(
                    "table keys must be strings (or 1..n integers)");
                return false;
            }
            QJsonValue element;
            if (!luaValueToJson(state, -1, depth + 1, &element, error)) {
                lua_pop(state, 2);
                return false;
            }
            size_t length2 = 0;
            const char* key = lua_tolstring(state, -2, &length2);
            object.insert(
                QString::fromUtf8(key, static_cast<int>(length2)), element);
            lua_pop(state, 1);
        }
        *out = object;
        return true;
    }
    default:
        *error = QStringLiteral("unsupported value type: %1")
                     .arg(QString::fromUtf8(
                         lua_typename(state, lua_type(state, index))));
        return false;
    }
}

} // namespace

int LuaEngine::varsGet(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const char* key = luaL_checkstring(state, 1);
    if (!engine->scriptVars_) {
        lua_pushnil(state);
        lua_pushstring(state, "script vars are unavailable");
        return 2;
    }
    const QJsonValue value = engine->scriptVars_->value(
        engine->scriptVarsCharacter_, QString::fromUtf8(key));
    if (value.isUndefined()) {
        lua_pushnil(state);
        return 1;
    }
    pushJsonValueToLua(state, value);
    return 1;
}

int LuaEngine::varsSet(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const char* key = luaL_checkstring(state, 1);
    if (!engine->scriptVars_) {
        lua_pushboolean(state, 0);
        lua_pushstring(state, "script vars are unavailable");
        return 2;
    }
    QJsonValue value = QJsonValue::Undefined;
    if (lua_gettop(state) >= 2 && !lua_isnil(state, 2)) {
        QString error;
        if (!luaValueToJson(state, 2, 0, &value, &error)) {
            lua_pushboolean(state, 0);
            lua_pushstring(state, error.toUtf8().constData());
            return 2;
        }
    }
    const bool saved = engine->scriptVars_->setValue(
        engine->scriptVarsCharacter_, QString::fromUtf8(key), value);
    lua_pushboolean(state, saved ? 1 : 0);
    if (saved) return 1;
    lua_pushstring(state, "script vars could not be written");
    return 2;
}

int LuaEngine::scriptsStart(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    size_t length = 0;
    const char* value = luaL_checklstring(state, 1, &length);
    const QString name = QString::fromUtf8(value, static_cast<int>(length));
    if (name.toUtf8().size() != static_cast<int>(length)
            || name.trimmed() != name || name.isEmpty()
            || name.contains(QLatin1Char('/'))
            || name.contains(QLatin1Char('\\'))) {
        return luaL_error(state, "dr.scripts.start script name is invalid");
    }
    QStringList arguments;
    if (!lua_isnoneornil(state, 2)) {
        luaL_checktype(state, 2, LUA_TTABLE);
        const lua_Integer count = luaL_len(state, 2);
        if (count < 0 || count > 64)
            return luaL_error(state, "dr.scripts.start accepts at most 64 arguments");
        for (lua_Integer index = 1; index <= count; ++index) {
            lua_rawgeti(state, 2, index);
            size_t argumentLength = 0;
            const char* argument = luaL_checklstring(
                state, -1, &argumentLength);
            arguments.append(QString::fromUtf8(
                argument, static_cast<int>(argumentLength)));
            lua_pop(state, 1);
        }
    }
    if (!engine->scriptStarter_) {
        lua_pushboolean(state, false);
        lua_pushliteral(state, "unavailable");
        return 2;
    }
    QString error;
    const qint64 scriptId = engine->scriptStarter_(name, arguments, &error);
    const bool started = scriptId > 0;
    lua_pushboolean(state, started);
    if (!started) {
        const QByteArray encoded = error.toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        return 2;
    }
    lua_pushinteger(state, scriptId);
    return 2;
}

// dr.scripts.start_on(character, name, args?, options?) -> status | nil, error
// options.unless_running: a script name; when the other session runs it
// the answer is "busy:<that script>" and nothing starts (the handoff
// tester leaves a running master-train to its own checkpoint path).
int LuaEngine::scriptsStartOn(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    size_t characterLength = 0;
    const char* characterValue = luaL_checklstring(state, 1, &characterLength);
    const QString character = QString::fromUtf8(
        characterValue, static_cast<int>(characterLength)).trimmed();
    size_t length = 0;
    const char* value = luaL_checklstring(state, 2, &length);
    const QString name = QString::fromUtf8(value, static_cast<int>(length));
    if (character.isEmpty()
            || !QRegularExpression(QStringLiteral("^[A-Za-z][A-Za-z'-]*$"))
                    .match(character).hasMatch()) {
        return luaL_error(state, "dr.scripts.start_on character name is invalid");
    }
    if (name.toUtf8().size() != static_cast<int>(length)
            || name.trimmed() != name || name.isEmpty()
            || name.contains(QLatin1Char('/'))
            || name.contains(QLatin1Char('\\'))) {
        return luaL_error(state, "dr.scripts.start_on script name is invalid");
    }
    QStringList arguments;
    if (!lua_isnoneornil(state, 3)) {
        luaL_checktype(state, 3, LUA_TTABLE);
        const lua_Integer count = luaL_len(state, 3);
        if (count < 0 || count > 64)
            return luaL_error(state, "dr.scripts.start_on accepts at most 64 arguments");
        for (lua_Integer index = 1; index <= count; ++index) {
            lua_rawgeti(state, 3, index);
            size_t argumentLength = 0;
            const char* argument = luaL_checklstring(
                state, -1, &argumentLength);
            arguments.append(QString::fromUtf8(
                argument, static_cast<int>(argumentLength)));
            lua_pop(state, 1);
        }
    }
    QString unlessRunning;
    if (!lua_isnoneornil(state, 4)) {
        luaL_checktype(state, 4, LUA_TTABLE);
        lua_getfield(state, 4, "unless_running");
        if (!lua_isnil(state, -1)) {
            size_t unlessLength = 0;
            const char* unless = luaL_checklstring(state, -1, &unlessLength);
            unlessRunning = QString::fromUtf8(
                unless, static_cast<int>(unlessLength)).trimmed();
        }
        lua_pop(state, 1);
    }
    if (!engine->remoteScriptStarter_) {
        lua_pushnil(state);
        lua_pushliteral(state, "unavailable");
        return 2;
    }
    QString error;
    const QString status = engine->remoteScriptStarter_(
        character, name, arguments, unlessRunning, &error);
    if (status.isEmpty()) {
        lua_pushnil(state);
        const QByteArray encoded = error.toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        return 2;
    }
    const QByteArray encoded = status.toUtf8();
    lua_pushlstring(state, encoded.constData(),
                    static_cast<size_t>(encoded.size()));
    return 1;
}

int LuaEngine::scriptsStop(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    const QString name = QString::fromUtf8(luaL_checkstring(state, 1));
    if (!engine->scriptStopper_) {
        lua_pushinteger(state, 0);
        return 1;
    }
    lua_pushinteger(state, engine->scriptStopper_(name));
    return 1;
}

int LuaEngine::scriptsList(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    if (!engine->scriptListProvider_) {
        lua_newtable(state);
        return 1;
    }
    pushJsonValueToLua(state, engine->scriptListProvider_());
    return 1;
}

int LuaEngine::scriptsNoKillAll(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    engine->protectedFromKillAll_ = !engine->protectedFromKillAll_;
    lua_pushboolean(state, engine->protectedFromKillAll_);
    return 1;
}

int LuaEngine::scriptsHide(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    engine->hiddenFromList_ = !engine->hiddenFromList_;
    lua_pushboolean(state, engine->hiddenFromList_);
    return 1;
}

int LuaEngine::gearList(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (!engine->gearProvider_) {
        lua_pushnil(state);
        lua_pushstring(state, "gear configuration is unavailable");
        return 2;
    }
    const GearConfigurationParseResult result = engine->gearProvider_();
    if (!result.ok) {
        lua_pushnil(state);
        lua_pushstring(state, result.error.toUtf8().constData());
        return 2;
    }

    lua_newtable(state);
    lua_pushboolean(state, result.configuration.adjustableTongs);
    lua_setfield(state, -2, "adjustable_tongs");

    lua_createtable(state, result.configuration.items.size(), 0);
    int position = 0;
    for (const GearConfigurationItem& item : result.configuration.items) {
        lua_newtable(state);
        lua_pushstring(state, item.description.toUtf8().constData());
        lua_setfield(state, -2, "description");
        lua_pushstring(state, item.adjective.toUtf8().constData());
        lua_setfield(state, -2, "adjective");
        lua_pushstring(state, item.noun.toUtf8().constData());
        lua_setfield(state, -2, "noun");
        lua_pushstring(state, item.category.toUtf8().constData());
        lua_setfield(state, -2, "category");
        lua_pushstring(state, item.belt.toUtf8().constData());
        lua_setfield(state, -2, "belt");
        lua_pushstring(state, item.repairOverride.toUtf8().constData());
        lua_setfield(state, -2, "repair");
        lua_rawseti(state, -2, ++position);
    }
    lua_setfield(state, -2, "items");

    lua_createtable(state, result.configuration.belts.size(), 0);
    position = 0;
    for (const GearConfigurationBelt& belt : result.configuration.belts) {
        lua_newtable(state);
        lua_pushstring(state, belt.name.toUtf8().constData());
        lua_setfield(state, -2, "name");
        lua_pushstring(state, belt.description.toUtf8().constData());
        lua_setfield(state, -2, "description");
        lua_pushstring(state, belt.adjective.toUtf8().constData());
        lua_setfield(state, -2, "adjective");
        lua_pushstring(state, belt.noun.toUtf8().constData());
        lua_setfield(state, -2, "noun");
        // The words a command names the belt by (adjective + noun, or the
        // name when the row gives neither).
        lua_pushstring(state, belt.reference().toUtf8().constData());
        lua_setfield(state, -2, "reference");
        lua_rawseti(state, -2, ++position);
    }
    lua_setfield(state, -2, "belts");
    return 1;
}

int LuaEngine::masterTrainConfiguration(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (!engine->masterTrainProvider_) {
        lua_pushnil(state);
        lua_pushstring(state, "master-train configuration is unavailable");
        return 2;
    }
    const MasterTrainConfigurationParseResult result =
        engine->masterTrainProvider_();
    if (!result.ok) {
        lua_pushnil(state);
        const QByteArray error = result.error.toUtf8();
        lua_pushlstring(state, error.constData(),
                        static_cast<size_t>(error.size()));
        return 2;
    }
    // The durable YAML may use compact string rows. Lua always receives a
    // normalized table per row so coordinator code has one shape.
    QJsonObject normalized = result.configuration.extra;
    normalized.insert(QStringLiteral("loop"),
                      result.configuration.loop);
    normalized.insert(QStringLiteral("resume"),
                      result.configuration.resume);
    QJsonArray plan;
    for (const MasterTrainActivity &activity :
         result.configuration.plan) {
        auto invocations = [](const QList<MasterTrainInvocation> &values) {
            QJsonArray array;
            for (const MasterTrainInvocation &value : values) {
                QJsonObject invocation = value.extra;
                invocation.insert(QStringLiteral("activity"), value.activity);
                invocation.insert(QStringLiteral("args"), value.arguments);
                array.append(invocation);
            }
            return array;
        };
        QJsonObject row = activity.extra;
        row.insert(QStringLiteral("activity"), activity.activity);
        row.insert(QStringLiteral("args"), activity.arguments);
        row.insert(QStringLiteral("room"), activity.room);
        row.insert(QStringLiteral("before"), invocations(activity.before));
        row.insert(QStringLiteral("after"), invocations(activity.after));
        plan.append(row);
    }
    normalized.insert(QStringLiteral("plan"), plan);
    pushJsonValueToLua(state, normalized);
    return 1;
}

int LuaEngine::masterTrainTakeControl(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->pendingMasterTrainControl_.isEmpty()) {
        lua_pushnil(state);
        return 1;
    }
    const QByteArray action = engine->pendingMasterTrainControl_.toUtf8();
    engine->pendingMasterTrainControl_.clear();
    lua_pushlstring(state, action.constData(),
                    static_cast<size_t>(action.size()));
    return 1;
}

int LuaEngine::masterTrainReport(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const QString phase = QString::fromUtf8(luaL_checkstring(state, 1));
    const int index = static_cast<int>(luaL_optinteger(state, 2, 0));
    const int total = static_cast<int>(luaL_optinteger(state, 3, 0));
    const QString activity = QString::fromUtf8(
        luaL_optstring(state, 4, ""));
    const int cycle = static_cast<int>(luaL_optinteger(state, 5, 0));
    const QString detail = QString::fromUtf8(
        luaL_optstring(state, 6, ""));

    QStringList parts;
    parts.append(phase);
    if (index > 0 && total > 0)
        parts.append(QStringLiteral("step %1/%2").arg(index).arg(total));
    if (!activity.isEmpty()) parts.append(activity);
    if (cycle > 0) parts.append(QStringLiteral("cycle %1").arg(cycle));
    if (!detail.isEmpty()) parts.append(detail);
    engine->masterTrainStatus_ = parts.join(QStringLiteral(" | "));
    return 0;
}

// dr.data: the hand-edited YAML data files, parsed once per process and
// shared (DataFileCache). Scripts fetch one branch at a time instead of
// parsing the file at every start.
namespace {

// A JSON value as a Lua value, whole numbers as Lua integers (the spell
// registry's mana "33" must reach the game as 33, never 33.0).
void pushDataValue(lua_State* state, const QJsonValue& value) {
    switch (value.type()) {
    case QJsonValue::Bool:
        lua_pushboolean(state, value.toBool());
        return;
    case QJsonValue::Double: {
        const double number = value.toDouble();
        if (std::floor(number) == number && std::fabs(number) < 9.0e15)
            lua_pushinteger(state, static_cast<lua_Integer>(number));
        else
            lua_pushnumber(state, number);
        return;
    }
    case QJsonValue::String: {
        const QByteArray encoded = value.toString().toUtf8();
        lua_pushlstring(state, encoded.constData(),
                        static_cast<size_t>(encoded.size()));
        return;
    }
    case QJsonValue::Array: {
        const QJsonArray array = value.toArray();
        lua_createtable(state, array.size(), 0);
        for (int index = 0; index < array.size(); ++index) {
            pushDataValue(state, array.at(index));
            lua_rawseti(state, -2, index + 1);
        }
        return;
    }
    case QJsonValue::Object: {
        const QJsonObject object = value.toObject();
        lua_createtable(state, 0, object.size());
        for (auto iterator = object.begin(); iterator != object.end();
             ++iterator) {
            const QByteArray key = iterator.key().toUtf8();
            pushDataValue(state, iterator.value());
            lua_setfield(state, -2, key.constData());
        }
        return;
    }
    default:
        lua_pushnil(state);
        return;
    }
}

// (path, key, key, ...) -> path and the key list.
bool readDataArguments(lua_State* state, int firstKey, QString* path,
                       QStringList* keys) {
    if (lua_type(state, 1) != LUA_TSTRING) return false;
    *path = QString::fromUtf8(lua_tostring(state, 1));
    for (int index = firstKey; index <= lua_gettop(state); ++index) {
        if (lua_type(state, index) != LUA_TSTRING) return false;
        keys->append(QString::fromUtf8(lua_tostring(state, index)));
    }
    return true;
}

} // namespace

// dr.data.get(path, key...) -> value | nil, error
int LuaEngine::dataGet(lua_State* state) {
    QString path;
    QStringList keys;
    if (!readDataArguments(state, 2, &path, &keys))
        return luaL_error(state, "dr.data.get(path, key...) takes strings");
    QString error;
    const QJsonValue value = DataFileCache::branch(path, keys, &error);
    if (!error.isEmpty()) {
        lua_pushnil(state);
        lua_pushstring(state, error.toUtf8().constData());
        return 2;
    }
    if (value.isUndefined()) {
        lua_pushnil(state);
        return 1;
    }
    pushDataValue(state, value);
    return 1;
}

// dr.data.keys(path, key...) -> { child key, ... } (a map's keys, sorted)
int LuaEngine::dataKeys(lua_State* state) {
    QString path;
    QStringList keys;
    if (!readDataArguments(state, 2, &path, &keys))
        return luaL_error(state, "dr.data.keys(path, key...) takes strings");
    QString error;
    const QJsonValue value = DataFileCache::branch(path, keys, &error);
    if (!error.isEmpty()) {
        lua_pushnil(state);
        lua_pushstring(state, error.toUtf8().constData());
        return 2;
    }
    lua_newtable(state);
    if (value.isObject()) {
        QStringList names = value.toObject().keys();
        names.sort();
        for (int index = 0; index < names.size(); ++index) {
            const QByteArray name = names.at(index).toUtf8();
            lua_pushlstring(state, name.constData(),
                            static_cast<size_t>(name.size()));
            lua_rawseti(state, -2, index + 1);
        }
    }
    return 1;
}

// dr.data.index(path, key..., field) -> { [lower(field value)] = child key }
int LuaEngine::dataIndex(lua_State* state) {
    QString path;
    QStringList keys;
    if (lua_gettop(state) < 2 || !readDataArguments(state, 2, &path, &keys))
        return luaL_error(state, "dr.data.index(path, key..., field) takes strings");
    const QString field = keys.takeLast();
    QString error;
    const QJsonObject index = DataFileCache::fieldIndex(path, keys, field, &error);
    if (!error.isEmpty()) {
        lua_pushnil(state);
        lua_pushstring(state, error.toUtf8().constData());
        return 2;
    }
    pushDataValue(state, index);
    return 1;
}

int LuaEngine::gearRules(lua_State* state) {
    // game-data/gear-rules.yaml: simple "key:" + "  - item" lists.
    // Exposed so repair logic derives damageability from DATA (sack
    // list = worn minus no-damage; parry devices are the exception)
    // instead of per-item flags.
    lua_newtable(state);
    const QString path = QDir(QCoreApplication::applicationDirPath())
                             .filePath(QStringLiteral("game-data/gear-rules.yaml"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return 1;
    }
    QString currentKey;
    int position = 0;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine());
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('#')) || trimmed.isEmpty())
            continue;
        if (!line.startsWith(QLatin1Char(' ')) &&
            !trimmed.startsWith(QLatin1Char('-')) &&
            trimmed.endsWith(QLatin1Char(':'))) {
            if (!currentKey.isEmpty()) {
                lua_setfield(state, -2, currentKey.toUtf8().constData());
            }
            currentKey = trimmed.left(trimmed.size() - 1);
            lua_newtable(state);
            position = 0;
        } else if (!currentKey.isEmpty() &&
                   trimmed.startsWith(QStringLiteral("- "))) {
            const QByteArray value = trimmed.mid(2).trimmed().toUtf8();
            lua_pushlstring(state, value.constData(),
                            static_cast<size_t>(value.size()));
            lua_rawseti(state, -2, ++position);
        }
    }
    if (!currentKey.isEmpty()) {
        lua_setfield(state, -2, currentKey.toUtf8().constData());
    }
    return 1;
}

int LuaEngine::onStop(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 1, LUA_TFUNCTION);
    lua_pushvalue(state, 1);
    // The registry is shared between the main state and coroutines, so
    // a reference taken here is usable from the main state later.
    const int reference = luaL_ref(state, LUA_REGISTRYINDEX);
    engine->stopHookReferences_.append(reference);
    return 0;
}

int LuaEngine::hands(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    lua_newtable(state);
    for (const char* side : {"left", "right"}) {
        const SessionState::HandRecord record =
            engine->sessionState_->hand(QLatin1String(side));
        lua_newtable(state);
        lua_pushstring(state, record.text.toUtf8().constData());
        lua_setfield(state, -2, "text");
        lua_pushstring(state, record.noun.toUtf8().constData());
        lua_setfield(state, -2, "noun");
        lua_pushstring(state, record.existId.toUtf8().constData());
        lua_setfield(state, -2, "id");
        lua_pushboolean(state, record.empty());
        lua_setfield(state, -2, "empty");
        lua_setfield(state, -2, side);
    }
    return 1;
}

int LuaEngine::creatures(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const QList<SessionState::CreatureRecord> creatures =
        engine->sessionState_->creatures();
    lua_createtable(state, creatures.size(), 0);
    int position = 0;
    for (const SessionState::CreatureRecord& record : creatures) {
        lua_newtable(state);
        lua_pushstring(state, record.existId.toUtf8().constData());
        lua_setfield(state, -2, "id");
        lua_pushstring(state, record.displayName.toUtf8().constData());
        lua_setfield(state, -2, "display_name");
        lua_pushstring(state, record.noun.toUtf8().constData());
        lua_setfield(state, -2, "noun");
        lua_pushstring(state, record.roomUid.toUtf8().constData());
        lua_setfield(state, -2, "room_uid");
        lua_pushinteger(state, static_cast<lua_Integer>(
                            record.observationGeneration));
        lua_setfield(state, -2, "observation_generation");
        lua_pushboolean(state, record.identityKnown);
        lua_setfield(state, -2, "identity_known");
        lua_createtable(state, 0, record.flags.size());
        for (const QString& flag : record.flags) {
            lua_pushboolean(state, 1);
            lua_setfield(state, -2, flag.toUtf8().constData());
        }
        lua_setfield(state, -2, "flags");
        lua_rawseti(state, -2, ++position);
    }
    return 1;
}

int LuaEngine::activeSpells(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const QStringList lines = engine->sessionState_->activeSpells();
    // "Spell Name  (12 roisaen)" -> { name, remaining, line }.
    static const QRegularExpression duration(
        QStringLiteral("^(.*?)\\s*\\((\\d+)\\s+roisae?n[s]?\\)\\s*$"));
    lua_createtable(state, lines.size(), 0);
    int position = 0;
    for (const QString& line : lines) {
        lua_newtable(state);
        const QRegularExpressionMatch match = duration.match(line);
        const QString name =
            match.hasMatch() ? match.captured(1).trimmed() : line.trimmed();
        lua_pushstring(state, name.toUtf8().constData());
        lua_setfield(state, -2, "name");
        if (match.hasMatch()) {
            lua_pushinteger(state, match.captured(2).toInt());
            lua_setfield(state, -2, "remaining");
        }
        lua_pushstring(state, line.toUtf8().constData());
        lua_setfield(state, -2, "line");
        lua_rawseti(state, -2, ++position);
    }
    return 1;
}

int LuaEngine::preparedSpell(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushstring(
        state, engine->sessionState_->preparedSpell().toUtf8().constData());
    return 1;
}

int LuaEngine::knownAbilities(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const SessionState::KnownAbilitiesRecord record =
        engine->sessionState_->knownAbilities();
    lua_createtable(state, 0, record.abilities.size() + 2);
    for (const QString& ability : record.abilities) {
        lua_pushboolean(state, 1);
        lua_setfield(state, -2, ability.toUtf8().constData());
    }
    lua_pushboolean(state, record.observed);
    lua_setfield(state, -2, "observed");
    lua_createtable(state, record.feats.size(), 0);
    for (int index = 0; index < record.feats.size(); ++index) {
        lua_pushstring(state, record.feats.at(index).toUtf8().constData());
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "feats");
    return 1;
}

// dr.prep_remaining(): milliseconds left on the spell-preparation
// countdown (the castTime tag), 0 when nothing is preparing.
int LuaEngine::prepRemaining(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const int remaining = engine->sessionState_->castRoundtime();
    lua_pushinteger(state, remaining > 0 ? remaining : 0);
    return 1;
}

int LuaEngine::inventoryContains(lua_State* state) {

    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const QString needle = QString::fromUtf8(luaL_checkstring(state, 1));
    bool found = false;
    for (const QString& item : engine->sessionState_->inventory()) {
        if (item.contains(needle, Qt::CaseInsensitive)) {
            found = true;
            break;
        }
    }
    lua_pushboolean(state, found);
    return 1;
}

int LuaEngine::containerContains(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const QString needle = QString::fromUtf8(luaL_checkstring(state, 1));
    bool found = false;
    for (const QString& item : engine->sessionState_->container()) {
        if (item.contains(needle, Qt::CaseInsensitive)) {
            found = true;
            break;
        }
    }
    lua_pushboolean(state, found);
    return 1;
}

int LuaEngine::regexMatch(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    size_t patternLength = 0;
    size_t inputLength = 0;
    const char* pattern = luaL_checklstring(state, 1, &patternLength);
    const char* input = luaL_checklstring(state, 2, &inputLength);
    const bool caseInsensitive = lua_toboolean(state, 3) != 0;
    const NativeMatchResult result = engine->matcher_.match(
        QString::fromUtf8(pattern, static_cast<int>(patternLength)),
        QString::fromUtf8(input, static_cast<int>(inputLength)), caseInsensitive);
    if (!result.valid) return luaL_error(state, "%s", result.error.toUtf8().constData());
    lua_pushboolean(state, result.matched);
    return 1;
}

void LuaEngine::requestGracefulStop(const QString& mode) {
    gracefulStopMode_ = mode;
}

int LuaEngine::luaMemoryKb() const {
    if (lua_ == nullptr) return 0;
    return lua_gc(lua_, LUA_GCCOUNT, 0);
}

int LuaEngine::gracefulRequested(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->gracefulStopMode_.isEmpty()) {
        lua_pushnil(state);
        return 1;
    }
    const QByteArray mode = engine->gracefulStopMode_.toUtf8();
    lua_pushlstring(state, mode.constData(),
                    static_cast<size_t>(mode.size()));
    return 1;
}

int LuaEngine::regexCaptures(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    size_t patternLength = 0;
    size_t inputLength = 0;
    const char* pattern = luaL_checklstring(state, 1, &patternLength);
    const char* input = luaL_checklstring(state, 2, &inputLength);
    const bool caseInsensitive = lua_toboolean(state, 3) != 0;
    const NativeMatchResult result = engine->matcher_.match(
        QString::fromUtf8(pattern, static_cast<int>(patternLength)),
        QString::fromUtf8(input, static_cast<int>(inputLength)), caseInsensitive);
    if (!result.valid) return luaL_error(state, "%s", result.error.toUtf8().constData());
    if (!result.matched) {
        lua_pushnil(state);
        return 1;
    }
    lua_newtable(state);
    for (int index = 0; index < result.captures.size(); ++index) {
        const QByteArray value = result.captures.at(index).toUtf8();
        lua_pushinteger(state, index + 1);
        lua_pushlstring(state, value.constData(), static_cast<size_t>(value.size()));
        lua_settable(state, -3);
    }
    return 1;
}

int LuaEngine::waitMilliseconds(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    if (!lua_isinteger(state, 1)) {
        return luaL_error(state, "wait_ms milliseconds must be an integer");
    }
    const lua_Integer milliseconds = lua_tointeger(state, 1);
    if (milliseconds < 0 || milliseconds > MaximumWaitMilliseconds) {
        return luaL_error(state,
                          "wait_ms milliseconds must be between 0 and 3600000");
    }
    if (milliseconds == 0) return 0;

    engine->waitingForTimer_ = true;
    engine->waitTimer_->start(static_cast<int>(milliseconds));
    return lua_yield(state, 0);
}

// dr.wait_input(pattern, timeout_ms [, prompt]) — claim the next typed
// Manual line (accepted design 2026-08-13). Returns the line when it
// matches the pattern; nil,"released" when the user typed something
// else (which continues to the game); nil,"timeout" when nothing
// matching arrived in time. The optional prompt is emitted through
// script output so the claim is always visible to the user.
int LuaEngine::waitInput(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(
        state, lua_upvalueindex(1)));
    size_t patternLength = 0;
    const char* pattern = luaL_checklstring(state, 1, &patternLength);
    if (!lua_isinteger(state, 2))
        return luaL_error(state, "wait_input timeout_ms must be an integer");
    const lua_Integer timeoutMs = lua_tointeger(state, 2);
    if (timeoutMs < 1 || timeoutMs > MaximumWaitMilliseconds)
        return luaL_error(state,
                          "wait_input timeout_ms must be between 1 and 3600000");
    { // scope: see LONGJMP CONTRACT on waitRegex below
        const QString decoded =
            QString::fromUtf8(pattern, static_cast<int>(patternLength));
        // Validate the pattern immediately (bounded native matcher, no Lua
        // pattern engine) so a typo fails the script here, not silently at
        // delivery time.
        const NativeMatchResult probe = engine->matcher_.match(decoded,
                                                               QString(),
                                                               false);
        if (!probe.valid)
            return luaL_error(state, "wait_input pattern is invalid: %s",
                              probe.error.toUtf8().constData());
        if (lua_gettop(state) >= 3) {
            size_t promptLength = 0;
            const char* prompt = luaL_checklstring(state, 3, &promptLength);
            emit engine->scriptOutput(
                QString::fromUtf8(prompt, static_cast<int>(promptLength)));
        }
        engine->inputClaimPattern_ = decoded;
        engine->waitingForInput_ = true;
        engine->waitTimer_->start(static_cast<int>(timeoutMs));
    }
    return lua_yield(state, 0);
}

int LuaEngine::waitPrompt(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForPrompt_ = true;
    return lua_yield(state, 0);
}

int LuaEngine::waitRoundtime(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const int remaining = engine->sessionState_->roundtimeWithSafety();
    ClockDebug::log("probe", QStringLiteral(
        "waitrt-entry remaining=%1ms rt-end=%2").arg(remaining)
        .arg(engine->sessionState_->roundtimeEndpointSeconds()));
    if (remaining <= 0) {
        return 0;
    }

    // Roundtime expiry sends NO game message — wake on a timer at the
    // known expiry, computed Lich checkrt-style against the server clock
    // offset (exact endpoint; the Warlock +1s margin was retired
    // 2026-08-19 by user decision). The timer callback rechecks the
    // authoritative endpoint in case it moved.
    engine->waitingForRoundtime_ = true;
    engine->waitTimer_->start(remaining);
    {
        const qint64 localNowMs = QDateTime::currentMSecsSinceEpoch();
        ClockDebug::log("wait", QStringLiteral(
            "remaining=%1ms rt-end=%2 est=%3 offset=%4ms")
            .arg(remaining)
            .arg(engine->sessionState_->roundtimeEndpointSeconds())
            .arg(ClockDebug::serverStamp(
                localNowMs + engine->sessionState_->serverTimeOffsetMs()))
            .arg(engine->sessionState_->serverTimeOffsetMs()));
    }
    return lua_yield(state, 0);
}

// dr.roundtime(): remaining roundtime in milliseconds (0 when none).
// Non-blocking probe for receipt-style checks: a declared
// roundtime-producing command reads this after dispatch to learn
// whether its roundTime tag has arrived yet — the wait/gate machinery
// is unchanged and still owns all actual waiting.
int LuaEngine::roundtimeRemaining(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushinteger(state, engine->sessionState_->roundtimeWithSafety());
    return 1;
}

// dr.wait_prep(): wait out the spell-preparation countdown (the
// castTime tag). Same expiry-vs-clock shape as wait_roundtime — prep
// completion sends no reliable game message at every skill level.
int LuaEngine::waitCastRoundtime(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const int remaining = engine->sessionState_->castRoundtime();
    if (remaining <= 0) {
        return 0;
    }
    engine->waitingForCastRoundtime_ = true;
    engine->waitTimer_->start(remaining + 250);
    return lua_yield(state, 0);
}

// dr.character(): the character this session belongs to (empty string
// when the runtime provided none, e.g. bare devlab).
int LuaEngine::character(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    const QByteArray name = engine->scriptVarsCharacter_.toUtf8();
    lua_pushlstring(state, name.constData(),
                    static_cast<size_t>(name.size()));
    return 1;
}

// Character info from the engine's INFO snapshot (connect-time bootstrap
// plus any manual INFO): guild/race/gender strings, the numeric stats,
// circle, favors, TDPs, luck, and observed=false until the first INFO
// response has been parsed this session.
int LuaEngine::charInfo(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const SessionState::CharacterInfoRecord record =
        engine->sessionState_->characterInfo();
    lua_createtable(state, 0, 17);
    const auto setString = [state](const char* key, const QString& value) {
        const QByteArray utf8 = value.toUtf8();
        lua_pushlstring(state, utf8.constData(),
                        static_cast<size_t>(utf8.size()));
        lua_setfield(state, -2, key);
    };
    const auto setInteger = [state](const char* key, int value) {
        lua_pushinteger(state, value);
        lua_setfield(state, -2, key);
    };
    setString("race", record.race);
    setString("guild", record.guild);
    setString("gender", record.gender);
    setInteger("age", record.age);
    setInteger("circle", record.circle);
    setInteger("strength", record.strength);
    setInteger("stamina", record.stamina);
    setInteger("reflex", record.reflex);
    setInteger("agility", record.agility);
    setInteger("intelligence", record.intelligence);
    setInteger("wisdom", record.wisdom);
    setInteger("discipline", record.discipline);
    setInteger("charisma", record.charisma);
    setInteger("favors", record.favors);
    setInteger("tdps", record.tdps);
    setInteger("luck", record.luck);
    lua_pushboolean(state, record.observed);
    lua_setfield(state, -2, "observed");
    return 1;
}

// dr.status_publish{id=, label=, parent=, state=, detail=, deadline_ms=,
// restart_clock=}:
// upsert one Active Scripts module row owned by this actor. Rows are
// display data only and are removed automatically when the actor ends.
// Quietly a no-op when no registry is attached (bare devlab probes).
int LuaEngine::statusPublish(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    luaL_checktype(state, 1, LUA_TTABLE);
    const auto field = [state](const char* key) -> QString {
        lua_getfield(state, 1, key);
        QString value;
        if (lua_isstring(state, -1)) {
            size_t length = 0;
            const char* text = lua_tolstring(state, -1, &length);
            value = QString::fromUtf8(text, static_cast<int>(length));
        }
        lua_pop(state, 1);
        return value;
    };
    ModuleStatusRecord record;
    record.moduleId = field("id");
    if (record.moduleId.isEmpty())
        return luaL_error(state, "dr.status_publish requires a non-empty id");
    record.label = field("label");
    if (record.label.isEmpty()) record.label = record.moduleId;
    record.parentModuleId = field("parent");
    record.state = field("state");
    if (!ModuleStatusRegistry::validState(record.state))
        return luaL_error(state,
            "dr.status_publish state must be active, ready, waiting, "
            "cooldown, idle, disabled, stopping, or failed");
    record.detail = field("detail");
    lua_getfield(state, 1, "deadline_ms");
    if (lua_isnumber(state, -1))
        record.deadlineMs = static_cast<qint64>(lua_tonumber(state, -1));
    lua_pop(state, 1);
    // restart_clock=true: the row's elapsed clock restarts at this publish.
    lua_getfield(state, 1, "restart_clock");
    record.restartClock = lua_toboolean(state, -1) != 0;
    lua_pop(state, 1);
    if (engine->moduleStatus_ != nullptr && engine->moduleStatusScriptId_ > 0) {
        record.ownerScriptId = engine->moduleStatusScriptId_;
        engine->moduleStatus_->publish(record,
                                       QDateTime::currentMSecsSinceEpoch());
    }
    lua_pushboolean(state, 1);
    return 1;
}

// dr.status_clear(id): remove one module row (and its children).
int LuaEngine::statusClear(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    const char* id = luaL_checkstring(state, 1);
    bool removed = false;
    if (engine->moduleStatus_ != nullptr && engine->moduleStatusScriptId_ > 0) {
        removed = engine->moduleStatus_->clear(
            engine->moduleStatusScriptId_, QString::fromUtf8(id));
    }
    lua_pushboolean(state, removed ? 1 : 0);
    return 1;
}

void LuaEngine::setModuleStatus(ModuleStatusRegistry* registry,
                                qint64 scriptId) {
    moduleStatus_ = registry;
    moduleStatusScriptId_ = scriptId;
}

int LuaEngine::waitRoom(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForRoom_ = true;
    return lua_yield(state, 0);
}

int LuaEngine::waitInventory(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForInventory_ = true;
    return lua_yield(state, 0);
}

int LuaEngine::waitContainer(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForContainer_ = true;
    return lua_yield(state, 0);
}

int LuaEngine::waitCombat(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForCombat_ = true;
    return lua_yield(state, 0);
}

int LuaEngine::waitVital(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    engine->waitingForVital_ = QString::fromUtf8(luaL_checkstring(state, 1));
    return lua_yield(state, 0);
}

int LuaEngine::waitText(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    { // scope: see LONGJMP CONTRACT on waitRegex below
        const QString phrase = QString::fromUtf8(luaL_checkstring(state, 1));
        if (phrase.isEmpty()) {
            return luaL_error(state, "wait_text requires a non-empty phrase");
        }

        engine->waitingForText_ = phrase;
        engine->textWaitBuffer_.clear();
    }
    return lua_yield(state, 0);
}

// LONGJMP CONTRACT (memory-leak fix 2026-08-28): Lua is built as C, so
// lua_yield leaves this function by longjmp — C++ destructors of locals
// still in scope NEVER RUN and their heap is lost forever. Every
// heap-owning local (QString, QList, QByteArray, ...) must be destroyed
// or moved-from BEFORE the yield. This one leaked a QList of pattern
// QStrings on every dr.wait_regex call: ~160,000 allocations and 31 MB
// per hour across six characters, found by allocation attribution after
// container/Qt-object audits all came back clean.
int LuaEngine::waitRegex(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(lua_touserdata(state, lua_upvalueindex(1)));
    {
    QList<ResponsePattern> patterns;
    if (lua_istable(state, 1)) {
        const int count = static_cast<int>(lua_rawlen(state, 1));
        if (count < 1 || count > 64) {
            return luaL_error(state, "wait_regex pattern table must contain 1 through 64 strings");
        }
        for (int index = 1; index <= count; ++index) {
            lua_rawgeti(state, 1, index);
            size_t length = 0;
            const char* value = luaL_checklstring(state, -1, &length);
            ResponsePattern pattern;
            pattern.pattern = QString::fromUtf8(value, static_cast<int>(length));
            patterns.append(pattern);
            lua_pop(state, 1);
        }
    } else {
        size_t length = 0;
        const char* value = luaL_checklstring(state, 1, &length);
        ResponsePattern pattern;
        pattern.pattern = QString::fromUtf8(value, static_cast<int>(length));
        patterns.append(pattern);
    }

    ResponseTransactionOptions transactionOptions;
    transactionOptions.scope = ResponseMatchScope::Buffer;
    transactionOptions.timeoutMs = 0;
    NativeRegexOptions regexOptions;
    if (lua_isboolean(state, 2)) {
        regexOptions.caseInsensitive = lua_toboolean(state, 2) != 0;
    } else if (lua_istable(state, 2)) {
        auto booleanOption = [state](const char* name) {
            lua_getfield(state, 2, name);
            const bool value = lua_toboolean(state, -1) != 0;
            lua_pop(state, 1);
            return value;
        };
        auto integerOption = [state](const char* name, int fallback) {
            lua_getfield(state, 2, name);
            const int value = lua_isnil(state, -1) ? fallback : static_cast<int>(luaL_checkinteger(state, -1));
            lua_pop(state, 1);
            return value;
        };
        regexOptions.caseInsensitive = booleanOption("case_insensitive");
        regexOptions.dotAll = booleanOption("dot_all");
        regexOptions.multiline = booleanOption("multiline");
        regexOptions.extended = booleanOption("extended");
        transactionOptions.completeOnPrompt = booleanOption("complete_on_prompt");
        transactionOptions.timeoutMs = integerOption("timeout_ms", 0);
        transactionOptions.maximumBufferCharacters = integerOption("maximum_buffer_characters", 8192);
        transactionOptions.maximumDiagnosticLines = integerOption("maximum_diagnostic_lines", 40);
        lua_getfield(state, 2, "scope");
        if (!lua_isnil(state, -1)) {
            const QString scope = QString::fromUtf8(luaL_checkstring(state, -1));
            if (scope == QStringLiteral("line")) {
                transactionOptions.scope = ResponseMatchScope::Line;
            } else if (scope == QStringLiteral("buffer")) {
                transactionOptions.scope = ResponseMatchScope::Buffer;
            } else {
                lua_pop(state, 1);
                return luaL_error(state, "wait_regex scope must be 'line' or 'buffer'");
            }
        }
        lua_pop(state, 1);
    }

    if (transactionOptions.timeoutMs < 0 || transactionOptions.timeoutMs > 3600000) {
        return luaL_error(state, "wait_regex timeout_ms must be between 0 and 3600000");
    }
    for (ResponsePattern& pattern : patterns) pattern.options = regexOptions;
    std::unique_ptr<ResponseTransaction> transaction(new ResponseTransaction(
        engine->responseJournal_->sequence(), patterns, transactionOptions));
    if (transaction->result().reason == ResponseReason::InvalidPattern) {
        return luaL_error(state, "%s", transaction->result().error.toUtf8().constData());
    }
    transaction->activate(QDateTime::currentMSecsSinceEpoch());
    engine->responseTransaction_ = std::move(transaction);
    if (transactionOptions.timeoutMs > 0) {
        engine->responseTimer_->start(transactionOptions.timeoutMs);
    }
    } // every heap-owning local destroyed here; see LONGJMP CONTRACT above
    return lua_yield(state, 0);
}

int LuaEngine::workflowAcquire(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    size_t length = 0;
    const char* resource = luaL_checklstring(state, 1, &length);
    const qint64 ttlMs = workflowTtl(state, 2, "ttl_ms", 15000);
    pushWorkflowLeaseResult(
        state, engine->workflowClient_->acquire(
            QString::fromUtf8(resource, static_cast<int>(length)), ttlMs));
    return 1;
}

int LuaEngine::workflowOnline(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    size_t length = 0;
    const char* character = luaL_checklstring(state, 1, &length);
    lua_pushboolean(state, engine->workflowClient_->characterOnline(
        QString::fromUtf8(character, static_cast<int>(length))));
    return 1;
}

int LuaEngine::workflowRenew(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 fencingToken = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 ttlMs = workflowTtl(state, 2, "ttl_ms", 15000);
    const bool renewed = engine->workflowClient_->renew(fencingToken, ttlMs);
    pushWorkflowStatus(state, renewed ? QStringLiteral("renewed")
                                      : QStringLiteral("stale_lease"),
                       "renewed", renewed);
    setLuaInteger(state, "fencing_token", fencingToken);
    return 1;
}

int LuaEngine::workflowRelease(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 fencingToken = static_cast<qint64>(luaL_checkinteger(state, 1));
    const bool released = engine->workflowClient_->release(fencingToken);
    pushWorkflowStatus(state, released ? QStringLiteral("released")
                                       : QStringLiteral("stale_lease"),
                       "released", released);
    setLuaInteger(state, "fencing_token", fencingToken);
    return 1;
}

int LuaEngine::workflowWait(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    size_t length = 0;
    const char* resource = luaL_checklstring(state, 1, &length);
    const qint64 leaseTtlMs = workflowTtl(
        state, 2, "lease_ttl_ms", 15000);
    const qint64 timeoutMs = workflowTtl(state, 2, "timeout_ms", 15000);
    QString error;
    const qint64 waitId = engine->workflowClient_->waitForLease(
        QString::fromUtf8(resource, static_cast<int>(length)), leaseTtlMs,
        timeoutMs, &error);
    if (waitId == 0) {
        pushWorkflowStatus(
            state, error.contains(QStringLiteral("capacity"))
                ? QStringLiteral("capacity") : QStringLiteral("invalid_request"));
        setLuaString(state, "error", error);
        return 1;
    }

    engine->workflowLeaseWaitId_ = waitId;
    WorkflowLeaseWaitResult immediate;
    if (engine->workflowClient_->takeWaitResult(waitId, &immediate)) {
        engine->workflowLeaseWaitId_ = 0;
        pushWorkflowWaitResult(state, immediate);
        return 1;
    }
    return lua_yield(state, 0);
}

int LuaEngine::workflowHandoff(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 fencingToken = static_cast<qint64>(luaL_checkinteger(state, 1));
    size_t length = 0;
    const char* target = luaL_checklstring(state, 2, &length);
    const qint64 requestTtlMs = workflowTtl(
        state, 3, "request_ttl_ms", 15000);
    pushWorkflowHandoffResult(
        state, engine->workflowClient_->requestHandoff(
            fencingToken,
            QString::fromUtf8(target, static_cast<int>(length)),
            requestTtlMs));
    return 1;
}

int LuaEngine::workflowIncoming(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const QList<WorkflowHandoff> handoffs =
        engine->workflowClient_->pendingHandoffs();
    lua_createtable(state, handoffs.size(), 0);
    for (int index = 0; index < handoffs.size(); ++index) {
        pushWorkflowHandoff(state, handoffs.at(index));
        lua_rawseti(state, -2, index + 1);
    }
    return 1;
}

int LuaEngine::workflowNextHandoff(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 timeoutMs = workflowTtl(state, 1, "timeout_ms", 15000);
    const QList<WorkflowHandoff> handoffs =
        engine->workflowClient_->pendingHandoffs();
    if (!handoffs.isEmpty()) {
        pushWorkflowHandoff(state, handoffs.first());
        return 1;
    }
    engine->waitingForWorkflowHandoff_ = true;
    engine->waitTimer_->start(static_cast<int>(timeoutMs));
    return lua_yield(state, 0);
}

int LuaEngine::workflowAcknowledge(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 handoffId = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 leaseTtlMs = workflowTtl(
        state, 2, "lease_ttl_ms", 15000);
    pushWorkflowHandoffResult(
        state, engine->workflowClient_->acknowledgeHandoff(
            handoffId, leaseTtlMs));
    return 1;
}

int LuaEngine::workflowCancel(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 handoffId = static_cast<qint64>(luaL_checkinteger(state, 1));
    pushWorkflowHandoffResult(
        state, engine->workflowClient_->cancelHandoff(handoffId));
    return 1;
}

int LuaEngine::workflowResult(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 handoffId = static_cast<qint64>(luaL_checkinteger(state, 1));
    WorkflowHandoffResult result;
    if (!engine->workflowClient_->handoffResult(handoffId, &result)) {
        lua_pushnil(state);
        return 1;
    }
    pushWorkflowHandoffResult(state, result);
    return 1;
}

int LuaEngine::workflowWaitResult(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 handoffId = static_cast<qint64>(luaL_checkinteger(state, 1));
    const qint64 timeoutMs = workflowTtl(state, 2, "timeout_ms", 15000);
    WorkflowHandoffResult result;
    if (engine->workflowClient_->handoffResult(handoffId, &result)) {
        pushWorkflowHandoffResult(state, result);
        return 1;
    }
    engine->workflowHandoffResultId_ = handoffId;
    engine->waitTimer_->start(static_cast<int>(timeoutMs));
    return lua_yield(state, 0);
}

int LuaEngine::workflowSend(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    size_t targetLength = 0;
    size_t textLength = 0;
    const char* target = luaL_checklstring(state, 1, &targetLength);
    const char* text = luaL_checklstring(state, 2, &textLength);
    const qint64 ttlMs = workflowTtl(state, 3, "ttl_ms", 15000);
    // options.script: deliver to the target's running script of that name
    // (its mailbox), not to whichever script started last.
    QString targetScript;
    if (lua_istable(state, 3)) {
        lua_getfield(state, 3, "script");
        if (lua_isstring(state, -1)) {
            size_t scriptLength = 0;
            const char* script = lua_tolstring(state, -1, &scriptLength);
            targetScript = QString::fromUtf8(
                script, static_cast<int>(scriptLength)).trimmed();
        }
        lua_pop(state, 1);
    }
    if (!targetScript.isEmpty()) {
        pushWorkflowMessageSendResult(
            state, engine->workflowClient_->sendMessageToScript(
                QString::fromUtf8(target, static_cast<int>(targetLength)),
                targetScript,
                QString::fromUtf8(text, static_cast<int>(textLength)), ttlMs));
        return 1;
    }
    pushWorkflowMessageSendResult(
        state, engine->workflowClient_->sendMessage(
            QString::fromUtf8(target, static_cast<int>(targetLength)),
            QString::fromUtf8(text, static_cast<int>(textLength)), ttlMs));
    return 1;
}

int LuaEngine::workflowReceive(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const qint64 timeoutMs = workflowTtl(state, 1, "timeout_ms", 15000);
    WorkflowMessage message;
    if (engine->workflowClient_->takeNextMessage(&message)) {
        pushWorkflowMessage(state, message);
        return 1;
    }
    engine->waitingForWorkflowMessage_ = true;
    engine->waitTimer_->start(static_cast<int>(timeoutMs));
    return lua_yield(state, 0);
}

int LuaEngine::workflowDrain(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->workflowClient_ == nullptr)
        return luaL_error(state, "dr.workflow requires a runtime workflow client");
    const QList<WorkflowMessage> messages =
        engine->workflowClient_->takeAllMessages();
    lua_createtable(state, messages.size(), 0);
    for (int index = 0; index < messages.size(); ++index) {
        pushWorkflowMessage(state, messages.at(index));
        lua_rawseti(state, -2, index + 1);
    }
    return 1;
}

int LuaEngine::taskBegin(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");

    size_t nameLength = 0;
    const char* name = luaL_checklstring(state, 1, &nameLength);
    CooperativeTaskPolicy policy = CooperativeTaskPolicy::FinishCurrent;
    if (!lua_isnoneornil(state, 2)) {
        luaL_checktype(state, 2, LUA_TTABLE);
        lua_getfield(state, 2, "after_interrupt");
        if (!lua_isnil(state, -1)) {
            size_t policyLength = 0;
            const char* policyText = luaL_checklstring(state, -1, &policyLength);
            if (!cooperativeTaskPolicyFromName(
                    QString::fromUtf8(policyText, static_cast<int>(policyLength)),
                    &policy)) {
                return luaL_error(
                    state,
                    "after_interrupt must be finish_current, resume, restart, or advance");
            }
        }
        lua_pop(state, 1);
    }

    QString error;
    const qint64 taskId = engine->cooperativeTasks_->begin(
        engine->commandOwner_,
        QString::fromUtf8(name, static_cast<int>(nameLength)), policy,
        QDateTime::currentMSecsSinceEpoch(), &error);
    if (taskId == 0)
        return luaL_error(state, "%s", error.toUtf8().constData());
    pushCooperativeTaskRecord(state, engine->cooperativeTasks_->record(taskId));
    return 1;
}

int LuaEngine::taskRequestInterrupt(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");
    const qint64 taskId = static_cast<qint64>(luaL_checkinteger(state, 1));
    size_t reasonLength = 0;
    const char* reason = luaL_checklstring(state, 2, &reasonLength);
    QString error;
    if (!engine->cooperativeTasks_->requestInterrupt(
            engine->commandOwner_, taskId,
            QString::fromUtf8(reason, static_cast<int>(reasonLength)),
            QDateTime::currentMSecsSinceEpoch(), &error)) {
        return luaL_error(state, "%s", error.toUtf8().constData());
    }
    pushCooperativeTaskRecord(state, engine->cooperativeTasks_->record(taskId));
    return 1;
}

int LuaEngine::taskCheckpoint(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");
    const qint64 taskId = static_cast<qint64>(luaL_checkinteger(state, 1));
    size_t checkpointLength = 0;
    const char* checkpointName = luaL_checklstring(state, 2, &checkpointLength);
    const CooperativeCheckpointResult result =
        engine->cooperativeTasks_->checkpoint(
            engine->commandOwner_, taskId,
            QString::fromUtf8(checkpointName,
                              static_cast<int>(checkpointLength)),
            QDateTime::currentMSecsSinceEpoch());
    if (!result.accepted)
        return luaL_error(state, "invalid cooperative task checkpoint");
    pushCooperativeCheckpointResult(state, result);
    return 1;
}

int LuaEngine::taskResume(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");
    const qint64 taskId = static_cast<qint64>(luaL_checkinteger(state, 1));
    QString error;
    if (!engine->cooperativeTasks_->resume(
            engine->commandOwner_, taskId,
            QDateTime::currentMSecsSinceEpoch(), &error)) {
        return luaL_error(state, "%s", error.toUtf8().constData());
    }
    pushCooperativeTaskRecord(state, engine->cooperativeTasks_->record(taskId));
    return 1;
}

int LuaEngine::taskFinish(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");
    const qint64 taskId = static_cast<qint64>(luaL_checkinteger(state, 1));
    const bool success = lua_isnoneornil(state, 2) || lua_toboolean(state, 2);
    QString error;
    if (!lua_isnoneornil(state, 3)) {
        size_t errorLength = 0;
        const char* errorText = luaL_checklstring(state, 3, &errorLength);
        error = QString::fromUtf8(errorText, static_cast<int>(errorLength));
    }
    if (!engine->cooperativeTasks_->complete(
            engine->commandOwner_, taskId, success, error,
            QDateTime::currentMSecsSinceEpoch())) {
        return luaL_error(state, "cooperative task could not be finished");
    }
    pushCooperativeTaskRecord(state, engine->cooperativeTasks_->record(taskId));
    return 1;
}

int LuaEngine::taskCurrent(lua_State* state) {
    LuaEngine* engine = static_cast<LuaEngine*>(
        lua_touserdata(state, lua_upvalueindex(1)));
    if (engine->cooperativeTasks_ == nullptr)
        return luaL_error(state, "dr.task requires an engine task orchestrator");
    const CooperativeTaskRecord record =
        engine->cooperativeTasks_->current(engine->commandOwner_);
    if (record.id == 0) {
        lua_pushnil(state);
        return 1;
    }
    pushCooperativeTaskRecord(state, record);
    return 1;
}

bool LuaEngine::offerTypedInput(const QString& line) {
    if (!waitingForInput_ || coroutine_ == nullptr
        || lua_status(coroutine_) != LUA_YIELD)
        return false;
    const NativeMatchResult match =
        matcher_.match(inputClaimPattern_, line.trimmed(), false);
    waitingForInput_ = false;
    inputClaimPattern_.clear();
    waitTimer_->stop();
    if (match.valid && match.matched) {
        const QByteArray value = line.trimmed().toUtf8();
        lua_pushlstring(coroutine_, value.constData(),
                        static_cast<size_t>(value.size()));
        resume(nullptr, 1);
        return true;
    }
    // A non-answer releases the claim; the script learns why and the
    // line continues to the game.
    lua_pushnil(coroutine_);
    lua_pushliteral(coroutine_, "released");
    resume(nullptr, 2);
    return false;
}

void LuaEngine::notifyPrompt() {
    // A successful script that has sent game commands remains alive until a
    // response boundary arrives after its final command was dispatched.  The
    // check runs before coroutine resumption so a command completed by this
    // prompt cannot also consume the same (possibly stale) prompt as its
    // lifecycle boundary.
    if (responseJournal_ == &ownedResponseJournal_) {
        responseJournal_->appendPrompt(QDateTime::currentMSecsSinceEpoch());
    }
    if (finishingAfterCommand_ && finalCommandBoundarySeen()) {
        completeLifecycle();
        return;
    }
    if (coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD) {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    responseWatches_.evaluateAll(*responseJournal_, nowMs);
    if (evaluateResponseTransaction(nowMs)) {
        return;
    }

    if (waitingForPrompt_) {
        waitingForPrompt_ = false;
        resume(nullptr);
    } else if (waitingForInventory_) {
        // Some commands return a plain-text inventory response without the
        // structured updateInventory signal. The prompt still marks the
        // response boundary, so do not leave the script suspended forever.
        waitingForInventory_ = false;
        resume(nullptr);
    } else if (waitingForContainer_) {
        // Apply the same response-boundary fallback to container commands.
        waitingForContainer_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyText(QByteArray text, bool prompt) {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (responseJournal_ == &ownedResponseJournal_) {
        responseJournal_->appendRenderedText(QString::fromUtf8(text), true, nowMs);
        if (prompt) responseJournal_->appendPrompt(nowMs);
    }
    responseWatches_.evaluateAll(*responseJournal_, nowMs);
    if (evaluateResponseTransaction(nowMs)) {
        return;
    }
    if ((waitingForText_.isEmpty() && waitingForRegex_.isEmpty()) || coroutine_ == nullptr ||
        lua_status(coroutine_) != LUA_YIELD) {
        return;
    }

    textWaitBuffer_ += QString::fromUtf8(text);
    constexpr int maxTextWaitBuffer = 8192;
    if (textWaitBuffer_.size() > maxTextWaitBuffer) {
        textWaitBuffer_.remove(0, textWaitBuffer_.size() - maxTextWaitBuffer);
    }

    const bool textMatched = !waitingForText_.isEmpty() &&
                             textWaitBuffer_.contains(waitingForText_, Qt::CaseInsensitive);
    bool regexMatched = false;
    if (!waitingForRegex_.isEmpty()) {
        const NativeMatchResult result = matcher_.match(
            waitingForRegex_, textWaitBuffer_, waitingForRegexCaseInsensitive_);
        regexMatched = result.valid && result.matched;
    }
    if (textMatched || regexMatched) {
        waitingForText_.clear();
        waitingForRegex_.clear();
        waitingForRegexCaseInsensitive_ = false;
        textWaitBuffer_.clear();
        resume(nullptr);
    }
}

void LuaEngine::notifyCastRoundtime(int milliseconds) {
    if (waitingForCastRoundtime_ && milliseconds <= 0 && coroutine_ != nullptr &&
        lua_status(coroutine_) == LUA_YIELD) {
        waitingForCastRoundtime_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyRoom() {
    if (waitingForRoom_ && coroutine_ != nullptr && lua_status(coroutine_) == LUA_YIELD) {
        waitingForRoom_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyInventory() {
    if (waitingForInventory_ && coroutine_ != nullptr && lua_status(coroutine_) == LUA_YIELD) {
        waitingForInventory_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyContainer() {
    if (waitingForContainer_ && coroutine_ != nullptr && lua_status(coroutine_) == LUA_YIELD) {
        waitingForContainer_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyCombat(QString) {
    if (waitingForCombat_ && coroutine_ != nullptr && lua_status(coroutine_) == LUA_YIELD) {
        waitingForCombat_ = false;
        resume(nullptr);
    }
}

void LuaEngine::notifyVital(QString id, QString) {
    if (!waitingForVital_.isEmpty() && waitingForVital_ == id && coroutine_ != nullptr &&
        lua_status(coroutine_) == LUA_YIELD) {
        waitingForVital_.clear();
        resume(nullptr);
    }
}

void LuaEngine::notifyDisconnected() {
    if (responseJournal_ == &ownedResponseJournal_) {
        responseJournal_->appendDisconnected(QDateTime::currentMSecsSinceEpoch());
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    responseWatches_.evaluateAll(*responseJournal_, nowMs);
    evaluateResponseTransaction(nowMs);
    if (finishingAfterCommand_) completeLifecycle();
}

void LuaEngine::notifyCommandDispatched(const QString& owner) {
    if (owner != commandOwner_) return;
    if (pendingCommandDispatches_ > 0) --pendingCommandDispatches_;
    // The boundary is the first prompt after the command actually went
    // out, not after the script asked for it (a held dispatch must not be
    // satisfied by a prompt that arrived while it waited).
    lastCommandJournalSequence_ = responseJournal_->sequence();
    lastCommandBoundaryClosed_ = false;
}

void LuaEngine::noteCommandResponse(const ResponseTransactionResult& result) {
    lastCommandJournalSequence_ = result.endSequence;
    lastCommandBoundaryClosed_ = result.reason == ResponseReason::Prompt;
}

void LuaEngine::notifyCommandResponseFinished(qint64 transactionId) {
    if (transactionId != commandResponseTransactionId_
            || commandResponseOwner_ == nullptr || coroutine_ == nullptr
            || lua_status(coroutine_) != LUA_YIELD) {
        return;
    }

    ResponseTransactionResult result;
    if (!commandResponseOwner_->takeResponseTransactionResult(transactionId, &result)) return;
    commandResponseTransactionId_ = 0;
    noteCommandResponse(result);
    pushResponseResult(coroutine_, result);
    resume(nullptr, 1);
}

void LuaEngine::notifyWorkflowWaitCompleted(qint64 waitId) {
    if (waitId != workflowLeaseWaitId_ || workflowClient_ == nullptr
            || coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD)
        return;
    WorkflowLeaseWaitResult result;
    if (!workflowClient_->takeWaitResult(waitId, &result)) return;
    workflowLeaseWaitId_ = 0;
    pushWorkflowWaitResult(coroutine_, result);
    resume(nullptr, 1);
}

void LuaEngine::notifyWorkflowHandoffRequested(qint64) {
    if (!waitingForWorkflowHandoff_ || workflowClient_ == nullptr
            || coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD)
        return;
    const QList<WorkflowHandoff> handoffs = workflowClient_->pendingHandoffs();
    if (handoffs.isEmpty()) return;
    waitTimer_->stop();
    waitingForWorkflowHandoff_ = false;
    pushWorkflowHandoff(coroutine_, handoffs.first());
    resume(nullptr, 1);
}

void LuaEngine::notifyWorkflowHandoffCompleted(qint64 handoffId) {
    if (handoffId != workflowHandoffResultId_ || workflowClient_ == nullptr
            || coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD)
        return;
    WorkflowHandoffResult result;
    if (!workflowClient_->handoffResult(handoffId, &result)) return;
    waitTimer_->stop();
    workflowHandoffResultId_ = 0;
    pushWorkflowHandoffResult(coroutine_, result);
    resume(nullptr, 1);
}

void LuaEngine::notifyWorkflowMessageAvailable(qint64) {
    if (!waitingForWorkflowMessage_ || workflowClient_ == nullptr
            || coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD)
        return;
    WorkflowMessage message;
    if (!workflowClient_->takeNextMessage(&message)) return;
    waitTimer_->stop();
    waitingForWorkflowMessage_ = false;
    pushWorkflowMessage(coroutine_, message);
    resume(nullptr, 1);
}

void LuaEngine::clearTimedWaitState() {
    if (waitTimer_ != nullptr) waitTimer_->stop();
    waitingForTimer_ = false;
    waitingForInput_ = false;
    inputClaimPattern_.clear();
    workflowLeaseWaitId_ = 0;
    waitingForWorkflowHandoff_ = false;
    workflowHandoffResultId_ = 0;
    waitingForWorkflowMessage_ = false;
}

void LuaEngine::stop() {
    if (finishingAfterCommand_) {
        lifecycleExplicitStop_ = true;
        lifecycleSuccess_ = false;
        lifecycleError_.clear();
        completeLifecycle();
        return;
    }
    // A second stop while cooperative cleanup is running is a hard cancel.
    // This gives the UI and shutdown paths a deterministic escape hatch.
    if (runningStopHooks_) {
        cancelCommandResponseTransaction();
        clearTimedWaitState();
        clearResponseTransaction();
        if (coroutine_ != nullptr) destroyCoroutine();
        if (currentStopHookReference_ != LUA_NOREF)
            luaL_unref(lua_, LUA_REGISTRYINDEX, currentStopHookReference_);
        currentStopHookReference_ = LUA_NOREF;
        clearStopHooks();
        runningStopHooks_ = false;
        lifecycleExplicitStop_ = true;
        lifecycleSuccess_ = false;
        lifecycleError_.clear();
        finishLifecycle();
        return;
    }
    cancelCommandResponseTransaction();
    clearTimedWaitState();
    responseWatches_.clear();
    if (coroutine_ == nullptr) {
        clearStopHooks();
        return;
    }
    destroyCoroutine();
    waitingForPrompt_ = false;
    waitingForRoundtime_ = false;
    waitingForCastRoundtime_ = false;
    waitingForRoom_ = false;
    waitingForInventory_ = false;
    waitingForContainer_ = false;
    waitingForCombat_ = false;
    waitingForVital_.clear();
    waitingForText_.clear();
    waitingForRegex_.clear();
    waitingForRegexCaseInsensitive_ = false;
    textWaitBuffer_.clear();
    clearResponseTransaction();
    startStopHooks(true, false, QString());
}

bool LuaEngine::resume(QString* error, int argumentCount) {
    if (coroutine_ == nullptr) return false;
    const bool stopHook = runningStopHooks_;
    executionGuard_.beginSlice(coroutine_);
    int resultCount = 0;
    const int status = lua_resume(coroutine_, nullptr, argumentCount, &resultCount);
    const bool preempted = executionGuard_.preempted();
    const qint64 preemptedAtMs = executionGuard_.preemptedAtMs();
    const QString preemptedTraceback = executionGuard_.preemptedTraceback();
    executionGuard_.clear(coroutine_);
    if (executionGuard_.warningPending()) {
        // First slow slice of this run: a warning, never a stop. The
        // ***WARNING*** marker is what the Account Board lists.
        QStringList frames;
        const QStringList lines = executionGuard_.warningTraceback()
            .split(QLatin1Char('\n'), QString::SkipEmptyParts);
        for (const QString& line : lines) {
            const QString frame = line.trimmed();
            if (frame.isEmpty() || frame == QLatin1String("stack traceback:"))
                continue;
            frames << frame;
            if (frames.size() == 3) break;
        }
        emit scriptOutput(QStringLiteral(
            "***WARNING*** script worked %1 ms without pausing (limit %2 ms); "
            "it keeps running, a second time this run stops it. At: %3")
            .arg(executionGuard_.warningAtMs())
            .arg(executionGuard_.maximumSliceMs())
            .arg(frames.isEmpty() ? QStringLiteral("unknown")
                                  : frames.join(QStringLiteral(" < "))));
        executionGuard_.takeWarning();
    }
    if (status == LUA_YIELD && !preempted) {
        return true;
    }

    QString runtimeError;
    if (preempted) {
        runtimeError = QStringLiteral(
            "lua execution slice exceeded %1 ms without yielding (observed %2 ms of work; second slow slice this run)")
            .arg(executionGuard_.maximumSliceMs())
            .arg(preemptedAtMs);
        if (!preemptedTraceback.isEmpty())
            runtimeError += QLatin1Char('\n') + preemptedTraceback;
        setError(error, runtimeError);
    } else if (status != LUA_OK) {
        runtimeError = QString::fromUtf8(lua_tostring(coroutine_, -1));
        setError(error, runtimeError);
    }

    lua_settop(coroutine_, 0);
    waitingForPrompt_ = false;
    waitingForRoundtime_ = false;
    waitingForRoom_ = false;
    waitingForInventory_ = false;
    waitingForContainer_ = false;
    waitingForCombat_ = false;
    waitingForVital_.clear();
    waitingForText_.clear();
    waitingForRegex_.clear();
    waitingForRegexCaseInsensitive_ = false;
    textWaitBuffer_.clear();
    clearResponseTransaction();
    clearTimedWaitState();
    cancelCommandResponseTransaction();
    responseWatches_.clear();
    destroyCoroutine();
    const bool success = status == LUA_OK && !preempted;
    if (stopHook) {
        if (!success) {
            emit scriptOutput(QStringLiteral("on_stop hook failed: %1")
                                  .arg(runtimeError));
        }
        if (currentStopHookReference_ != LUA_NOREF)
            luaL_unref(lua_, LUA_REGISTRYINDEX, currentStopHookReference_);
        currentStopHookReference_ = LUA_NOREF;
        if (preempted) {
            emit scriptOutput(QStringLiteral(
                "on_stop hook exceeded its execution slice; remaining "
                "hooks skipped"));
            clearStopHooks();
        }
        startNextStopHook();
        return success;
    }
    startStopHooks(false, success, runtimeError);
    return success;
}

bool LuaEngine::evaluateResponseTransaction(qint64 nowMs) {
    if (!responseTransaction_ || coroutine_ == nullptr || lua_status(coroutine_) != LUA_YIELD) {
        return false;
    }
    const ResponseTransactionResult result = responseTransaction_->evaluate(*responseJournal_, nowMs);
    if (!result.complete()) return false;

    responseTimer_->stop();
    responseTransaction_.reset();
    noteCommandResponse(result);
    pushResponseResult(coroutine_, result);
    resume(nullptr, 1);
    return true;
}

void LuaEngine::pushResponseResult(lua_State* state, const ResponseTransactionResult& result) {
    auto setString = [state](const char* key, const QString& value) {
        const QByteArray utf8 = value.toUtf8();
        lua_pushlstring(state, utf8.constData(), static_cast<size_t>(utf8.size()));
        lua_setfield(state, -2, key);
    };
    QString reason = QStringLiteral("pending");
    switch (result.reason) {
    case ResponseReason::Set: reason = QStringLiteral("set"); break;
    case ResponseReason::Match: reason = QStringLiteral("match"); break;
    case ResponseReason::Prompt: reason = QStringLiteral("prompt"); break;
    case ResponseReason::Room: reason = QStringLiteral("room"); break;
    case ResponseReason::Disconnected: reason = QStringLiteral("disconnected"); break;
    case ResponseReason::DataLoss: reason = QStringLiteral("data_loss"); break;
    case ResponseReason::Blocked: reason = QStringLiteral("blocked"); break;
    case ResponseReason::Timeout: reason = QStringLiteral("timeout"); break;
    case ResponseReason::RegexError: reason = QStringLiteral("regex_error"); break;
    case ResponseReason::InvalidPattern: reason = QStringLiteral("invalid_pattern"); break;
    case ResponseReason::Pending: break;
    }

    lua_newtable(state);
    setString("reason", reason);
    setString("text", result.input);
    setString("match", result.matchedText);
    setString("error", result.error);
    setString("regex_failure", nativeMatchFailureName(result.regexFailure));
    setString("command", result.commandText);
    setString("command_owner", result.commandOwner);
    QString commandSource = QStringLiteral("unknown");
    switch (static_cast<CommandSource>(result.commandSource)) {
    case CommandSource::Manual: commandSource = QStringLiteral("manual"); break;
    case CommandSource::Script: commandSource = QStringLiteral("script"); break;
    case CommandSource::Control: commandSource = QStringLiteral("control"); break;
    }
    setString("command_source", commandSource);
    lua_pushinteger(state, result.transactionId);
    lua_setfield(state, -2, "transaction_id");
    lua_pushinteger(state, result.commandId);
    lua_setfield(state, -2, "command_id");
    lua_pushinteger(state, result.commandSource);
    lua_setfield(state, -2, "command_source_id");
    lua_pushinteger(state, result.submissionSequence);
    lua_setfield(state, -2, "submission_sequence");
    lua_pushinteger(state, result.dispatchSequence);
    lua_setfield(state, -2, "dispatch_sequence");
    lua_pushinteger(state, result.ingressFenceSequence);
    lua_setfield(state, -2, "ingress_fence_sequence");
    lua_pushinteger(state, result.dispatchTimestampMs);
    lua_setfield(state, -2, "dispatch_timestamp_ms");
    if (result.patternIndex >= 0) {
        lua_pushinteger(state, result.patternIndex + 1);
        lua_setfield(state, -2, "pattern_index");
    }
    lua_pushinteger(state, result.startSequence);
    lua_setfield(state, -2, "start_sequence");
    lua_pushinteger(state, result.endSequence);
    lua_setfield(state, -2, "end_sequence");
    lua_pushboolean(state, result.diagnosticsTruncated);
    lua_setfield(state, -2, "diagnostics_truncated");

    lua_newtable(state);
    for (int index = 0; index < result.captures.size(); ++index) {
        if (result.captureMatched.value(index)) {
            const QByteArray value = result.captures.at(index).toUtf8();
            lua_pushlstring(state, value.constData(), static_cast<size_t>(value.size()));
        } else {
            lua_pushboolean(state, false);
        }
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "captures");

    lua_newtable(state);
    for (auto iterator = result.namedCaptures.constBegin(); iterator != result.namedCaptures.constEnd(); ++iterator) {
        const QByteArray value = iterator.value().toUtf8();
        lua_pushlstring(state, value.constData(), static_cast<size_t>(value.size()));
        lua_setfield(state, -2, iterator.key().toUtf8().constData());
    }
    lua_setfield(state, -2, "named");

    lua_newtable(state);
    for (int index = 0; index < result.diagnosticLines.size(); ++index) {
        const QByteArray value = result.diagnosticLines.at(index).toUtf8();
        lua_pushlstring(state, value.constData(), static_cast<size_t>(value.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "lines");
}

void LuaEngine::pushHistoryResult(lua_State* state, const ResponseHistoryResult& result) {
    QString reason = QStringLiteral("complete");
    switch (result.reason) {
    case ResponseHistoryReason::Complete: break;
    case ResponseHistoryReason::DataLoss: reason = QStringLiteral("data_loss"); break;
    case ResponseHistoryReason::RegexError: reason = QStringLiteral("regex_error"); break;
    case ResponseHistoryReason::InvalidPattern: reason = QStringLiteral("invalid_pattern"); break;
    case ResponseHistoryReason::InvalidRequest: reason = QStringLiteral("invalid_request"); break;
    }

    lua_newtable(state);
    setLuaString(state, "reason", reason);
    setLuaString(state, "error", result.error);
    setLuaString(state, "regex_failure", nativeMatchFailureName(result.regexFailure));
    setLuaInteger(state, "maximum_lines", result.maximumLines);
    setLuaInteger(state, "available_line_count", result.availableLineCount);
    setLuaInteger(state, "scanned_line_count", result.scannedLineCount);
    setLuaInteger(state, "discarded_text_through_sequence",
                  result.discardedTextThroughSequence);
    setLuaInteger(state, "start_sequence", result.startSequence);
    setLuaInteger(state, "end_sequence", result.endSequence);
    lua_pushboolean(state, result.retentionTruncated);
    lua_setfield(state, -2, "retention_truncated");
    if (result.patternIndex >= 0) {
        lua_pushinteger(state, result.patternIndex + 1);
        lua_setfield(state, -2, "pattern_index");
    }

    lua_newtable(state);
    for (int index = 0; index < result.lines.size(); ++index) {
        const QByteArray line = result.lines.at(index).toUtf8();
        lua_pushlstring(state, line.constData(), static_cast<size_t>(line.size()));
        lua_rawseti(state, -2, index + 1);
    }
    lua_setfield(state, -2, "lines");
}

void LuaEngine::clearResponseTransaction() {
    if (responseTimer_) responseTimer_->stop();
    responseTransaction_.reset();
}

void LuaEngine::cancelCommandResponseTransaction() {
    if (commandResponseTransactionId_ == 0) return;
    if (commandResponseOwner_ != nullptr) {
        commandResponseOwner_->cancelResponseTransaction(commandResponseTransactionId_);
    }
    commandResponseTransactionId_ = 0;
}

void LuaEngine::installCapabilityPolicy() {
    const auto clearFields = [this](const char* tableName,
                                    std::initializer_list<const char*> fields) {
        lua_getglobal(lua_, tableName);
        if (lua_istable(lua_, -1)) {
            for (const char* field : fields) {
                lua_pushnil(lua_);
                lua_setfield(lua_, -2, field);
            }
        }
        lua_pop(lua_, 1);
    };

    const auto wrapField = [this](const char* tableName, const char* field,
                                  lua_CFunction wrapper) {
        lua_getglobal(lua_, tableName);
        if (lua_istable(lua_, -1)) {
            lua_getfield(lua_, -1, field);
            if (lua_isfunction(lua_, -1)) {
                lua_pushcclosure(lua_, wrapper, 1);
                lua_setfield(lua_, -2, field);
            } else {
                lua_pop(lua_, 1);
            }
        }
        lua_pop(lua_, 1);
    };
    const auto wrapGlobal = [this](const char* name, lua_CFunction wrapper) {
        lua_getglobal(lua_, name);
        if (lua_isfunction(lua_, -1)) {
            lua_pushcclosure(lua_, wrapper, 1);
            lua_setglobal(lua_, name);
        } else {
            lua_pop(lua_, 1);
        }
    };

    // Process control and stdin reads can block or terminate the shared host
    // outside the instruction hook. Ordinary local-file compatibility stays
    // available through wrappers that reject network, device, and reparse paths
    // before the C runtime can enter an uninterruptible filesystem call.
    clearFields("os", {"execute", "exit"});
    clearFields("io", {"popen", "read", "lines", "input", "stdin"});
    // Hook control can disable the engine-owned execution deadline. Upvalue
    // access can recover or replace the original C functions stored behind the
    // capability wrappers. Neither surface is used by the audited script
    // corpus, so remove it while retaining ordinary traceback/introspection.
    clearFields("debug", {"debug", "gethook", "sethook", "getupvalue",
                          "setupvalue", "upvalueid", "upvaluejoin"});
    wrapField("io", "open", &guardedIoOpen);
    wrapField("io", "output", &guardedIoOutput);
    wrapField("os", "remove", &guardedOsRemove);
    wrapField("os", "rename", &guardedOsRename);
    wrapField("string", "find", &guardedStringFind);
    wrapField("string", "match", &guardedStringMatch);
    wrapField("string", "gmatch", &guardedStringGmatch);
    wrapField("string", "gsub", &guardedStringGsub);
    wrapField("table", "sort", &guardedTableSort);
    wrapGlobal("loadfile", &guardedLoadFile);
    wrapGlobal("dofile", &guardedDoFile);

    lua_getglobal(lua_, "package");
    if (lua_istable(lua_, -1)) {
        lua_pushnil(lua_);
        lua_setfield(lua_, -2, "loadlib");
        lua_pushliteral(lua_, "");
        lua_setfield(lua_, -2, "cpath");
        lua_getfield(lua_, -1, "searchpath");
        if (lua_isfunction(lua_, -1)) {
            lua_pushcclosure(lua_, &guardedPackageSearchPath, 1);
            lua_setfield(lua_, -2, "searchpath");
        } else {
            lua_pop(lua_, 1);
        }
        lua_getfield(lua_, -1, "searchers");
        if (lua_istable(lua_, -1)) {
            lua_getfield(lua_, -2, "searchpath");
            lua_getglobal(lua_, "loadfile");
            lua_pushcclosure(lua_, &guardedLuaFileSearcher, 2);
            lua_rawseti(lua_, -2, 2);
            lua_pushnil(lua_);
            lua_rawseti(lua_, -2, 3);
            lua_pushnil(lua_);
            lua_rawseti(lua_, -2, 4);
        }
        lua_pop(lua_, 1);
    }
    lua_pop(lua_, 1);
}

void LuaEngine::installApi() {
    lua_newtable(lua_);

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::send, 1);
    lua_setfield(lua_, -2, "send");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::acquireLease, 1);
    lua_setfield(lua_, -2, "acquire_lease");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::renewLease, 1);
    lua_setfield(lua_, -2, "renew_lease");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::releaseLease, 1);
    lua_setfield(lua_, -2, "release_lease");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::command, 1);
    lua_setfield(lua_, -2, "command");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::history, 1);
    lua_setfield(lua_, -2, "history");

    configurationModule_->install(lua_, -1);
    gameDataModule_->install(lua_, -1);
    profitModule_->install(lua_, -1);
    travelModule_->install(lua_, -1);

    lua_newtable(lua_);

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::watchAdd, 1);
    lua_setfield(lua_, -2, "add");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::watchGet, 1);
    lua_setfield(lua_, -2, "get");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::watchReset, 1);
    lua_setfield(lua_, -2, "reset");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::watchSet, 1);
    lua_setfield(lua_, -2, "set");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::watchRemove, 1);
    lua_setfield(lua_, -2, "remove");

    lua_setfield(lua_, -2, "watch");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::log, 1);
    lua_setfield(lua_, -2, "log");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::connected, 1);
    lua_setfield(lua_, -2, "connected");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::pending, 1);
    lua_setfield(lua_, -2, "pending");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::stateSnapshot, 1);
    lua_setfield(lua_, -2, "state");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::fieldValue, 1);
    lua_setfield(lua_, -2, "field");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::schemaSnapshot, 1);
    lua_setfield(lua_, -2, "schema");

    lua_newtable(lua_);

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::skillsGet, 1);
    lua_setfield(lua_, -2, "get");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::skillsSnapshot, 1);
    lua_setfield(lua_, -2, "snapshot");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::skillsGains, 1);
    lua_setfield(lua_, -2, "gains");

    lua_setfield(lua_, -2, "skills");

    lua_newtable(lua_);
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::dataGet, 1);
    lua_setfield(lua_, -2, "get");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::dataKeys, 1);
    lua_setfield(lua_, -2, "keys");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::dataIndex, 1);
    lua_setfield(lua_, -2, "index");
    lua_setfield(lua_, -2, "data");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::vital, 1);
    lua_setfield(lua_, -2, "vital");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::status, 1);
    lua_setfield(lua_, -2, "status");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::hands, 1);
    lua_setfield(lua_, -2, "hands");

    lua_newtable(lua_);
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::varsGet, 1);
    lua_setfield(lua_, -2, "get");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::varsSet, 1);
    lua_setfield(lua_, -2, "set");
    lua_setfield(lua_, -2, "vars");

    lua_newtable(lua_);
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsStart, 1);
    lua_setfield(lua_, -2, "start");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsStartOn, 1);
    lua_setfield(lua_, -2, "start_on");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsStop, 1);
    lua_setfield(lua_, -2, "stop");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsList, 1);
    lua_setfield(lua_, -2, "list");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsNoKillAll, 1);
    lua_setfield(lua_, -2, "no_kill_all");
    // Lich hide_me equivalent: the calling script is omitted from the
    // user's `.list` unless `.list all` is typed. Display-only; lifecycle
    // commands still see the script.
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsHide, 1);
    lua_setfield(lua_, -2, "hide");
    lua_setfield(lua_, -2, "scripts");

    // Lich-compatible script declaration. Calling it toggles protection for
    // the current run; targeted kills and force-kill-all still stop it.
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::scriptsNoKillAll, 1);
    lua_setglobal(lua_, "no_kill_all");

    lua_newtable(lua_);
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::gearList, 1);
    lua_setfield(lua_, -2, "list");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::gearRules, 1);
    lua_setfield(lua_, -2, "rules");
    lua_setfield(lua_, -2, "gear");

    lua_newtable(lua_);
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::masterTrainConfiguration, 1);
    lua_setfield(lua_, -2, "configuration");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::masterTrainTakeControl, 1);
    lua_setfield(lua_, -2, "take_control");
    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::masterTrainReport, 1);
    lua_setfield(lua_, -2, "report");
    lua_setfield(lua_, -2, "master_train");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::onStop, 1);
    lua_setfield(lua_, -2, "on_stop");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::creatures, 1);
    lua_setfield(lua_, -2, "creatures");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::activeSpells, 1);
    lua_setfield(lua_, -2, "active_spells");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::preparedSpell, 1);
    lua_setfield(lua_, -2, "prepared_spell");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::knownAbilities, 1);
    lua_setfield(lua_, -2, "known_abilities");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::prepRemaining, 1);
    lua_setfield(lua_, -2, "prep_remaining");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::inventoryContains, 1);
    lua_setfield(lua_, -2, "inventory_contains");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::containerContains, 1);
    lua_setfield(lua_, -2, "container_contains");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::regexMatch, 1);
    lua_setfield(lua_, -2, "match");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::regexCaptures, 1);
    lua_setfield(lua_, -2, "captures");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::gracefulRequested, 1);
    lua_setfield(lua_, -2, "graceful_requested");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitMilliseconds, 1);
    lua_setfield(lua_, -2, "wait_ms");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitInput, 1);
    lua_setfield(lua_, -2, "wait_input");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitPrompt, 1);
    lua_setfield(lua_, -2, "wait_prompt");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitRoundtime, 1);
    lua_setfield(lua_, -2, "wait_roundtime");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::roundtimeRemaining, 1);
    lua_setfield(lua_, -2, "roundtime");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitCastRoundtime, 1);
    lua_setfield(lua_, -2, "wait_prep");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::character, 1);
    lua_setfield(lua_, -2, "character");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::charInfo, 1);
    lua_setfield(lua_, -2, "char_info");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::statusPublish, 1);
    lua_setfield(lua_, -2, "status_publish");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::statusClear, 1);
    lua_setfield(lua_, -2, "status_clear");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitRoom, 1);
    lua_setfield(lua_, -2, "wait_room");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitInventory, 1);
    lua_setfield(lua_, -2, "wait_inventory");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitContainer, 1);
    lua_setfield(lua_, -2, "wait_container");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitCombat, 1);
    lua_setfield(lua_, -2, "wait_combat");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitVital, 1);
    lua_setfield(lua_, -2, "wait_vital");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitText, 1);
    lua_setfield(lua_, -2, "wait_text");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::waitRegex, 1);
    lua_setfield(lua_, -2, "wait_regex");

    lua_newtable(lua_);

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskBegin, 1);
    lua_setfield(lua_, -2, "begin");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskRequestInterrupt, 1);
    lua_setfield(lua_, -2, "request_interrupt");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskCheckpoint, 1);
    lua_setfield(lua_, -2, "checkpoint");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskResume, 1);
    lua_setfield(lua_, -2, "resume");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskFinish, 1);
    lua_setfield(lua_, -2, "finish");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::taskCurrent, 1);
    lua_setfield(lua_, -2, "current");

    lua_setfield(lua_, -2, "task");

    lua_newtable(lua_);

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowAcquire, 1);
    lua_setfield(lua_, -2, "acquire");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowRenew, 1);
    lua_setfield(lua_, -2, "renew");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowRelease, 1);
    lua_setfield(lua_, -2, "release");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowWait, 1);
    lua_setfield(lua_, -2, "wait");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowHandoff, 1);
    lua_setfield(lua_, -2, "handoff");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowIncoming, 1);
    lua_setfield(lua_, -2, "incoming");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowNextHandoff, 1);
    lua_setfield(lua_, -2, "next_handoff");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowAcknowledge, 1);
    lua_setfield(lua_, -2, "ack");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowCancel, 1);
    lua_setfield(lua_, -2, "cancel");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowResult, 1);
    lua_setfield(lua_, -2, "result");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowWaitResult, 1);
    lua_setfield(lua_, -2, "wait_result");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowSend, 1);
    lua_setfield(lua_, -2, "send");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowReceive, 1);
    lua_setfield(lua_, -2, "receive");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowDrain, 1);
    lua_setfield(lua_, -2, "drain");

    lua_pushlightuserdata(lua_, this);
    lua_pushcclosure(lua_, &LuaEngine::workflowOnline, 1);
    lua_setfield(lua_, -2, "online");

    lua_setfield(lua_, -2, "workflow");

    lua_setglobal(lua_, "dr");
}

void LuaEngine::setError(QString* error, const QString& value) const {
    if (error != nullptr) {
        *error = value;
    }
}

} // namespace GrayEngine
