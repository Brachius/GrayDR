#include "roommarks.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSaveFile>

namespace GrayEngine {

namespace {

QSet<qint64> readIds(const QJsonObject& object, const QString& key)
{
    QSet<qint64> ids;
    const QJsonArray array = object.value(key).toArray();
    for (const QJsonValue& value : array) {
        const qint64 id = static_cast<qint64>(value.toDouble(-1));
        if (id > 0) ids.insert(id);
    }
    return ids;
}

QJsonArray writeIds(const QSet<qint64>& ids)
{
    QList<qint64> sorted = ids.values();
    std::sort(sorted.begin(), sorted.end());
    QJsonArray array;
    for (qint64 id : sorted) array.append(static_cast<double>(id));
    return array;
}

} // namespace

void RoomMarkStore::setPath(const QString& path)
{
    QMutexLocker lock(&mutex_);
    path_ = path;
}

QString RoomMarkStore::path() const
{
    QMutexLocker lock(&mutex_);
    return path_;
}

bool RoomMarkStore::load()
{
    QMutexLocker lock(&mutex_);
    return mergeFileLocked();
}

bool RoomMarkStore::mergeFileLocked()
{
    if (path_.isEmpty()) return false;
    QFile file(path_);
    if (!file.exists()) return true;
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) return false;
    const QJsonObject object = document.object();
    water_.unite(readIds(object, QStringLiteral("water")));
    waterFromPictures_.unite(readIds(object, QStringLiteral("water_from_pictures")));
    dark_.unite(readIds(object, QStringLiteral("dark")));
    return true;
}

bool RoomMarkStore::saveLocked()
{
    if (path_.isEmpty()) return false;
    QDir().mkpath(QFileInfo(path_).path());
    QJsonObject object;
    object.insert(QStringLiteral("water"), writeIds(water_));
    object.insert(QStringLiteral("water_from_pictures"), writeIds(waterFromPictures_));
    object.insert(QStringLiteral("dark"), writeIds(dark_));
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool RoomMarkStore::isWater(qint64 roomId) const
{
    QMutexLocker lock(&mutex_);
    return water_.contains(roomId) || waterFromPictures_.contains(roomId);
}

bool RoomMarkStore::isDark(qint64 roomId) const
{
    QMutexLocker lock(&mutex_);
    return dark_.contains(roomId);
}

QSet<qint64> RoomMarkStore::waterRooms() const
{
    QMutexLocker lock(&mutex_);
    return water_ + waterFromPictures_;
}

QSet<qint64> RoomMarkStore::darkRooms() const
{
    QMutexLocker lock(&mutex_);
    return dark_;
}

QSet<qint64>& RoomMarkStore::setFor(RoomMark mark)
{
    switch (mark) {
    case RoomMark::Water: return water_;
    case RoomMark::WaterFromPicture: return waterFromPictures_;
    case RoomMark::Dark: break;
    }
    return dark_;
}

bool RoomMarkStore::mark(qint64 roomId, RoomMark mark)
{
    return markMany(QList<qint64>{roomId}, mark) > 0;
}

int RoomMarkStore::markMany(const QList<qint64>& roomIds, RoomMark mark)
{
    QMutexLocker lock(&mutex_);
    QSet<qint64>& set = setFor(mark);
    QList<qint64> fresh;
    for (qint64 roomId : roomIds)
        if (roomId > 0 && !set.contains(roomId) && !fresh.contains(roomId))
            fresh.append(roomId);
    if (fresh.isEmpty()) return 0;
    // Another process may have learned rooms since we loaded: fold its
    // file in first so the rewrite never drops them.
    mergeFileLocked();
    for (qint64 roomId : fresh) set.insert(roomId);
    saveLocked();
    return fresh.size();
}

// ------------------------------------------------------------- watcher

RoomMarkWatcher::RoomMarkWatcher(RoomMarkStore* store) : store_(store) {}

bool RoomMarkWatcher::isMoveCommand(const QString& text)
{
    const QString command = text.trimmed().toLower();
    static const QStringList moveWords = {
        QStringLiteral("north"), QStringLiteral("south"), QStringLiteral("east"),
        QStringLiteral("west"), QStringLiteral("northeast"), QStringLiteral("northwest"),
        QStringLiteral("southeast"), QStringLiteral("southwest"), QStringLiteral("up"),
        QStringLiteral("down"), QStringLiteral("out"), QStringLiteral("n"), QStringLiteral("s"),
        QStringLiteral("e"), QStringLiteral("w"), QStringLiteral("ne"), QStringLiteral("nw"),
        QStringLiteral("se"), QStringLiteral("sw"), QStringLiteral("u"), QStringLiteral("d"),
    };
    if (moveWords.contains(command)) return true;
    for (const QString& verb : { QStringLiteral("go "), QStringLiteral("climb"),
                                 QStringLiteral("swim "), QStringLiteral("wade"),
                                 QStringLiteral("jump"), QStringLiteral("crawl"),
                                 QStringLiteral("enter") }) {
        if (command.startsWith(verb)) return true;
    }
    return false;
}

void RoomMarkWatcher::onGameLine(const QString& rawLine)
{
    const QString line = rawLine.trimmed();
    if (!line.startsWith(QLatin1String("You "))
            && !line.startsWith(QLatin1String("It's pitch dark")))
        return;
    if (line.startsWith(QLatin1String("You swim about in lazy circles"))) {
        if (store_ != nullptr && currentRoom_ > 0)
            store_->mark(currentRoom_, RoomMark::Water);
        return;
    }
    if (line.startsWith(QLatin1String("You wade"))
            || line.startsWith(QLatin1String("You splash"))
            || line.startsWith(QLatin1String("You swim"))) {
        waterPending_ = true;
        return;
    }
    if (line.startsWith(QLatin1String("It's pitch dark and you can't see"))) {
        darkPending_ = true;
        return;
    }
}

void RoomMarkWatcher::onCommandDispatched(const QString& command)
{
    if (!isMoveCommand(command)) return;
    // Walked on without lighting up and looking: the dark room's number
    // was never seen, so the next lit room must not inherit the mark.
    darkPending_ = false;
    // A wade line whose room never arrived is stale once we move again.
    waterPending_ = false;
}

void RoomMarkWatcher::onRoomObserved(qint64 roomId)
{
    if (roomId <= 0) return;
    if (roomId == currentRoom_) return;
    currentRoom_ = roomId;
    if (store_ == nullptr) {
        waterPending_ = darkPending_ = false;
        return;
    }
    if (waterPending_) {
        waterPending_ = false;
        store_->mark(roomId, RoomMark::Water);
    }
    if (darkPending_) {
        darkPending_ = false;
        store_->mark(roomId, RoomMark::Dark);
    }
}

} // namespace GrayEngine
