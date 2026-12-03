#ifndef GRAYDR_ENGINE_LUAPROFITMODULE_H
#define GRAYDR_ENGINE_LUAPROFITMODULE_H

#include <QString>

#include <memory>

struct lua_State;

namespace GrayEngine {

class FinancialLedgerStore;

// Bounded Lua adapter for the profile-local financial ledger. Lua owns
// attribution policy and message interpretation; this module owns durable SQL.
class LuaProfitModule final {
public:
    LuaProfitModule();
    ~LuaProfitModule();
    void setDirectory(QString directory);
    void install(lua_State* state, int parentTableIndex);

private:
    static int addEvent(lua_State* state);
    static int identifierExists(lua_State* state);
    static int nextPouchIdentifier(lua_State* state);
    static int recoverOpenRuntimes(lua_State* state);
    static int startRuntime(lua_State* state);
    static int touchRuntime(lua_State* state);
    static int endRuntime(lua_State* state);
    static int summary(lua_State* state);

    std::unique_ptr<FinancialLedgerStore> store_;
    QString directory_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUAPROFITMODULE_H
