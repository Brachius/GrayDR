#ifndef GRAYENGINE_SCRIPTVARSSTORE_H
#define GRAYENGINE_SCRIPTVARSSTORE_H

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace GrayEngine {

// Persistent per-character script variables (Lich's UserVars niche):
// small key/value state that survives restarts — timers and cross-run
// bookkeeping. Stored as JSON next to engine.yaml so every launcher and
// the headless host share it. Values are JSON scalars/arrays/objects;
// scripts see native Lua values. This is script STATE, deliberately
// separate from user CONFIGURATION (engine.yaml).
//
// One file PER CHARACTER (script-vars-<id>.json, 2026-08-30): all of a
// character's scripts run on that character's single engine thread, so
// each file has exactly one in-process writer and the six-thread lock
// contention that killed a master-train save overnight cannot recur.
// The audit that authorized this (2026-08-30) confirmed no script, no
// engine caller, and no external tool ever reads another character's
// section. The legacy shared script-vars.json is a read-only migration
// fallback; it is never written again and never deleted.
class ScriptVarsStore {
public:
    // Directory that holds engine.yaml; the store files live inside it.
    // An empty directory disables persistence (reads return nothing,
    // writes report success), matching the historic in-memory stub.
    explicit ScriptVarsStore(QString directory);

    QJsonValue value(const QString &characterId, const QString &key) const;
    // Undefined value deletes the key. Returns false when the file
    // could not be written.
    bool setValue(const QString &characterId, const QString &key,
                  const QJsonValue &value);

private:
    static QString fileNameFor(const QString &characterId);
    QString filePathFor(const QString &characterId) const;
    QJsonObject loadCharacter(const QString &characterId) const;

    QString directory_;
};

} // namespace GrayEngine

#endif
