#ifndef GRAYDR_ENGINE_LUACONFIGURATIONMODULE_H
#define GRAYDR_ENGINE_LUACONFIGURATIONMODULE_H

#include <QString>

struct lua_State;

namespace GrayEngine {

class ConfigurationService;

// Read-only, storage-neutral projection of one character's effective settings.
// It retains only a non-owning service pointer and one bounded scope identity.
class LuaConfigurationModule final {
public:
    static constexpr int MaximumFieldIdUtf8Bytes = 128;
    static constexpr int MaximumValueUtf8Bytes = 64 * 1024;
    static constexpr int MaximumValueDepth = 16;
    static constexpr int MaximumValueNodes = 8192;

    void setService(ConfigurationService* service, QString scopeId);
    void install(lua_State* state, int parentTableIndex);
    // Called at script start so a settings change saved by a separate
    // Configuration Studio process is visible to the new run. Never
    // called mid-run: a script keeps the values it started with.
    void refreshIfStale();

    // Named hunt layer (2026-09-08). The base scope is the character;
    // activating a hunt resolves every dr.settings.get through
    // "character:<id>/hunt:<hunt>" until deactivated. Per Lua engine, so
    // master-train's activities inherit it and other scripts do not.
    QString activeHunt() const { return huntId_; }
    QString effectiveScopeId() const;

private:
    static int get(lua_State* state);
    static int refresh(lua_State* state);
    static int activateHunt(lua_State* state);
    static int deactivateHunt(lua_State* state);
    static int activeHuntName(lua_State* state);
    static int huntNames(lua_State* state);
    static int fields(lua_State* state);
    QString characterId() const;

    ConfigurationService* service_ = nullptr;
    QString scopeId_;
    QString huntId_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUACONFIGURATIONMODULE_H
