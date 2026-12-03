#ifndef GRAYDR_ENGINE_LUAPROJECTIONSCHEMA_H
#define GRAYDR_ENGINE_LUAPROJECTIONSCHEMA_H

#include <QJsonObject>
#include <QString>
#include <QStringList>

struct lua_State;

namespace GrayEngine {

// Declarative schema for every value table the engine hands to scripts.
// One declaration drives four things so the field list cannot drift:
// the strict reader (unknown field -> immediate Lua error naming it),
// dr.schema() runtime introspection, the projection round-trip test,
// and the generated field list in ENGINE_LUA_API.md.
//
// Field classes, per the 2026-08-13 decision:
// - a field NOT in the schema errors on read (it is a typo);
// - a field IN the schema but currently absent reads as nil ("not right
//   now" - JSON null / optional values);
// - open maps (game-defined key spaces such as vital and status ids)
//   accept any key and read absent keys as nil, because game vocabulary
//   lives in data, never in engine code.
// Aggregate (no default member initializers: the MinGW 7.3 build treats
// NSDMIs as disqualifying brace initialization of the static tables).
struct SchemaNode {
    enum class Kind { Object, Array, OpenMap, Scalar };

    QString name;              // field name within the parent object
    Kind kind;
    bool optional;             // may legitimately be absent/null
    const SchemaNode* children;  // Object: fields; Array/OpenMap: element
    int childCount;

    const SchemaNode* find(const QString& key) const;
};

class LuaProjectionSchema {
public:
    // Root schema of dr.state() (DomainStateProjection JSON, schema v1).
    static const SchemaNode* stateRoot();

    // Push a JSON value as a Lua table tree whose tables carry strict
    // metatables bound to the matching schema node. pathLabel names the
    // root in error messages (e.g. "dr.state()").
    static void pushValidated(lua_State* state, const QJsonValue& value,
                              const SchemaNode* node, const QString& pathLabel);

    // Resolve a dotted path (e.g. "room.number") against the schema.
    // Returns false and fills *error when any segment is not declared.
    static bool resolvePath(const QString& path, const SchemaNode** node,
                            QString* error);

    // Extract the value at a dotted path from a projection object.
    static QJsonValue valueAt(const QJsonObject& projection, const QString& path);

    // All declared dotted paths (documentation and drift tests). Open-map
    // and array element fields appear with "[]" / "{}" markers.
    static QStringList declaredPaths();

    // Machine-readable schema (for dr.schema() and the devlab op).
    static QJsonObject toJson();
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_LUAPROJECTIONSCHEMA_H
