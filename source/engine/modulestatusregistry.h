#ifndef GRAYDR_ENGINE_MODULESTATUSREGISTRY_H
#define GRAYDR_ENGINE_MODULESTATUSREGISTRY_H

#include <QList>
#include <QObject>
#include <QString>

namespace GrayEngine {

// One nested-module status row published by a Lua actor (Active Scripts
// design, list_issues.md 2026-08-21). Module rows are DISPLAY data owned
// by their publishing script: they carry no independent kill semantics
// and vanish with their owning actor.
struct ModuleStatusRecord {
    qint64 ownerScriptId = 0;
    QString moduleId;        // stable within the owning script
    QString label;           // display name ("Hunt", "Tarantula")
    QString parentModuleId;  // empty = direct child of the script row
    QString state;           // active|ready|waiting|cooldown|idle|disabled|stopping|failed
    QString detail;          // concise reason/phase text, may be empty
    qint64 activatedAtMs = 0;    // module activation epoch (stable across updates)
    qint64 stateChangedAtMs = 0; // last state transition
    qint64 deadlineMs = 0;       // cooldown/progress deadline; 0 = none
    // Publish-time request: restart the row's clock (activatedAtMs) at
    // this publish. Handoff uses it so the row reads "time since the last
    // handoff" instead of "time since the module loaded" (user 2026-09-08).
    bool restartClock = false;
};

// Value snapshot of one Active Scripts row (script or nested module).
// Published by EngineSession::publishActiveScriptsStatus so renderers
// never walk the engine's live registries; raw epochs travel with it and
// the renderer formats clocks against its own now().
struct ActiveScriptStatusRow {
    int depth = 0;
    bool isScript = false;
    QString label;
    QString state;
    QString detail;
    qint64 activatedAtMs = 0;
    qint64 deadlineMs = 0;
};

// Session-scoped store of module status rows. Publishing is cheap upsert;
// removal is automatic when the owning script ends (EngineSession calls
// clearScript from its actor teardown).
class ModuleStatusRegistry : public QObject {
    Q_OBJECT

public:
    explicit ModuleStatusRegistry(QObject* parent = nullptr);

    // Upsert keyed on (ownerScriptId, moduleId). activatedAtMs is set on
    // first publish and preserved on updates; stateChangedAtMs refreshes
    // only when the state string actually changes.
    void publish(ModuleStatusRecord record, qint64 nowMs);
    bool clear(qint64 ownerScriptId, const QString& moduleId);
    void clearScript(qint64 ownerScriptId);

    // Registration order, which is also a valid parent-before-child order
    // for well-formed publishers; renderers fall back gracefully when a
    // parent is missing.
    QList<ModuleStatusRecord> recordsForScript(qint64 ownerScriptId) const;
    QList<ModuleStatusRecord> records() const;
    static bool validState(const QString& state);

signals:
    void changed();

private:
    QList<ModuleStatusRecord> records_;
};

} // namespace GrayEngine

#endif
