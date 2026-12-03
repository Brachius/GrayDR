#ifndef GRAYDR_ENGINE_DRAWNMAP_H
#define GRAYDR_ENGINE_DRAWNMAP_H

#include <QList>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include <functional>

namespace GrayEngine {

class RoomMarkStore;
class TravelGraph;

// A map drawn from the travel data for places the community pictures do
// not cover (Brachius 2026-10-11): one square per room, placed on a grid by
// the direction of the exit that reached it, lines between squares, and
// the move written on the line when it is not a plain compass direction
// ("climb ladder", "go gate", "up"). The window paints it; this file
// only decides where things go, so it can be tested without a screen.
struct DrawnRoom {
    qint64 roomId = 0;
    QString title;
    int column = 0;
    int row = 0;
    bool water = false;
    bool dark = false;
    // The community picture this room sits on, empty when none. A room
    // on a different picture than the root is a boundary square: drawn
    // so you can see where the area joins the next map, never expanded.
    QString image;
};

struct DrawnLink {
    qint64 fromRoomId = 0;
    qint64 toRoomId = 0;
    QString label;   // empty for the eight compass directions
};

struct DrawnMap {
    qint64 rootRoomId = 0;
    QString rootImage;
    QList<DrawnRoom> rooms;
    QList<DrawnLink> links;
    QSet<qint64> roomIds;
    bool contains(qint64 roomId) const { return roomIds.contains(roomId); }
};

// imageOf answers which picture a room is drawn on ("" for none). The
// map grows outward from the root through rooms on the root's picture
// (or, for an unpictured root, through unpictured rooms) until the cap.
DrawnMap buildDrawnMap(const TravelGraph& graph, qint64 rootRoomId,
                       const std::function<QString(qint64)>& imageOf,
                       const RoomMarkStore* marks, int maximumRooms = 300);

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_DRAWNMAP_H
