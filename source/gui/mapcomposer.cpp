#include "mapcomposer.h"

#include "../engine/roommarks.h"
#include "../engine/travelexecutor.h"
#include "../engine/travelgraph.h"
#include "../travelpack/travelpackruntime.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <cmath>

namespace {

// Which side of a room a move leaves from, as a grid step.
void sideOf(const GrayEngine::TravelAction& action, int* dx, int* dy)
{
    *dx = 1;
    *dy = 0;  // a move with no direction ("go trail"): to the right
    if (action.kind != GrayEngine::TravelActionKind::Direction) return;
    using D = GrayEngine::TravelDirection;
    switch (action.direction) {
    case D::North: *dx = 0; *dy = -1; break;
    case D::South: *dx = 0; *dy = 1; break;
    case D::East: *dx = 1; *dy = 0; break;
    case D::West: *dx = -1; *dy = 0; break;
    case D::Northeast: *dx = 1; *dy = -1; break;
    case D::Northwest: *dx = -1; *dy = -1; break;
    case D::Southeast: *dx = 1; *dy = 1; break;
    case D::Southwest: *dx = -1; *dy = 1; break;
    case D::Up: *dx = 1; *dy = -1; break;
    case D::Down: *dx = 1; *dy = 1; break;
    default: *dx = 1; *dy = 0; break;
    }
}

QRect rectOf(const MapRoomBox& box)
{
    return QRect(QPoint(box.x1, box.y1), QPoint(box.x2, box.y2));
}

void setRect(MapRoomBox* box, const QRect& rect)
{
    box->x1 = rect.left();
    box->y1 = rect.top();
    box->x2 = rect.right();
    box->y2 = rect.bottom();
}

} // namespace

MapComposer::MapComposer(const GrayEngine::TravelPackRuntime* pack,
                         GrayEngine::RoomMarkStore* marks)
    : pack_(pack), marks_(marks)
{
}

QString MapComposer::shortMapName(const QString& image)
{
    QString name = QFileInfo(image).completeBaseName();
    if (name.contains(QStringLiteral(", "))) {
        name = name.section(QStringLiteral(", "), -1);
    } else if (name.contains(QLatin1Char('-'))) {
        QStringList parts = name.split(QLatin1Char('-'), QString::SkipEmptyParts);
        static const QRegularExpression digits(QStringLiteral("^\\d+[a-z]?$"));
        while (!parts.isEmpty() && digits.match(parts.last()).hasMatch()) parts.removeLast();
        if (parts.size() > 1) parts.removeFirst();          // region
        while (!parts.isEmpty() && digits.match(parts.first()).hasMatch()) parts.removeFirst();
        name = parts.join(QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    }
    return name.trimmed();
}

QString MapComposer::imageOfRoom(qint64 roomId)
{
    if (imageOfRoom_.contains(roomId)) return imageOfRoom_.value(roomId);
    QString image;
    GrayEngine::TravelMapPosition position;
    if (pack_ != nullptr && pack_->mapPosition(roomId, &position))
        image = position.image;
    imageOfRoom_.insert(roomId, image);
    return image;
}

QString MapComposer::nearbyPicture(qint64 roomId)
{
    if (pack_ == nullptr) return QString();
    const QList<GrayEngine::TravelEdge> edges = pack_->graph().edgesFrom(roomId);
    for (const GrayEngine::TravelEdge& edge : edges) {
        const QString image = imageOfRoom(edge.toRoomId);
        if (!image.isEmpty()) return image;
    }
    return QString();
}

bool MapComposer::looksDrawn(const QImage& picture, const QRect& given)
{
    const QRect box = given.intersected(picture.rect());
    if (box.width() < 3 || box.height() < 3) return true;   // too small to judge
    // The background is what lies 4..8 px outside the square. A drawn
    // block, even a white one with a thin grey outline, has a run of
    // pixels inside (and just outside, the data is often a pixel or two
    // off) that differ from that background. A square on nothing has
    // none. Text under a square also counts as "something drawn", which
    // only ever keeps a square where the data put it.
    const QRect probe = box.adjusted(-2, -2, 2, 2).intersected(picture.rect());
    const QRect outer = box.adjusted(-8, -8, 8, 8).intersected(picture.rect());
    const QRect inner = box.adjusted(-4, -4, 4, 4);
    double bgR = 0, bgG = 0, bgB = 0; int bgN = 0;
    for (int y = outer.top(); y <= outer.bottom(); ++y) {
        for (int x = outer.left(); x <= outer.right(); ++x) {
            if (inner.contains(x, y)) continue;
            const QColor c = picture.pixelColor(x, y);
            bgR += c.red(); bgG += c.green(); bgB += c.blue(); ++bgN;
        }
    }
    if (bgN == 0) return true;
    bgR /= bgN; bgG /= bgN; bgB /= bgN;
    int differing = 0, total = 0;
    for (int y = probe.top(); y <= probe.bottom(); ++y) {
        for (int x = probe.left(); x <= probe.right(); ++x) {
            const QColor c = picture.pixelColor(x, y);
            const double dr = c.red() - bgR, dg = c.green() - bgG, db = c.blue() - bgB;
            if (std::sqrt(dr * dr + dg * dg + db * db) > 40.0) ++differing;
            ++total;
        }
    }
    return total > 0 && differing * 100 / total >= 7;
}

QSet<qint64> MapComposer::floatingSquares(const QString& image)
{
    if (floating_.contains(image)) return floating_.value(image);
    QSet<qint64> floating;
    if (pack_ != nullptr && !pictureDirectory_.isEmpty()) {
        const QImage picture(QDir(pictureDirectory_).filePath(image));
        if (!picture.isNull()) {
            const QList<GrayEngine::TravelMapPosition> rooms = pack_->roomsOnMapImage(image);
            for (const GrayEngine::TravelMapPosition& room : rooms) {
                const QRect box(QPoint(int(room.x1), int(room.y1)), QPoint(int(room.x2), int(room.y2)));
                if (!looksDrawn(picture, box)) floating.insert(room.roomId);
            }
        }
    }
    floating_.insert(image, floating);
    return floating;
}

// The arrows: every place where a move leaves this picture for another
// one. An arrow sits on the square the move leaves from. When that
// square is a floater (data in the wrong place), the arrow sits instead
// on the drawn square one move before it, pointing the way to it, so the
// map change is always marked on something you can see.
QList<MapPictureLink> MapComposer::pictureLinks(const QString& image)
{
    if (links_.contains(image)) return links_.value(image);
    QList<MapPictureLink> links;
    if (pack_ != nullptr) {
        const QList<GrayEngine::TravelMapPosition> rooms = pack_->roomsOnMapImage(image);
        const QSet<qint64> floating = floatingSquares(image);
        QSet<qint64> onThisPicture;
        for (const GrayEngine::TravelMapPosition& room : rooms) {
            onThisPicture.insert(room.roomId);
            imageOfRoom_.insert(room.roomId, image);
        }
        // Who leads to a floater: drawn room -> (floater, action).
        QHash<qint64, QPair<qint64, GrayEngine::TravelAction>> wayToFloater;
        for (const GrayEngine::TravelMapPosition& room : rooms) {
            if (floating.contains(room.roomId)) continue;
            for (const GrayEngine::TravelEdge& edge : pack_->graph().edgesFrom(room.roomId))
                if (floating.contains(edge.toRoomId) && !wayToFloater.contains(edge.toRoomId))
                    wayToFloater.insert(edge.toRoomId, qMakePair(room.roomId, edge.action));
        }
        for (const GrayEngine::TravelMapPosition& room : rooms) {
            const QList<GrayEngine::TravelEdge> edges = pack_->graph().edgesFrom(room.roomId);
            for (const GrayEngine::TravelEdge& edge : edges) {
                if (onThisPicture.contains(edge.toRoomId)) continue;
                const QString target = imageOfRoom(edge.toRoomId);
                if (target == image || target.isEmpty()) continue;
                MapPictureLink link;
                link.toRoomId = edge.toRoomId;
                link.image = target;
                link.command = GrayEngine::travelCommandText(edge.action);
                if (link.command.isEmpty()) link.command = QStringLiteral("crossing");
                if (!floating.contains(room.roomId)) {
                    link.fromRoomId = room.roomId;
                    // A "go" move has no direction: dx=dy=0 means a badge
                    // at the square's emptiest corner, never a guessed arrow.
                    if (edge.action.kind == GrayEngine::TravelActionKind::Direction)
                        sideOf(edge.action, &link.dx, &link.dy);
                    else { link.dx = 0; link.dy = 0; }
                } else if (wayToFloater.contains(room.roomId)) {
                    const QPair<qint64, GrayEngine::TravelAction> way = wayToFloater.value(room.roomId);
                    link.fromRoomId = way.first;
                    if (way.second.kind == GrayEngine::TravelActionKind::Direction)
                        sideOf(way.second, &link.dx, &link.dy);
                    else { link.dx = 0; link.dy = 0; }
                    const QString first = GrayEngine::travelCommandText(way.second);
                    link.command = (first.isEmpty() ? way.second.text : first)
                        + QStringLiteral(", then ") + link.command;
                } else {
                    continue;   // a floater nothing drawn leads to: nowhere to hang it
                }
                links.append(link);
            }
        }
    }
    links_.insert(image, links);
    return links;
}

MapComposition MapComposer::compose(const QString& image, qint64 currentRoomId)
{
    MapComposition out;
    out.image = image;
    if (pack_ == nullptr) return out;
    const QList<GrayEngine::TravelMapPosition> rooms = pack_->roomsOnMapImage(image);
    const QSet<qint64> floating = floatingSquares(image);
    QHash<qint64, MapRoomBox> placed;
    out.boxes.reserve(rooms.size());
    for (const GrayEngine::TravelMapPosition& room : rooms) {
        if (floating.contains(room.roomId)) continue;   // a square on nothing: not drawn
        MapRoomBox box;
        box.roomId = room.roomId;
        box.title = room.title;
        box.x1 = static_cast<int>(room.x1);
        box.y1 = static_cast<int>(room.y1);
        box.x2 = static_cast<int>(room.x2);
        box.y2 = static_cast<int>(room.y2);
        if (marks_ != nullptr) {
            box.water = marks_->isWater(room.roomId);
            box.dark = marks_->isDark(room.roomId);
        }
        if (room.roomId == currentRoomId) out.currentOnPicture = true;
        out.boxes.append(box);
        placed.insert(room.roomId, box);
    }

    // The one dashed square: the room the character stands in, when the
    // data has no good spot for it (none at all, or a floater). It is
    // drawn beside the drawn square whose exit leads here, on the side
    // the exit points, so the ring always has somewhere to sit.
    if (currentRoomId > 0 && !placed.contains(currentRoomId)
            && (imageOfRoom(currentRoomId).isEmpty() || floating.contains(currentRoomId))) {
        QList<QRect> taken;
        for (const MapRoomBox& box : out.boxes) taken.append(rectOf(box));
        bool done = false;
        for (const MapRoomBox& from : out.boxes) {
            for (const GrayEngine::TravelEdge& edge : pack_->graph().edgesFrom(from.roomId)) {
                if (edge.toRoomId != currentRoomId) continue;
                int dx = 0, dy = 0;
                sideOf(edge.action, &dx, &dy);
                if (edge.action.kind != GrayEngine::TravelActionKind::Direction) { dx = 0; dy = -1; }
                const int width = qMax(8, from.x2 - from.x1);
                const int height = qMax(8, from.y2 - from.y1);
                // The artists space squares about three widths apart;
                // step further out while the spot is taken.
                QRect spot;
                for (int step = 1; step <= 4; ++step) {
                    spot = QRect(from.x1 + dx * (width * 3) * step,
                                 from.y1 + dy * (height * 3) * step, width, height);
                    bool clear = true;
                    for (const QRect& other : taken)
                        if (other.intersects(spot.adjusted(-2, -2, 2, 2))) { clear = false; break; }
                    if (clear) break;
                }
                MapRoomBox box;
                box.roomId = currentRoomId;
                box.title = pack_->graph().room(currentRoomId).title;
                box.guessed = true;
                if (marks_ != nullptr) {
                    box.water = marks_->isWater(currentRoomId);
                    box.dark = marks_->isDark(currentRoomId);
                }
                setRect(&box, spot);
                out.boxes.append(box);
                out.currentOnPicture = true;
                done = true;
                break;
            }
            if (done) break;
        }
    }

    out.links = pictureLinks(image);
    QSet<QString> seen;
    for (const MapPictureLink& link : out.links) {
        if (link.image.isEmpty() || seen.contains(link.image)) continue;
        seen.insert(link.image);
        out.neighbours.append(qMakePair(link.image, shortMapName(link.image)));
    }
    return out;
}

QList<MapExit> MapComposer::exits(qint64 roomId)
{
    QList<MapExit> out;
    if (pack_ == nullptr) return out;
    QSet<QString> seen;
    QList<MapExit> odd;
    const QList<GrayEngine::TravelEdge> edges = pack_->graph().edgesFrom(roomId);
    for (const GrayEngine::TravelEdge& edge : edges) {
        // A tab sends one plain command. Crossings, scripted moves and
        // anything the engine cannot send as typed get no tab: their
        // names ("PHELIM-FIND-DIRT-PATH") are not game commands.
        using K = GrayEngine::TravelActionKind;
        const K kind = edge.action.kind;
        if (kind != K::Direction && kind != K::Go && kind != K::Climb
                && kind != K::Say && kind != K::Interact)
            continue;
        const QString command = GrayEngine::travelCommandText(edge.action);
        if (command.isEmpty() || seen.contains(command)) continue;
        seen.insert(command);
        MapExit exit;
        exit.toRoomId = edge.toRoomId;
        exit.command = command;
        if (edge.action.kind == GrayEngine::TravelActionKind::Direction) {
            using D = GrayEngine::TravelDirection;
            exit.compass = true;
            switch (edge.action.direction) {
            case D::North: exit.label = QStringLiteral("N"); exit.dx = 0; exit.dy = -1; break;
            case D::South: exit.label = QStringLiteral("S"); exit.dx = 0; exit.dy = 1; break;
            case D::East: exit.label = QStringLiteral("E"); exit.dx = 1; exit.dy = 0; break;
            case D::West: exit.label = QStringLiteral("W"); exit.dx = -1; exit.dy = 0; break;
            case D::Northeast: exit.label = QStringLiteral("NE"); exit.dx = 1; exit.dy = -1; break;
            case D::Northwest: exit.label = QStringLiteral("NW"); exit.dx = -1; exit.dy = -1; break;
            case D::Southeast: exit.label = QStringLiteral("SE"); exit.dx = 1; exit.dy = 1; break;
            case D::Southwest: exit.label = QStringLiteral("SW"); exit.dx = -1; exit.dy = 1; break;
            default:
                // up, down, out and the ship words: odd moves under the ring
                exit.compass = false;
                exit.label = command.toUpper();
                break;
            }
        } else {
            exit.label = command.toUpper();
        }
        if (exit.compass) out.append(exit);
        else odd.append(exit);
    }
    out.append(odd);
    return out;
}
