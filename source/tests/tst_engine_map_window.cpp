#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

#include <algorithm>

#include "mapcomposer.h"
#include "mappicturewindow.h"
#include "roommarks.h"
#include "travelpackruntime.h"

// Renders the real map window from the real travel pack and pictures so
// the result can be LOOKED AT (Brachius 2026-10-11: "look at the map and keep
// working on this until it's actually good"). Needs:
//   GRAYDR_MAP_PACK      the built travel pack (map-pack-smoke-a.sqlite3)
//   GRAYDR_MAP_PICTURES  the picture folder (project data/maps)
//   GRAYDR_MAP_RENDER_OUT where to write the PNGs
// Without them the rendering cases are skipped; the composition checks
// below still need the pack.

namespace {

QString env(const char* name) { return QString::fromLocal8Bit(qgetenv(name)); }

const qint64 kRoadToShard = 2030020;      // Beside the Jademist River, on "Ilithi, Steelclaw Clan.png"
const qint64 kRoadNorth = 2030019;        // the next road room: the data floats it in the corner
const qint64 kGrassyRoad = 2034106;       // Almalne Alolan, Grassy Road (the "go gate" yard beside it)
const QString kSteelclaw = QStringLiteral("Ilithi, Steelclaw Clan.png");

} // namespace

class EngineMapWindowTest : public QObject {
    Q_OBJECT

private:
    GrayEngine::TravelPackRuntime pack_;
    bool packLoaded_ = false;

    void requirePack() {
        if (!packLoaded_) QSKIP("GRAYDR_MAP_PACK not set or not loadable");
    }

    QString render(MapPictureWindow& window, const QString& name) {
        const QString out = env("GRAYDR_MAP_RENDER_OUT");
        if (out.isEmpty()) return QString();
        QDir().mkpath(out);
        window.show();
        QTest::qWait(50);
        QCoreApplication::processEvents();
        const QString path = QDir(out).filePath(name);
        window.grab().save(path);
        return path;
    }

private slots:
    void initTestCase() {
        const QString packPath = env("GRAYDR_MAP_PACK");
        if (!packPath.isEmpty() && QFileInfo::exists(packPath))
            packLoaded_ = pack_.load(packPath).ok;
    }

    // Andreshlew (Brachius 2026-11-01): an h-room sits on the island picture
    // and is ringed where you stand.
    void islandRoomsAreOnTheIslandPicture() {
        requirePack();
        if (!packLoaded_) return;
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        const qint64 dock = GrayEngine::eventRoomKey(QLatin1Char('h'), 249);
        QCOMPARE(GrayEngine::roomLabel(dock), QStringLiteral("h249"));
        const QString island = composer.imageOfRoom(dock);
        QVERIFY2(island.startsWith(QStringLiteral("Andreshlew, Hollows Eve")), qPrintable(island));
        const MapComposition map = composer.compose(island, dock);
        QVERIFY(map.currentOnPicture);
    }

    void theYardIsDashedOnlyWhileYouStandInIt() {
        requirePack();
        if (!packLoaded_) return;
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        QCOMPARE(composer.imageOfRoom(kRoadToShard), kSteelclaw);
        QCOMPARE(composer.imageOfRoom(kGrassyRoad), kSteelclaw);

        // Standing on the road: no dashed boxes at all.
        const MapComposition onRoad = composer.compose(kSteelclaw, kGrassyRoad);
        QVERIFY(onRoad.currentOnPicture);
        for (const MapRoomBox& box : onRoad.boxes) QVERIFY(!box.guessed);

        // The yard behind "go gate" is on no picture; standing in it keeps
        // this picture, with the yard as the one dashed box, above the road.
        qint64 yard = 0;
        for (const GrayEngine::TravelEdge& edge : pack_.graph().edgesFrom(kGrassyRoad))
            if (composer.imageOfRoom(edge.toRoomId).isEmpty()) yard = edge.toRoomId;
        QVERIFY(yard > 0);
        QCOMPARE(composer.nearbyPicture(yard), kSteelclaw);
        const MapComposition inYard = composer.compose(kSteelclaw, yard);
        QVERIFY(inYard.currentOnPicture);
        int dashed = 0;
        const MapRoomBox* yardBox = nullptr;
        const MapRoomBox* roadBox = nullptr;
        for (const MapRoomBox& box : inYard.boxes) {
            if (box.guessed) { ++dashed; yardBox = &box; }
            if (box.roomId == kGrassyRoad) roadBox = &box;
        }
        QCOMPARE(dashed, 1);
        QVERIFY(yardBox != nullptr && roadBox != nullptr);
        QCOMPARE(yardBox->roomId, yard);
        QVERIFY(yardBox->y1 < roadBox->y1);   // above the road
        QCOMPARE(yardBox->x1, roadBox->x1);

        // Exits for the tabs: the road has a "go gate".
        bool goGate = false;
        for (const MapExit& exit : composer.exits(kGrassyRoad))
            if (exit.command == QStringLiteral("go gate")) goGate = true;
        QVERIFY(goGate);
    }

    void floatingSquaresBecomeDashedAndTheirArrowsMoveToTheRoomBefore() {
        requirePack();
        const QString pictures = env("GRAYDR_MAP_PICTURES");
        if (pictures.isEmpty()) QSKIP("GRAYDR_MAP_PICTURES not set");
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        composer.setPictureDirectory(pictures);
        const QSet<qint64> floating = composer.floatingSquares(kSteelclaw);
        // The road room north of the Road to Shard sits in the bottom-left
        // corner of the picture on nothing: it must be caught.
        QVERIFY(floating.contains(kRoadNorth));
        QVERIFY(!floating.contains(kRoadToShard));
        QVERIFY(!floating.contains(kGrassyRoad));

        // Standing south of it: it is not drawn at all (no square on
        // nothing), and the arrow onto the gondola map hangs on the Road
        // to Shard square pointing north, walking you to the next map.
        const MapComposition south = composer.compose(kSteelclaw, kRoadToShard);
        for (const MapRoomBox& box : south.boxes) QVERIFY(box.roomId != kRoadNorth);
        bool arrow = false;
        for (const MapPictureLink& link : south.links) {
            if (link.fromRoomId != kRoadToShard) continue;
            arrow = true;
            QCOMPARE(link.dx, 0);
            QCOMPARE(link.dy, -1);
            QVERIFY(link.command.startsWith(QStringLiteral("north, then")));
            QVERIFY(composer.imageOfRoom(link.toRoomId) != kSteelclaw);
            QVERIFY(!composer.imageOfRoom(link.toRoomId).isEmpty());
        }
        QVERIFY(arrow);
        // No arrow ever hangs on a floater.
        for (const MapPictureLink& link : south.links) QVERIFY(!floating.contains(link.fromRoomId));

        // Standing in it: it is the one dashed box, above the Road to Shard.
        const MapComposition north = composer.compose(kSteelclaw, kRoadNorth);
        QVERIFY(north.currentOnPicture);
        const MapRoomBox* me = nullptr;
        const MapRoomBox* below = nullptr;
        for (const MapRoomBox& box : north.boxes) {
            if (box.roomId == kRoadNorth) me = &box;
            if (box.roomId == kRoadToShard) below = &box;
        }
        QVERIFY(me != nullptr && below != nullptr);
        QVERIFY(me->guessed);
        QVERIFY(me->y1 < below->y1);
    }

    void reportFloatingSquaresAcrossEveryPicture() {
        requirePack();
        const QString pictures = env("GRAYDR_MAP_PICTURES");
        const QString out = env("GRAYDR_MAP_RENDER_OUT");
        if (pictures.isEmpty() || out.isEmpty()) QSKIP("GRAYDR_MAP_PICTURES/OUT not set");
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        composer.setPictureDirectory(pictures);
        QDir().mkpath(out);
        QFile report(QDir(out).filePath(QStringLiteral("floating.txt")));
        QVERIFY(report.open(QIODevice::WriteOnly | QIODevice::Text));
        int totalRooms = 0, totalFloating = 0, picturesWithFloaters = 0;
        const QStringList files = QDir(pictures).entryList(
            QStringList() << "*.png" << "*.gif" << "*.jpg" << "*.jpeg", QDir::Files, QDir::Name);
        for (const QString& file : files) {
            const int rooms = pack_.roomsOnMapImage(file).size();
            if (rooms == 0) continue;
            const QSet<qint64> floating = composer.floatingSquares(file);
            totalRooms += rooms;
            totalFloating += floating.size();
            if (!floating.isEmpty()) ++picturesWithFloaters;
            QStringList ids;
            for (qint64 id : floating) ids.append(QString::number(id));
            report.write(QStringLiteral("%1\t%2\t%3\t%4\n").arg(floating.size()).arg(rooms).arg(file, ids.join(QLatin1Char(' '))).toUtf8());
        }
        report.write(QStringLiteral("TOTAL\t%1 floating of %2 squares on %3 pictures\n")
                         .arg(totalFloating).arg(totalRooms).arg(picturesWithFloaters).toUtf8());
    }

    // GRAYDR_MAP_INSPECT="a.png;b.png": render those pictures whole with
    // every data square drawn, the ones judged floating dashed, so the
    // judgement can be checked by eye, plus close-ups of the first few.
    void inspectFloatingSquares() {
        requirePack();
        const QString pictures = env("GRAYDR_MAP_PICTURES");
        const QString list = env("GRAYDR_MAP_INSPECT");
        if (pictures.isEmpty() || list.isEmpty()) QSKIP("GRAYDR_MAP_INSPECT not set");
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        composer.setPictureDirectory(pictures);
        MapPictureWindow window;
        for (const QString& file : list.split(QLatin1Char(';'), QString::SkipEmptyParts)) {
            const QSet<qint64> floating = composer.floatingSquares(file);
            QList<MapRoomBox> boxes;
            for (const GrayEngine::TravelMapPosition& room : pack_.roomsOnMapImage(file)) {
                MapRoomBox box;
                box.roomId = room.roomId;
                box.title = room.title;
                box.x1 = int(room.x1); box.y1 = int(room.y1); box.x2 = int(room.x2); box.y2 = int(room.y2);
                box.guessed = floating.contains(room.roomId);
                boxes.append(box);
            }
            window.setExits({});
            const QString stem = QStringLiteral("inspect-") + QFileInfo(file).completeBaseName().replace(QLatin1Char(' '), QLatin1Char('_')).replace(QLatin1Char(','), QString());
            window.showMap(file, QDir(pictures).filePath(file), boxes, {}, 0);
            window.resize(1600, 1200);
            render(window, stem + QStringLiteral(".png"));
            int shown = 0;
            QList<qint64> ids = floating.values();
            std::sort(ids.begin(), ids.end());
            for (qint64 id : ids) {
                if (shown++ >= 3) break;
                window.showMap(file, QDir(pictures).filePath(file), boxes, {}, id);
                window.zoomOnCurrentRoom(5.0);
                window.resize(700, 500);
                render(window, stem + QStringLiteral("-") + QString::number(id) + QStringLiteral(".png"));
            }
        }
    }

    // Every picture: every arrow, badge and tab checked for landing on a
    // drawn square or on content, written to audit.txt; close-ups of the
    // first hits and of a spread of rooms rendered for a look by eye.
    void auditEveryPicture() {
        requirePack();
        const QString pictures = env("GRAYDR_MAP_PICTURES");
        const QString out = env("GRAYDR_MAP_RENDER_OUT");
        if (pictures.isEmpty() || out.isEmpty()) QSKIP("GRAYDR_MAP_PICTURES/OUT not set");
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        composer.setPictureDirectory(pictures);
        QDir().mkpath(out);
        QFile report(QDir(out).filePath(QStringLiteral("audit.txt")));
        QVERIFY(report.open(QIODevice::WriteOnly | QIODevice::Text));
        struct Hit { QString image; qint64 room; QString what; };
        QList<Hit> hits;
        int arrows = 0, badges = 0, tabs = 0, rooms = 0;
        const QStringList files = QDir(pictures).entryList(
            QStringList() << "*.png" << "*.gif" << "*.jpg" << "*.jpeg", QDir::Files, QDir::Name);
        for (const QString& file : files) {
            if (pack_.roomsOnMapImage(file).isEmpty()) continue;
            const QImage picture(QDir(pictures).filePath(file));
            if (picture.isNull()) continue;
            const PictureProbe probe(&picture);
            const MapComposition map = composer.compose(file, 0);
            QHash<qint64, QRect> squares;
            for (const MapRoomBox& box : map.boxes)
                squares.insert(box.roomId, QRect(QPoint(box.x1, box.y1), QSize(qMax(4, box.x2 - box.x1), qMax(4, box.y2 - box.y1))));
            const auto overlapsOther = [&](const QRect& area, qint64 self) {
                for (auto it = squares.begin(); it != squares.end(); ++it)
                    if (it.key() != self && it.value().intersects(area)) return it.key();
                return qint64(0);
            };
            QSet<QString> seen;
            QHash<qint64, QList<QRect>> marks;
            QHash<qint64, QList<QPair<int, int>>> arrowSides;
            QHash<qint64, QSet<qint64>> markTargets;
            for (const MapPictureLink& link : map.links) {
                const QString key = QString::number(link.fromRoomId) + QLatin1Char('|') + link.image;
                if (seen.contains(key) || !squares.contains(link.fromRoomId)) continue;
                seen.insert(key);
                markTargets[link.fromRoomId].insert(link.toRoomId);
                const QRect square = squares.value(link.fromRoomId);
                QList<QRect> obstacles = marks.value(link.fromRoomId);
                for (auto it = squares.begin(); it != squares.end(); ++it)
                    if (it.key() != link.fromRoomId) obstacles.append(it.value());
                if (link.dx == 0 && link.dy == 0) {
                    ++badges;
                    const QRect badge = MapPlacement::badgeRect(probe, square, MapPictureWindow::badgeSize(), obstacles);
                    marks[link.fromRoomId].append(badge);
                    const qint64 other = overlapsOther(badge, link.fromRoomId);
                    if (other) hits.append({file, link.fromRoomId, QStringLiteral("badge on square %1").arg(other)});
                    else if (probe.content(badge) > 0.6) hits.append({file, link.fromRoomId, QStringLiteral("badge on content (%1)").arg(link.command)});
                } else {
                    ++arrows;
                    const QRect arrow = MapPictureWindow::arrowBounds(square, link.dx, link.dy);
                    marks[link.fromRoomId].append(arrow);
                    arrowSides[link.fromRoomId].append(qMakePair(link.dx, link.dy));
                    const qint64 other = overlapsOther(arrow, link.fromRoomId);
                    if (other) hits.append({file, link.fromRoomId, QStringLiteral("arrow %1,%2 on square %3").arg(link.dx).arg(link.dy).arg(other)});
                }
            }
            for (auto it = squares.begin(); it != squares.end(); ++it) {
                ++rooms;
                const QRect ring = it.value().adjusted(-4, -4, 4, 4);
                QList<QRect> obstacles = marks.value(it.key());
                for (auto other = squares.begin(); other != squares.end(); ++other)
                    if (other.key() != it.key()) obstacles.append(other.value());
                const QList<QPair<int, int>> sides = arrowSides.value(it.key());
                QList<QPair<int, int>> taken = sides;
                const QList<MapExit> exits = composer.exits(it.key());
                for (const MapExit& exit : exits)
                    if (exit.compass) taken.append(qMakePair(exit.dx, exit.dy));
                for (const MapExit& exit : exits) {
                    if (markTargets.value(it.key()).contains(exit.toRoomId)) continue;
                    if (squares.contains(exit.toRoomId)
                            && MapPictureWindow::destinationAdjacent(ring, squares.value(exit.toRoomId)))
                        continue;
                    ++tabs;
                    QRect tab;
                    if (exit.compass) {
                        const int past = sides.contains(qMakePair(exit.dx, exit.dy)) ? 16 + 6 : 0;
                        tab = MapPlacement::compassTabRect(ring, MapPictureWindow::tabSize(exit.label),
                                                           MapPictureWindow::tabGap(), past, exit.dx, exit.dy, obstacles);
                    } else {
                        int dx = 0, dy = 0;
                        tab = MapPlacement::tabRect(probe, ring, MapPictureWindow::tabSize(exit.label),
                                                    MapPictureWindow::tabGap(), taken, obstacles, &dx, &dy);
                        taken.append(qMakePair(dx, dy));
                    }
                    obstacles.append(tab);
                    const qint64 other = overlapsOther(tab, it.key());
                    if (other) hits.append({file, it.key(), QStringLiteral("tab %1 on square %2").arg(exit.label).arg(other)});
                    else if (!exit.compass && probe.content(tab) > 0.6) hits.append({file, it.key(), QStringLiteral("tab %1 on content").arg(exit.label)});
                }
            }
        }
        for (const Hit& hit : hits)
            report.write(QStringLiteral("%1\t%2\t%3\n").arg(hit.image).arg(hit.room).arg(hit.what).toUtf8());
        report.write(QStringLiteral("TOTAL\t%1 hits; %2 arrows, %3 badges, %4 tabs over %5 rooms\n")
                         .arg(hits.size()).arg(arrows).arg(badges).arg(tabs).arg(rooms).toUtf8());
        report.close();

        // Close-ups: the first hits, then a spread of rooms across maps.
        MapPictureWindow window;
        window.resize(700, 500);
        int shown = 0;
        for (const Hit& hit : hits) {
            if (shown++ >= 12) break;
            const MapComposition map = composer.compose(hit.image, hit.room);
            window.setExits(composer.exits(hit.room));
            window.showMap(hit.image, QDir(pictures).filePath(hit.image), map.boxes, map.links, hit.room);
            window.zoomOnCurrentRoom(4.0);
            render(window, QStringLiteral("hit-%1-%2.png").arg(shown).arg(hit.room));
        }
        int sample = 0, counter = 0;
        for (const QString& file : files) {
            const QList<GrayEngine::TravelMapPosition> onIt = pack_.roomsOnMapImage(file);
            for (const GrayEngine::TravelMapPosition& room : onIt) {
                if (++counter % 700 != 0) continue;
                const MapComposition map = composer.compose(file, room.roomId);
                if (!map.currentOnPicture) continue;
                window.setExits(composer.exits(room.roomId));
                window.showMap(file, QDir(pictures).filePath(file), map.boxes, map.links, room.roomId);
                window.zoomOnCurrentRoom(3.0);
                render(window, QStringLiteral("sample-%1-%2.png").arg(++sample).arg(room.roomId));
            }
        }
    }

    void renderSteelclaw() {
        requirePack();
        const QString pictures = env("GRAYDR_MAP_PICTURES");
        if (pictures.isEmpty()) QSKIP("GRAYDR_MAP_PICTURES not set");
        GrayEngine::RoomMarkStore marks;
        MapComposer composer(&pack_, &marks);
        composer.setPictureDirectory(pictures);
        MapPictureWindow window;
        window.resize(1100, 820);

        // On the Road to Shard: N tab, SW tab, and the arrow north onto the
        // gondola map under the artist's "go N" text.
        {
            const MapComposition map = composer.compose(kSteelclaw, kRoadToShard);
            window.setExits(composer.exits(kRoadToShard));
            window.showMap(kSteelclaw, QDir(pictures).filePath(kSteelclaw), map.boxes, map.links, kRoadToShard);
            window.setNeighbourMaps(map.neighbours);
            render(window, QStringLiteral("steelclaw-road-to-shard.png"));
            window.zoomOnCurrentRoom(4.0);
            render(window, QStringLiteral("steelclaw-road-to-shard-zoom.png"));
            window.zoomOnCurrentRoom(1.0);
        }
        // In the floating road room: the one dashed box, ringed, above.
        {
            const MapComposition map = composer.compose(kSteelclaw, kRoadNorth);
            window.setExits(composer.exits(kRoadNorth));
            window.showMap(kSteelclaw, QDir(pictures).filePath(kSteelclaw), map.boxes, map.links, kRoadNorth);
            window.zoomOnCurrentRoom(4.0);
            render(window, QStringLiteral("steelclaw-road-north-zoom.png"));
            window.zoomOnCurrentRoom(1.0);
        }
        // Grassy Road and its yard.
        {
            const MapComposition map = composer.compose(kSteelclaw, kGrassyRoad);
            window.setExits(composer.exits(kGrassyRoad));
            window.showMap(kSteelclaw, QDir(pictures).filePath(kSteelclaw), map.boxes, map.links, kGrassyRoad);
            window.zoomOnCurrentRoom(4.0);
            render(window, QStringLiteral("steelclaw-grassy-road-zoom.png"));
            window.zoomOnCurrentRoom(1.0);
            qint64 yard = 0;
            for (const GrayEngine::TravelEdge& edge : pack_.graph().edgesFrom(kGrassyRoad))
                if (composer.imageOfRoom(edge.toRoomId).isEmpty()) yard = edge.toRoomId;
            const MapComposition inYard = composer.compose(kSteelclaw, yard);
            window.setExits(composer.exits(yard));
            window.showMap(kSteelclaw, QDir(pictures).filePath(kSteelclaw), inYard.boxes, inYard.links, yard);
            window.zoomOnCurrentRoom(4.0);
            render(window, QStringLiteral("steelclaw-in-yard-zoom.png"));
            window.zoomOnCurrentRoom(1.0);
        }
        // The gondola map at Dragon's Breath Forest, Edge of the Wood, and
        // at the crevice and the frame: the "go" badges.
        {
            const QString gondola = QStringLiteral("Ilithi, 64, STR south of gondola.png");
            int n = 0;
            for (const GrayEngine::TravelMapPosition& room : pack_.roomsOnMapImage(gondola)) {
                bool goOff = false;
                for (const MapPictureLink& link : composer.compose(gondola, 0).links)
                    if (link.fromRoomId == room.roomId && link.dx == 0 && link.dy == 0) goOff = true;
                if (!goOff && !room.title.contains(QStringLiteral("Edge of the Wood"))) continue;
                const MapComposition map = composer.compose(gondola, room.roomId);
                if (!map.currentOnPicture) continue;
                window.setExits(composer.exits(room.roomId));
                window.showMap(gondola, QDir(pictures).filePath(gondola), map.boxes, map.links, room.roomId);
                window.zoomOnCurrentRoom(4.0);
                render(window, QStringLiteral("gondola-%1-%2.png").arg(++n).arg(room.roomId));
                if (n >= 8) break;
            }
        }
        // A map looked at from the Look at: row (not on it): whole.
        {
            const MapComposition map = composer.compose(kSteelclaw, kRoadToShard);
            if (!map.neighbours.isEmpty()) {
                const QString next = map.neighbours.first().first;
                const MapComposition nextMap = composer.compose(next, kRoadToShard);
                window.setExits({});
                window.showMap(next, QDir(pictures).filePath(next), nextMap.boxes, nextMap.links, kRoadToShard);
                window.setNeighbourMaps(nextMap.neighbours);
                render(window, QStringLiteral("neighbour-from-steelclaw.png"));
            }
        }
    }
};

QTEST_MAIN(EngineMapWindowTest)
#include "tst_engine_map_window.moc"
