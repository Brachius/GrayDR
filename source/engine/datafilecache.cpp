#include "datafilecache.h"

#include "useryamladapter.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>

namespace GrayEngine {

namespace {

struct CachedFile {
    qint64 size = -1;
    qint64 modifiedMs = -1;
    QJsonObject document;
    QString error;
    // Field indexes built on demand: "keys\x1ffield" -> index.
    QHash<QString, QJsonObject> indexes;
};

QMutex& cacheMutex() {
    static QMutex mutex;
    return mutex;
}

QHash<QString, CachedFile>& cache() {
    static QHash<QString, CachedFile> files;
    return files;
}

QString normalisedPath(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

// The cached entry for `path`, re-read when the file changed. Called with
// the mutex held.
CachedFile& entryFor(const QString& path) {
    const QString key = normalisedPath(path);
    CachedFile& entry = cache()[key];
    const QFileInfo info(key);
    const qint64 size = info.exists() ? info.size() : -1;
    const qint64 modifiedMs = info.exists()
        ? info.lastModified().toMSecsSinceEpoch() : -1;
    if (entry.size == size && entry.modifiedMs == modifiedMs
            && (!entry.document.isEmpty() || !entry.error.isEmpty())) {
        return entry;
    }
    entry = CachedFile();
    entry.size = size;
    entry.modifiedMs = modifiedMs;
    if (!info.exists()) {
        entry.error = QStringLiteral("%1: no such file").arg(key);
        return entry;
    }
    QFile file(key);
    if (!file.open(QIODevice::ReadOnly)) {
        entry.error = QStringLiteral("%1: %2").arg(key, file.errorString());
        return entry;
    }
    UserYamlLimits limits;
    limits.maximumSourceBytes = 32 * 1024 * 1024;
    limits.maximumNodes = 4 * 1000 * 1000;
    limits.maximumResolvedNodes = 4 * 1000 * 1000;
    const UserYamlParseResult parsed = UserYamlAdapter::parse(
        file.readAll(), key, limits);
    if (!parsed.ok) {
        entry.error = parsed.diagnostic.line > 0
            ? QStringLiteral("%1 line %2: %3").arg(key)
                  .arg(parsed.diagnostic.line).arg(parsed.diagnostic.message)
            : QStringLiteral("%1: %2").arg(key, parsed.diagnostic.message);
        return entry;
    }
    entry.document = parsed.document;
    return entry;
}

QJsonValue walk(const QJsonObject& document, const QStringList& keys) {
    QJsonValue current = document;
    for (const QString& key : keys) {
        if (!current.isObject())
            return QJsonValue(QJsonValue::Undefined);
        current = current.toObject().value(key);
        if (current.isUndefined())
            return current;
    }
    return current;
}

} // namespace

QJsonObject DataFileCache::document(const QString& path, QString* error) {
    QMutexLocker locker(&cacheMutex());
    const CachedFile& entry = entryFor(path);
    if (error != nullptr) *error = entry.error;
    return entry.document;
}

QJsonValue DataFileCache::branch(const QString& path, const QStringList& keys,
                                 QString* error) {
    QMutexLocker locker(&cacheMutex());
    const CachedFile& entry = entryFor(path);
    if (error != nullptr) *error = entry.error;
    if (!entry.error.isEmpty())
        return QJsonValue(QJsonValue::Undefined);
    return walk(entry.document, keys);
}

QJsonObject DataFileCache::fieldIndex(const QString& path,
                                      const QStringList& keys,
                                      const QString& field, QString* error) {
    QMutexLocker locker(&cacheMutex());
    CachedFile& entry = entryFor(path);
    if (error != nullptr) *error = entry.error;
    if (!entry.error.isEmpty())
        return QJsonObject();
    const QString indexKey = keys.join(QChar(0x1f)) + QChar(0x1f) + field;
    const auto cached = entry.indexes.constFind(indexKey);
    if (cached != entry.indexes.constEnd())
        return cached.value();
    QJsonObject index;
    const QJsonValue parent = walk(entry.document, keys);
    if (parent.isObject()) {
        const QJsonObject children = parent.toObject();
        for (auto child = children.constBegin(); child != children.constEnd();
             ++child) {
            if (!child.value().isObject()) continue;
            const QJsonValue value = child.value().toObject().value(field);
            if (value.isUndefined() || value.isNull()) continue;
            const QString text = value.isString()
                ? value.toString() : QString::number(value.toDouble());
            const QString lowered = text.trimmed().toLower();
            if (!lowered.isEmpty() && !index.contains(lowered))
                index.insert(lowered, child.key());
        }
    }
    entry.indexes.insert(indexKey, index);
    return index;
}

void DataFileCache::clear() {
    QMutexLocker locker(&cacheMutex());
    cache().clear();
}

} // namespace GrayEngine
