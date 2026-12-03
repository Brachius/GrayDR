#include <QtTest/QtTest>

#include <QFile>
#include <QSignalSpy>

#include "gamedatacontainer.h"
#include "parsersignalbridge.h"
#include "sessionstate.h"
#include "xml/xmlparserthread.h"

class EngineRoomTest : public QObject {
    Q_OBJECT

private slots:
    void preservesRoomSnapshotFromRecordedProtocolOutput() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-flowered-path.xml");
        QVERIFY2(!fixturePath.isEmpty(), "room fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        QCOMPARE(bridge.state().roomTitle(),
                 QString("[Jademist River, A Flowered Path]"));
        QCOMPARE(bridge.state().roomNumber(), QString("2030044"));
        QVERIFY(bridge.state().roomDescription().contains("well-tended path"));
        QCOMPARE(bridge.state().roomObjects(), QString("You also see a sturdy white bridge."));
        QCOMPARE(bridge.state().roomPlayers(), QString());
        QVERIFY(bridge.state().roomExits().contains("east"));
        const GrayEngine::RoomRecord typed = bridge.state().roomRecord();
        QCOMPARE(typed.metadata.schemaVersion, 1);
        QCOMPARE(typed.metadata.provenance, QStringLiteral("parser"));
        QVERIFY(typed.metadata.complete);
        QCOMPARE(typed.number, QStringLiteral("2030044"));
        QCOMPARE(typed.exitDirections, QStringList() << QStringLiteral("east"));
    }

    void stripsMarkupAndDecodesRoomText() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-markup-entities.xml");
        QVERIFY2(!fixturePath.isEmpty(), "markup room fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        QCOMPARE(bridge.state().roomNumber(), QString("2099001"));
        QCOMPARE(bridge.state().roomDescription(),
                 QString("A bright & quiet room with polished stone floors."));
        // The apostrophe must survive the parser's HTML escaping round-trip
        // (plainToHtml writes &apos;); scripts match literal "vela'tohr".
        QCOMPARE(bridge.state().roomObjects(),
                 QString("You see a brass key and an ethereal vela'tohr thicket."));
        QCOMPARE(bridge.state().roomPlayers(), QString("Also here: a weary traveler."));
        QCOMPARE(bridge.state().roomExits(), QString("Obvious exits: north, southwest."));
        QCOMPARE(bridge.state().roomExtra(),
                 QString("A sign reads \"Mind the gap\" & keep west."));
    }

    // Verbatim login-time room block captured live 2026-08-13 (Dehaka,
    // FLAG ShowRoomID ON). The uid arrives as <nav rm>, in both streamWindow
    // subtitles, and in the roomName style text; the engine must surface it.
    void extractsRoomNumberFromLiveLoginCapture() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-login-2026-capture.xml");
        QVERIFY2(!fixturePath.isEmpty(), "login capture fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        QCOMPARE(bridge.state().roomTitle(),
                 QString("[The Crossing, Town Green North]"));
        QCOMPARE(bridge.state().roomNumber(), QString("10028"));
        QVERIFY(bridge.state().roomDescription().contains("bent grass"));
        QVERIFY(bridge.state().roomExits().contains("southwest"));
    }

    // Live 2026-09-08 (Braxa, Wyvern Mountain, verbatim chunks): the game
    // sent `<popStream/><pushStream id="combat"/><prompt/>` and never
    // popped that push in the chunk. The parser used to hold everything
    // after it until an unrelated pop arrived 600 ms later, then parsed
    // the two room blocks that had arrived in between as combat-stream
    // text: no nav/compass events, the room number stuck two rooms back,
    // travel timed out and re-planned from the wrong room. A prompt ends
    // an open stream (Lich fires every tag event regardless of stream).
    void openCombatStreamDoesNotSwallowTheRoomsThatFollow() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);
        QSignalSpy pushSpy(&parser, &XmlParserThread::roomPushCompleted);
        QSignalSpy textSpy(&parser, &XmlParserThread::writeText);

        for (int chunk = 1; chunk <= 3; ++chunk) {
            const QString fixturePath = QFINDTESTDATA(
                QStringLiteral("fixtures/stream-open-room-%1.xml").arg(chunk));
            QVERIFY2(!fixturePath.isEmpty(), "stream-open-room fixture was not found");
            QFile fixture(fixturePath);
            QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));
            QByteArray payload = fixture.readAll();
            payload.replace("\n", "\r\n");
            parser.onProcess(payload);
            if (chunk == 1) {
                // The plain line after the open push is game text, not
                // held: nothing waits for a pop that never comes.
                bool sawVilhja = false;
                for (const QList<QVariant>& call : textSpy) {
                    if (call.at(0).toByteArray().contains("Vilhja begins"))
                        sawVilhja = true;
                }
                QVERIFY2(sawVilhja, "text after the open push was held back");
            }
            if (chunk == 2) {
                QCOMPARE(bridge.state().roomNumber(), QString("2114252"));
                QCOMPARE(pushSpy.count(), 1);
                QCOMPARE(pushSpy.at(0).at(0).toString(), QString("2114252"));
            }
        }
        QCOMPARE(bridge.state().roomNumber(), QString("2114251"));
        QCOMPARE(pushSpy.count(), 2);
        QCOMPARE(pushSpy.at(1).at(0).toString(), QString("2114251"));
        QVERIFY(bridge.state().roomExits().contains("northwest"));
        QVERIFY(roomSpy.count() >= 2);
    }

    // Tirax 2026-12-02, verbatim chunks: from the empty Ascendant Tier into
    // the Copper Workroom, where Calahaan was enchanting. The room used to be
    // published after EVERY component, so the first publish (after the
    // description) carried the new number with the last room's empty player
    // list; travel took that number as arrival and the room search saw
    // nobody. A room arriving after <nav> is now published once, whole, at
    // its compass: no observer may ever see 2026407 without Calahaan.
    void aRoomIsNeverSeenWithTheLastRoomsPlayers() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QStringList events;
        connect(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated, this,
                [&events, &bridge]() {
            events << QStringLiteral("room %1 [%2]")
                .arg(bridge.state().roomNumber(), bridge.state().roomPlayers());
        });
        connect(&parser, &XmlParserThread::roomPushCompleted, this,
                [&events](QString room) { events << QStringLiteral("push %1").arg(room); });

        for (int chunk = 1; chunk <= 2; ++chunk) {
            const QString fixturePath = QFINDTESTDATA(
                QStringLiteral("fixtures/room-occupied-arrival-%1.xml").arg(chunk));
            QVERIFY2(!fixturePath.isEmpty(), "room-occupied-arrival fixture was not found");
            QFile fixture(fixturePath);
            QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));
            QByteArray payload = fixture.readAll();
            payload.replace("\n", "\r\n");
            parser.onProcess(payload);
        }
        int firstWorkroom = -1;
        int workroomPush = -1;
        for (int index = 0; index < events.size(); ++index) {
            const QString& event = events.at(index);
            if (event.startsWith(QStringLiteral("room 2026407"))) {
                QVERIFY2(event == QStringLiteral("room 2026407 [Also here: Calahaan.]"),
                         qPrintable(events.join(QStringLiteral(" | "))));
                if (firstWorkroom < 0) firstWorkroom = index;
            }
            if (event == QStringLiteral("push 2026407")) workroomPush = index;
        }
        QVERIFY2(firstWorkroom >= 0, qPrintable(events.join(QStringLiteral(" | "))));
        // The whole room is out before the push that frees a burst slot.
        QVERIFY2(workroomPush > firstWorkroom, qPrintable(events.join(QStringLiteral(" | "))));
        QCOMPARE(bridge.state().roomPlayers(), QString("Also here: Calahaan."));

        // Someone walking in (no <nav>) still updates the room at once.
        events.clear();
        parser.onProcess(QByteArray(
            "<component id='room players'>Also here: Calahaan and Kweldwaerd.</component>\r\n"));
        QCOMPARE(bridge.state().roomPlayers(), QString("Also here: Calahaan and Kweldwaerd."));
        QVERIFY(!events.isEmpty());

        // A room that never sends its compass is still published, at the
        // prompt that ends it - never held for good.
        parser.onProcess(QByteArray(
            "<nav rm='2026408'/>\r\n"
            "<component id='room desc'>A bare room.</component>\r\n"
            "<component id='room players'></component>\r\n"
            "<prompt time=\"1796243124\">&gt;</prompt>\r\n"));
        QCOMPARE(bridge.state().roomNumber(), QString("2026408"));
        QCOMPARE(bridge.state().roomPlayers(), QString());
    }

    // A stream split by the network with NO prompt in between still
    // waits for its pop: an inventory list must arrive whole.
    void splitInventoryStreamStillArrivesWhole() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        QSignalSpy inventorySpy(&parser, &XmlParserThread::updateInventory);
        parser.onProcess(QByteArray(
            "<pushStream id='inv'/>Your worn items are:\r\n  a wizened dragon\r\n"));
        QCOMPARE(inventorySpy.count(), 0);
        parser.onProcess(QByteArray(
            "  a time-worn bracer\r\n<popStream/>\r\n<prompt time=\"1\">&gt;</prompt>\r\n"));
        QCOMPARE(inventorySpy.count(), 1);
        const QStringList inventory = inventorySpy.at(0).at(0).toStringList();
        QVERIFY2(inventory.join("|").contains("time-worn bracer"),
                 qPrintable(inventory.join("|")));
    }

    // With the ShowRoomID display flag off, no visible form carries the
    // room id; <nav rm='...'/> must supply it on its own.
    void extractsRoomNumberFromNavTagAlone() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-nav-only.xml");
        QVERIFY2(!fixturePath.isEmpty(), "nav-only fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        QCOMPARE(bridge.state().roomTitle(),
                 QString("[The Crossing, Clanthew Boulevard]"));
        QCOMPARE(bridge.state().roomNumber(), QString("10062"));
    }

    void derivesRoomNumberAndEmptyExitsFromTitleOnly() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-no-exits-title-only.xml");
        QVERIFY2(!fixturePath.isEmpty(), "title-only room fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        QCOMPARE(bridge.state().roomTitle(), QString("[An Empty Clearing]"));
        QCOMPARE(bridge.state().roomNumber(), QString("2099002"));
        QCOMPARE(bridge.state().roomExitDirections(), QStringList());
        QCOMPARE(bridge.state().roomExits(), QString("Obvious exits: none."));
    }

    void preservesStructuredPlayerNpcAndObjectRosters() {
        const QString fixturePath = QFINDTESTDATA(
            "fixtures/room-structured-rosters.xml");
        QVERIFY2(!fixturePath.isEmpty(), "structured room fixture was not found");
        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy roomSpy(&bridge, &GrayEngine::ParserSignalBridge::roomUpdated);
        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QVERIFY(roomSpy.count() > 0);
        const GrayEngine::RoomRecord room = bridge.state().roomRecord();
        QCOMPARE(room.playerRoster.size(), 2);
        QCOMPARE(room.playerRoster.at(0).displayName, QStringLiteral("Alaint"));
        QVERIFY(room.playerRoster.at(0).sitting);
        QCOMPARE(room.playerRoster.at(1).displayName, QStringLiteral("Brachius"));
        QVERIFY(room.playerRoster.at(1).prone);
        QCOMPARE(room.npcRoster.size(), 2);
        QCOMPARE(room.npcRoster.at(0).displayName,
                 QStringLiteral("a scarred goblin"));
        QVERIFY(!room.npcRoster.at(0).dead);
        QCOMPARE(room.npcRoster.at(1).displayName,
                 QStringLiteral("a tired troll"));
        QVERIFY(room.npcRoster.at(1).dead);
        QCOMPARE(room.objectRoster.size(), 1);
        QCOMPARE(room.objectRoster.at(0).displayName,
                 QStringLiteral("a waste bucket"));
    }

    void joinsRepeatedCreatureOccurrencesByOrderAcrossChunkBoundaries() {
        const QByteArray payload =
            "<nav rm='4242'/><component id='room objs'>You also see "
            "<pushBold/>a void-black umbral moth<popBold/>, "
            "<pushBold/>a void-black umbral moth<popBold/> which appears dead."
            "</component><crtrStatus exist='101' hostile='1'/>"
            "<crtrStatus exist='202' hostile='1' dead='1' prone='1'/>"
            "<prompt time='1000'>&gt;</prompt>";

        QList<QList<QByteArray>> chunkings;
        chunkings.append({payload});
        QList<QByteArray> byteChunks;
        for (char byte : payload) byteChunks.append(QByteArray(1, byte));
        chunkings.append(byteChunks);
        const QList<QByteArray> needles = {
            QByteArray("room objs"), QByteArray("void-black"),
            QByteArray("<crtrStatus exist='202'"), QByteArray("exist='202'"),
            QByteArray("dead='1'"), QByteArray("<prompt")
        };
        for (const QByteArray& needle : needles) {
            const int position = payload.indexOf(needle);
            QVERIFY(position >= 0);
            if (position > 0) {
                chunkings.append({payload.left(position + 2),
                                  payload.mid(position + 2)});
            }
        }

        for (const QList<QByteArray>& chunks : chunkings) {
            QObject owner;
            GameDataContainer* data = GameDataContainer::Create(&owner);
            XmlParserThread parser(&owner, data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, &owner);
            QSignalSpy creatureSpy(
                &bridge, &GrayEngine::ParserSignalBridge::creaturesChanged);
            for (const QByteArray& chunk : chunks) parser.onProcess(chunk);

            QCOMPARE(creatureSpy.count(), 1);
            const GrayEngine::RoomRecord room = bridge.state().roomRecord();
            QCOMPARE(room.npcRoster.size(), 2);
            QCOMPARE(room.npcRoster.at(0).observedId, QStringLiteral("101"));
            QVERIFY(!room.npcRoster.at(0).dead);
            QCOMPARE(room.npcRoster.at(1).observedId, QStringLiteral("202"));
            QVERIFY(room.npcRoster.at(1).dead);
            const auto creatures = bridge.state().creatures();
            QCOMPARE(creatures.size(), 2);
            QVERIFY(creatures.at(0).identityKnown);
            QCOMPARE(creatures.at(0).displayName,
                     QStringLiteral("a void-black umbral moth"));
            QCOMPARE(creatures.at(0).noun, QStringLiteral("moth"));
            QCOMPARE(creatures.at(1).existId, QStringLiteral("202"));
            QVERIFY(creatures.at(1).flag(QStringLiteral("dead")));
            QCOMPARE(creatures.at(1).roomUid, QStringLiteral("4242"));
        }
    }
};

// Guiless: no windows, so no Qt platform plugin is needed to run this
// binary outside the tool's environment.
QTEST_GUILESS_MAIN(EngineRoomTest)
#include "tst_engine_room.moc"
