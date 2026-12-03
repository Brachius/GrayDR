#ifndef GRAYDR_ENGINE_LUAGAMEDATAMODULE_H
#define GRAYDR_ENGINE_LUAGAMEDATAMODULE_H

struct lua_State;

namespace GrayEngine {

class GameDataService;

// Storage-neutral adapter for the provisional bounded dr.game_data Lua table.
// It retains only a non-owning process-shared service pointer; query results
// are validated and materialized into the calling Lua state's bounded memory.
class LuaGameDataModule final {
public:
    void setService(GameDataService* service);
    void install(lua_State* state, int parentTableIndex);

private:
    static int spell(lua_State* state);
    static int findSpells(lua_State* state);
    static int findRecipes(lua_State* state);

    GameDataService* service_ = nullptr;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUAGAMEDATAMODULE_H
