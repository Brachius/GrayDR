#ifndef GRAYDR_ENGINE_ROOMMARKS_H
#define GRAYDR_ENGINE_ROOMMARKS_H

#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QtGlobal>

namespace GrayEngine {

// What the map data cannot tell us and the game can (Brachius 2026-10-11):
// which rooms are water and which are dark. The community map file has
// no mark for either, so both are LEARNED from the game's own lines and
// kept in one small file shared by every character
// (logs/map-room-marks.json beside map-learned.jsonl).
// WaterFromPicture: a blue square read off a community picture. Kept
// under its own key in the file so it can be wiped if a picture lies,
// without losing what the game itself said.
enum class RoomMark { Water, Dark, WaterFromPicture };

// The marks on disk plus the in-memory sets. Thread-safe: the watcher
// writes from the engine thread, the map window reads from the GUI
// thread. A save merges with whatever another GrayDR process wrote
// meanwhile, so two accounts never erase each other's marks.
class RoomMarkStore {
public:
    void setPath(const QString& path);
    QString path() const;
    bool load();

    bool isWater(qint64 roomId) const;
    bool isDark(qint64 roomId) const;
    QSet<qint64> waterRooms() const;
    QSet<qint64> darkRooms() const;

    // True when the mark was new (and the file was rewritten).
    bool mark(qint64 roomId, RoomMark mark);
    // Several at once: one rewrite of the file. Returns how many were new.
    int markMany(const QList<qint64>& roomIds, RoomMark mark);

private:
    bool mergeFileLocked();
    bool saveLocked();

    mutable QMutex mutex_;
    QString path_;
    QSet<qint64>& setFor(RoomMark mark);

    QSet<qint64> water_;
    QSet<qint64> waterFromPictures_;
    QSet<qint64> dark_;
};

// Learns the marks from the game's lines, by hand or under go2 alike:
//
//   "You wade north, moving sideways to the swift current."
//   "You splash west, moving sideways to the light current."
//   "You swim ..."           -> the NEXT room seen is water
//   "You swim about in lazy circles."  (bare SWIM) -> THIS room is water
//   "It's pitch dark and you can't see a thing!"
//                           -> the NEXT room seen is dark, unless a move
//                              is sent first (you walked on without
//                              lighting up and looking)
//
// "Seen" means a room number different from the one before it: dark
// rooms re-announce the last lit room's number, which must not count.
// Lines about other players never start with "You ", so they are never
// matched (never-match-other-players rule).
class RoomMarkWatcher {
public:
    explicit RoomMarkWatcher(RoomMarkStore* store);

    void onGameLine(const QString& line);
    void onCommandDispatched(const QString& command);
    void onRoomObserved(qint64 roomId);

    bool waterPending() const { return waterPending_; }
    bool darkPending() const { return darkPending_; }
    qint64 currentRoom() const { return currentRoom_; }

    static bool isMoveCommand(const QString& command);

private:
    RoomMarkStore* store_ = nullptr;
    qint64 currentRoom_ = -1;
    bool waterPending_ = false;
    bool darkPending_ = false;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_ROOMMARKS_H
