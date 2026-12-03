#ifndef GRAYENGINE_DATAFILECACHE_H
#define GRAYENGINE_DATAFILECACHE_H

// Process-wide cache of the hand-edited YAML data files (data/
// spell-messages.yaml and friends), parsed once with the engine's YAML
// reader and shared by every character window (2026-09-29). A file is
// re-read when its size or modification time changes, so an edit applies
// at the next script start, as it did when Lua parsed the file itself.
//
// Why: the Lua reader ran at every script start on every character and sat
// at the engine's 250 ms script-start limit once the registry carried a
// skill for each of its 370 spells. Scripts now ask for the one branch they
// need (dr.data.get) instead of holding the whole file.

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

namespace GrayEngine {

class DataFileCache {
public:
    // The parsed document; an empty object and `error` set when the file is
    // missing or malformed. `path` is used as given (absolute or relative to
    // the process working directory), normalised inside.
    static QJsonObject document(const QString& path, QString* error);

    // The branch under `keys` (each a map key), undefined when absent.
    static QJsonValue branch(const QString& path, const QStringList& keys,
                             QString* error);

    // Map child key -> lower-cased text of `field` in each child map that
    // carries it (the spell registry's abbrev index).
    static QJsonObject fieldIndex(const QString& path, const QStringList& keys,
                                  const QString& field, QString* error);

    // Forget every cached file (tests).
    static void clear();
};

} // namespace GrayEngine

#endif
