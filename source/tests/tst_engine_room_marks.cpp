#include <QtTest/QtTest>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "drawnmap.h"
#include "roommarks.h"
#include "travelaction.h"
#include "travelgraph.h"

using namespace GrayEngine;

namespace {

TravelRoom room(qint64 id, const QString& title = QString())
{
    TravelRoom r;
    r.roomId = id;
    r.title = title.isEmpty() ? QStringLiteral("Room %1").arg(id) : title;
    return r;
}

TravelEdge direction(qint64 from, qint64 to, TravelDirection d)
{
    TravelEdge e;
    e.fromRoomId = from;
    e.toRoomId = to;
    e.action.kind = TravelActionKind::Direction;
    e.action.direction = d;
    e.cost.ms = 1000;
    e.cost.provenance = TravelCostProvenance::Estimated;
    return e;
}

TravelEdge go(qint64 from, qint64 to, TravelActionKind kind, const QString& text)
{
    TravelEdge e;
    e.fromRoomId = from;
    e.toRoomId = to;
    e.action.kind = kind;
    e.action.text = text;
    e.cost.ms = 1000;
    e.cost.provenance = TravelCostProvenance::Estimated;
    return e;
}

const DrawnRoom* find(const DrawnMap& map, qint64 id)
{
    for (const DrawnRoom& r : map.rooms)
        if (r.roomId == id) return &r;
    return nullptr;
}

const DrawnLink* link(const DrawnMap& map, qint64 a, qint64 b)
{
    for (const DrawnLink& l : map.links)
        if ((l.fromRoomId == a && l.toRoomId == b) || (l.fromRoomId == b && l.toRoomId == a))
            return &l;
    return nullptr;
}

} // namespace

class EngineRoomMarksTest : public QObject {
    Q_OBJECT

private slots:
    void storeRemembersMarksAcrossReloadAndMergesOtherWriters() {
        QTemporaryDir dir;
        const QString path = dir.path() + QStringLiteral("/logs/map-room-marks.json");
        RoomMarkStore store;
        store.setPath(path);
        QVERIFY(store.load());
        QVERIFY(store.mark(100, RoomMark::Water));
        QVERIFY(!store.mark(100, RoomMark::Water));
        QVERIFY(store.mark(200, RoomMark::Dark));
        QVERIFY(store.isWater(100));
        QVERIFY(!store.isWater(200));
        QVERIFY(store.isDark(200));

        RoomMarkStore again;
        again.setPath(path);
        QVERIFY(again.load());
        QVERIFY(again.isWater(100));
        QVERIFY(again.isDark(200));

        // Another GrayDR wrote a mark meanwhile: a save folds it in.
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("{\"water\":[100,300],\"dark\":[200]}");
        file.close();
        QVERIFY(store.mark(400, RoomMark::Water));
        QVERIFY(store.isWater(300));
        RoomMarkStore third;
        third.setPath(path);
        QVERIFY(third.load());
        QVERIFY(third.isWater(300));
        QVERIFY(third.isWater(400));
        QVERIFY(third.isDark(200));

        // Picture-read water lives under its own key, so it can be wiped
        // without touching what the game said; it still shows as water.
        QCOMPARE(third.markMany({500, 600, 600}, RoomMark::WaterFromPicture), 2);
        QVERIFY(third.isWater(500));
        QVERIFY(third.waterRooms().contains(600));
        QFile written(path);
        QVERIFY(written.open(QIODevice::ReadOnly));
        const QJsonObject object = QJsonDocument::fromJson(written.readAll()).object();
        QCOMPARE(object.value(QStringLiteral("water_from_pictures")).toArray().size(), 2);
        QCOMPARE(object.value(QStringLiteral("water")).toArray().size(), 3);
    }

    void wadeLineMarksTheRoomYouArriveIn() {
        RoomMarkStore store;
        RoomMarkWatcher watcher(&store);
        watcher.onRoomObserved(10);
        watcher.onCommandDispatched(QStringLiteral("north"));
        watcher.onGameLine(QStringLiteral("You wade north, moving sideways to the swift current."));
        QVERIFY(watcher.waterPending());
        watcher.onRoomObserved(11);
        QVERIFY(!watcher.waterPending());
        QVERIFY(store.isWater(11));
        QVERIFY(!store.isWater(10));

        watcher.onCommandDispatched(QStringLiteral("west"));
        watcher.onGameLine(QStringLiteral("You splash west, moving sideways to the light current."));
        watcher.onRoomObserved(12);
        QVERIFY(store.isWater(12));

        // A line about someone else is never a mark.
        watcher.onCommandDispatched(QStringLiteral("east"));
        watcher.onGameLine(QStringLiteral("Paladin Paff swims south, moving sideways to the swift current."));
        QVERIFY(!watcher.waterPending());
        watcher.onRoomObserved(13);
        QVERIFY(!store.isWater(13));

        // A wade line with no room after it dies at the next move.
        watcher.onGameLine(QStringLiteral("You wade east, moving sideways to the light current."));
        watcher.onCommandDispatched(QStringLiteral("south"));
        QVERIFY(!watcher.waterPending());
        watcher.onRoomObserved(14);
        QVERIFY(!store.isWater(14));
    }

    void bareSwimMarksTheRoomYouStandIn() {
        RoomMarkStore store;
        RoomMarkWatcher watcher(&store);
        watcher.onRoomObserved(20);
        watcher.onCommandDispatched(QStringLiteral("swim"));
        watcher.onGameLine(QStringLiteral("You swim about in lazy circles."));
        QVERIFY(store.isWater(20));
        QVERIFY(!watcher.waterPending());
        watcher.onRoomObserved(21);
        watcher.onCommandDispatched(QStringLiteral("swim"));
        watcher.onGameLine(QStringLiteral("There isn't any way to do that here."));
        QVERIFY(!store.isWater(21));
    }

    void darknessMarksTheRoomRevealedByLookingWithALight() {
        RoomMarkStore store;
        RoomMarkWatcher watcher(&store);
        watcher.onRoomObserved(30);
        watcher.onCommandDispatched(QStringLiteral("north"));
        watcher.onGameLine(QStringLiteral("It's pitch dark and you can't see a thing!"));
        QVERIFY(watcher.darkPending());
        // The dark room re-announces the lit room's number: not a room.
        watcher.onRoomObserved(30);
        QVERIFY(watcher.darkPending());
        watcher.onCommandDispatched(QStringLiteral("light orb"));
        watcher.onCommandDispatched(QStringLiteral("l"));
        watcher.onRoomObserved(31);
        QVERIFY(!watcher.darkPending());
        QVERIFY(store.isDark(31));
        QVERIFY(!store.isDark(30));
    }

    void walkingOnInTheDarkDropsTheMark() {
        RoomMarkStore store;
        RoomMarkWatcher watcher(&store);
        watcher.onRoomObserved(40);
        watcher.onCommandDispatched(QStringLiteral("north"));
        watcher.onGameLine(QStringLiteral("It's pitch dark and you can't see a thing!"));
        watcher.onCommandDispatched(QStringLiteral("north"));
        QVERIFY(!watcher.darkPending());
        watcher.onRoomObserved(42);
        QVERIFY(!store.isDark(42));
    }

    void drawnMapPlacesRoomsByDirectionAndWritesOddMovesOnTheLine() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 6; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);
        QVERIFY(graph.addEdge(direction(1, 2, TravelDirection::North)).accepted);
        QVERIFY(graph.addEdge(direction(2, 1, TravelDirection::South)).accepted);
        QVERIFY(graph.addEdge(go(2, 3, TravelActionKind::Climb, QStringLiteral("ladder"))).accepted);
        QVERIFY(graph.addEdge(go(3, 2, TravelActionKind::Climb, QStringLiteral("down ladder"))).accepted);
        QVERIFY(graph.addEdge(direction(1, 4, TravelDirection::East)).accepted);
        QVERIFY(graph.addEdge(direction(4, 5, TravelDirection::East)).accepted);  // 4 is on a picture
        QVERIFY(graph.addEdge(direction(1, 6, TravelDirection::Up)).accepted);

        RoomMarkStore marks;
        marks.mark(2, RoomMark::Water);
        marks.mark(3, RoomMark::Dark);
        const auto imageOf = [](qint64 id) {
            return id == 4 || id == 5 ? QStringLiteral("town.png") : QString();
        };
        const DrawnMap map = buildDrawnMap(graph, 1, imageOf, &marks);

        QCOMPARE(map.rootRoomId, qint64(1));
        QVERIFY(map.contains(1));
        QVERIFY(map.contains(2));
        QVERIFY(map.contains(3));
        QVERIFY(map.contains(4));      // boundary square
        QVERIFY(!map.contains(5));     // beyond the boundary: not expanded
        QVERIFY(map.contains(6));

        QCOMPARE(find(map, 1)->column, 0);
        QCOMPARE(find(map, 1)->row, 0);
        QCOMPARE(find(map, 2)->column, 0);
        QCOMPARE(find(map, 2)->row, -1);
        QCOMPARE(find(map, 4)->column, 1);
        QCOMPARE(find(map, 4)->row, 0);
        QCOMPARE(find(map, 4)->image, QStringLiteral("town.png"));
        QVERIFY(find(map, 2)->water);
        QVERIFY(find(map, 3)->dark);
        QVERIFY(!find(map, 1)->water);

        // Up leans up-right of its room; east already took (1,0).
        QCOMPARE(find(map, 6)->column, 1);
        QCOMPARE(find(map, 6)->row, -1);

        QVERIFY(link(map, 1, 2) != nullptr);
        QVERIFY(link(map, 1, 2)->label.isEmpty());
        QVERIFY(link(map, 2, 3) != nullptr);
        QCOMPARE(link(map, 2, 3)->label, QStringLiteral("climb ladder / climb down ladder"));
        QCOMPARE(link(map, 1, 6)->label, QStringLiteral("up"));
        // One line per pair, never two.
        int pairs = 0;
        for (const DrawnLink& l : map.links)
            if ((l.fromRoomId == 1 && l.toRoomId == 2) || (l.fromRoomId == 2 && l.toRoomId == 1)) ++pairs;
        QCOMPARE(pairs, 1);
    }

    void drawnMapStopsAtTheRoomCap() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 50; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);
        for (qint64 id = 1; id < 50; ++id)
            QVERIFY(graph.addEdge(direction(id, id + 1, TravelDirection::East)).accepted);
        const DrawnMap map = buildDrawnMap(graph, 1, {}, nullptr, 10);
        QCOMPARE(map.rooms.size(), 10);
        QVERIFY(map.contains(10));
        QVERIFY(!map.contains(11));
    }

    void twoRoomsWantingOneCellShareTheNeighbourhood() {
        TravelGraph graph;
        for (qint64 id = 1; id <= 3; ++id)
            QVERIFY(graph.addRoom(room(id)).accepted);
        QVERIFY(graph.addEdge(direction(1, 2, TravelDirection::North)).accepted);
        QVERIFY(graph.addEdge(go(1, 3, TravelActionKind::Go, QStringLiteral("gate"))).accepted);
        QVERIFY(graph.addEdge(go(3, 2, TravelActionKind::Go, QStringLiteral("arch"))).accepted);
        const DrawnMap map = buildDrawnMap(graph, 1, {}, nullptr);
        QCOMPARE(map.rooms.size(), 3);
        const DrawnRoom* a = find(map, 2);
        const DrawnRoom* b = find(map, 3);
        QVERIFY(a->column != b->column || a->row != b->row);
        QCOMPARE(link(map, 1, 3)->label, QStringLiteral("go gate"));
        QCOMPARE(link(map, 3, 2)->label, QStringLiteral("go arch"));
    }
};

QTEST_GUILESS_MAIN(EngineRoomMarksTest)
#include "tst_engine_room_marks.moc"
