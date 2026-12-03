#ifndef GRAYDR_ENGINE_LUATRAVELMODULE_H
#define GRAYDR_ENGINE_LUATRAVELMODULE_H

#include <QHash>
#include <QString>

#include <functional>

struct lua_State;

namespace GrayEngine {

class TravelGraph;
class TravelSession;

// Provisional bounded dr.travel Lua table (ENGINE_TRAVEL.md slice 5; typed
// native shape, no Lich-style facade). It retains only a non-owning pointer
// to the one process-shared immutable TravelGraph; results are bounded
// tables materialized into the calling Lua state, and the full map is never
// copied into Lua. Route step detail is explicitly truncated past a bound
// with a steps_truncated marker rather than silently dropped. Exact names
// remain provisional until the pre-freeze review.
class LuaTravelModule final {
public:
    static int maximumDetailedRouteSteps() { return 256; }

    void setGraph(const TravelGraph* graph);
    void setSession(TravelSession* session);
    void setTravelerFactsProvider(
        std::function<QHash<QString, QString>()> provider);
    void install(lua_State* state, int parentTableIndex);

private:
    static int resolve(lua_State* state);
    static int route(lua_State* state);
    static int search(lua_State* state);
    static int room(lua_State* state);
    static int start(lua_State* state);
    static int status(lua_State* state);
    static int cancelTravel(lua_State* state);
    // dr.travel.automap("start"|"stop"|"status") -> { ok, message }
    static int automap(lua_State* state);

    const TravelGraph* graph_ = nullptr;
    TravelSession* session_ = nullptr;
    std::function<QHash<QString, QString>()> travelerFactsProvider_;

    QHash<QString, QString> travelerFacts() const;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUATRAVELMODULE_H
