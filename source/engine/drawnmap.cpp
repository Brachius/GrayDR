#include "drawnmap.h"

#include "roommarks.h"
#include "travelgraph.h"

#include <QHash>
#include <QPair>
#include <QQueue>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace GrayEngine {

namespace {

using Cell = QPair<int, int>;

QString directionWord(TravelDirection direction)
{
    switch (direction) {
    case TravelDirection::North: return QStringLiteral("north");
    case TravelDirection::South: return QStringLiteral("south");
    case TravelDirection::East: return QStringLiteral("east");
    case TravelDirection::West: return QStringLiteral("west");
    case TravelDirection::Northeast: return QStringLiteral("northeast");
    case TravelDirection::Northwest: return QStringLiteral("northwest");
    case TravelDirection::Southeast: return QStringLiteral("southeast");
    case TravelDirection::Southwest: return QStringLiteral("southwest");
    case TravelDirection::Up: return QStringLiteral("up");
    case TravelDirection::Down: return QStringLiteral("down");
    case TravelDirection::Out: return QStringLiteral("out");
    case TravelDirection::Aft: return QStringLiteral("aft");
    case TravelDirection::Forward: return QStringLiteral("forward");
    case TravelDirection::Port: return QStringLiteral("port");
    case TravelDirection::Starboard: return QStringLiteral("starboard");
    }
    return QString();
}

// The move as you would type it (same shape as the executor's command
// text, kept local so the drawing needs no executor).
QString moveText(const TravelAction& action)
{
    switch (action.kind) {
    case TravelActionKind::Direction: return directionWord(action.direction);
    case TravelActionKind::Go: return QStringLiteral("go ") + action.text;
    case TravelActionKind::Climb:
        return action.text == QStringLiteral("climb")
                ? action.text : QStringLiteral("climb ") + action.text;
    case TravelActionKind::Say: return QStringLiteral("say ") + action.text;
    case TravelActionKind::Interact: return action.text;
    default: return action.text;
    }
}

// Grid offset for a compass direction; false for anything else.
bool compassOffset(const TravelAction& action, int* dx, int* dy)
{
    if (action.kind != TravelActionKind::Direction) return false;
    switch (action.direction) {
    case TravelDirection::North:     *dx = 0;  *dy = -1; return true;
    case TravelDirection::South:     *dx = 0;  *dy = 1;  return true;
    case TravelDirection::East:      *dx = 1;  *dy = 0;  return true;
    case TravelDirection::West:      *dx = -1; *dy = 0;  return true;
    case TravelDirection::Northeast: *dx = 1;  *dy = -1; return true;
    case TravelDirection::Northwest: *dx = -1; *dy = -1; return true;
    case TravelDirection::Southeast: *dx = 1;  *dy = 1;  return true;
    case TravelDirection::Southwest: *dx = -1; *dy = 1;  return true;
    default: return false;
    }
}

// Where a non-compass move would like to land: up leans up-right, down
// leans down-right, everything else to the right. The spiral search
// below takes the nearest free cell when that one is taken.
void preferredOffset(const TravelAction& action, int* dx, int* dy)
{
    if (compassOffset(action, dx, dy)) return;
    *dx = 1;
    *dy = 0;
    if (action.kind == TravelActionKind::Direction) {
        if (action.direction == TravelDirection::Up) *dy = -1;
        else if (action.direction == TravelDirection::Down) *dy = 1;
    }
}

QString linkLabel(const TravelAction& action)
{
    int dx = 0, dy = 0;
    if (compassOffset(action, &dx, &dy)) return QString();
    switch (action.kind) {
    case TravelActionKind::Compound: {
        QStringList parts;
        for (const TravelAction& step : action.steps) {
            const QString text = moveText(step);
            if (!text.isEmpty()) parts.append(text);
        }
        return parts.join(QStringLiteral("; "));
    }
    case TravelActionKind::Procedure:
        return action.text;
    case TravelActionKind::Unsupported:
        return QStringLiteral("?");
    default: {
        const QString text = moveText(action);
        return text.isEmpty() ? action.text : text;
    }
    }
}

Cell nearestFreeCell(const QHash<Cell, qint64>& occupied, const Cell& target)
{
    if (!occupied.contains(target)) return target;
    for (int radius = 1; radius <= 12; ++radius) {
        Cell best;
        double bestDistance = 1e9;
        bool found = false;
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dy = -radius; dy <= radius; ++dy) {
                if (std::abs(dx) != radius && std::abs(dy) != radius) continue;
                const Cell cell(target.first + dx, target.second + dy);
                if (occupied.contains(cell)) continue;
                const double distance = std::sqrt(double(dx * dx + dy * dy));
                if (!found || distance < bestDistance) {
                    best = cell;
                    bestDistance = distance;
                    found = true;
                }
            }
        }
        if (found) return best;
    }
    return target; // the grid is never this crowded (cap is 300 rooms)
}

} // namespace

DrawnMap buildDrawnMap(const TravelGraph& graph, qint64 rootRoomId,
                       const std::function<QString(qint64)>& imageOf,
                       const RoomMarkStore* marks, int maximumRooms)
{
    DrawnMap map;
    map.rootRoomId = rootRoomId;
    if (!graph.containsRoom(rootRoomId) || maximumRooms <= 0) return map;
    map.rootImage = imageOf ? imageOf(rootRoomId) : QString();

    QHash<Cell, qint64> occupied;
    QHash<qint64, Cell> cellOf;
    QHash<qint64, QString> imageCache;
    const auto imageFor = [&](qint64 roomId) {
        if (!imageCache.contains(roomId))
            imageCache.insert(roomId, imageOf ? imageOf(roomId) : QString());
        return imageCache.value(roomId);
    };
    const auto place = [&](qint64 roomId, const Cell& cell) {
        occupied.insert(cell, roomId);
        cellOf.insert(roomId, cell);
        DrawnRoom room;
        room.roomId = roomId;
        room.title = graph.room(roomId).title;
        room.column = cell.first;
        room.row = cell.second;
        room.image = imageFor(roomId);
        if (marks != nullptr) {
            room.water = marks->isWater(roomId);
            room.dark = marks->isDark(roomId);
        }
        map.rooms.append(room);
        map.roomIds.insert(roomId);
    };

    // Lines: one per unordered pair, labels from both directions joined.
    QHash<QPair<qint64, qint64>, int> linkIndex;
    const auto addLink = [&](qint64 from, qint64 to, const QString& label) {
        const QPair<qint64, qint64> key(qMin(from, to), qMax(from, to));
        if (!linkIndex.contains(key)) {
            DrawnLink link;
            link.fromRoomId = from;
            link.toRoomId = to;
            link.label = label;
            linkIndex.insert(key, map.links.size());
            map.links.append(link);
            return;
        }
        DrawnLink& link = map.links[linkIndex.value(key)];
        if (label.isEmpty()) return;
        const QStringList parts = link.label.split(QStringLiteral(" / "),
                                                   QString::SkipEmptyParts);
        if (parts.contains(label)) return;
        link.label = link.label.isEmpty() ? label
                                          : link.label + QStringLiteral(" / ") + label;
    };

    place(rootRoomId, Cell(0, 0));
    QQueue<qint64> queue;
    queue.enqueue(rootRoomId);
    while (!queue.isEmpty()) {
        const qint64 roomId = queue.dequeue();
        // Only the root's own area grows; a square on another picture is
        // the edge of the drawing.
        if (imageFor(roomId) != map.rootImage) continue;
        const Cell from = cellOf.value(roomId);
        // Compass exits first so they get their natural cells before the
        // odd moves take whatever is left.
        QList<TravelEdge> edges = graph.edgesFrom(roomId);
        std::stable_sort(edges.begin(), edges.end(),
                         [](const TravelEdge& a, const TravelEdge& b) {
            int ax, ay, bx, by;
            const bool ac = compassOffset(a.action, &ax, &ay);
            const bool bc = compassOffset(b.action, &bx, &by);
            if (ac != bc) return ac;
            return a.toRoomId < b.toRoomId;
        });
        for (const TravelEdge& edge : edges) {
            if (edge.toRoomId == roomId || !graph.containsRoom(edge.toRoomId))
                continue;
            if (!cellOf.contains(edge.toRoomId)) {
                if (map.rooms.size() >= maximumRooms) continue;
                int dx = 0, dy = 0;
                preferredOffset(edge.action, &dx, &dy);
                const Cell cell = nearestFreeCell(
                    occupied, Cell(from.first + dx, from.second + dy));
                place(edge.toRoomId, cell);
                queue.enqueue(edge.toRoomId);
            }
            addLink(roomId, edge.toRoomId, linkLabel(edge.action));
        }
    }
    return map;
}

} // namespace GrayEngine
