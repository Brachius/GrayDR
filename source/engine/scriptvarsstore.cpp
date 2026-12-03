#include "scriptvarsstore.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>

#include <memory>
#include <utility>

namespace GrayEngine {

// Every operation is read-merge-write on disk — a cached copy in one
// window would clobber another window's keys on save. The files are
// tiny and script-vars traffic is rare; correctness beats caching here.
// The QLockFile remains as cross-process insurance (a second GrayDR
// instance or a future external tool); within one process each file has
// a single writer by construction.

ScriptVarsStore::ScriptVarsStore(QString directory)
    : directory_(std::move(directory)) {}

QString ScriptVarsStore::fileNameFor(const QString &characterId) {
    QString safe = characterId;
    for (int i = 0; i < safe.size(); ++i) {
        const QChar c = safe.at(i);
        if (!c.isLetterOrNumber() && c != QLatin1Char('-')
                && c != QLatin1Char('_')) {
            safe[i] = QLatin1Char('_');
        }
    }
    return QStringLiteral("script-vars-") + safe + QStringLiteral(".json");
}

QString ScriptVarsStore::filePathFor(const QString &characterId) const {
    if (directory_.isEmpty()) return {};
    return QDir(directory_).filePath(fileNameFor(characterId));
}

QJsonObject ScriptVarsStore::loadCharacter(const QString &characterId) const {
    const QString path = filePathFor(characterId);
    if (path.isEmpty()) return {};
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonDocument document =
            QJsonDocument::fromJson(file.readAll());
        return document.isObject() ? document.object() : QJsonObject();
    }
    // No per-character file yet: fall back to this character's section of
    // the legacy shared file so existing state migrates on first use.
    QFile legacy(QDir(directory_).filePath(
        QStringLiteral("script-vars.json")));
    if (!legacy.open(QIODevice::ReadOnly)) return {};
    const QJsonDocument document = QJsonDocument::fromJson(legacy.readAll());
    if (!document.isObject()) return {};
    return document.object().value(characterId).toObject();
}

QJsonValue ScriptVarsStore::value(const QString &characterId,
                                  const QString &key) const {
    return loadCharacter(characterId).value(key);
}

bool ScriptVarsStore::setValue(const QString &characterId,
                               const QString &key, const QJsonValue &value) {
    const QString path = filePathFor(characterId);
    std::unique_ptr<QLockFile> lock;
    if (!path.isEmpty()) {
        lock.reset(new QLockFile(path + QStringLiteral(".lock")));
        lock->setStaleLockTime(30000);
        if (!lock->tryLock(5000)) return false;
    }
    QJsonObject character = loadCharacter(characterId);
    if (value.isUndefined()) {
        character.remove(key);
    } else {
        character.insert(key, value);
    }
    if (path.isEmpty()) return true;
    // Always write, even an empty map: once the per-character file
    // exists, the legacy fallback no longer applies — skipping the write
    // for an empty map would resurrect deleted legacy keys on next read.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(character).toJson(QJsonDocument::Indented));
    return file.commit();
}

} // namespace GrayEngine
