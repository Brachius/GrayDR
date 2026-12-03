#include <QtTest/QtTest>

#include <QFile>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>

#include "captureproxy.h"
#include "fixturemanifest.h"
#include "gamedatacontainer.h"
#include "parsersignalbridge.h"
#include "protocolreplay.h"
#include "xml/xmlparserthread.h"

class EngineDevLabTest : public QObject {
    Q_OBJECT

private slots:
    void validatesFixtureProvenanceAndHashes() {
        const QString manifest = QFINDTESTDATA("fixtures/manifest.json");
        QVERIFY2(!manifest.isEmpty(), "fixture manifest was not found");
        QStringList files;
        QString error;
        QVERIFY2(GrayEngine::FixtureManifest::validate(manifest, &files, &error), qPrintable(error));
        QCOMPARE(files.size(), 7);
        QVERIFY(files.contains(QStringLiteral("room-flowered-path.xml")));
        QVERIFY(files.contains(QStringLiteral("skills-legacy-reference.xml")));
    }

    void rejectsTamperedFixture() {
        const QString manifestPath = QFINDTESTDATA("fixtures/manifest.json");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QFile sourceManifest(manifestPath);
        QVERIFY(sourceManifest.copy(temporary.filePath("manifest.json")));

        const QString fixturePath = QFINDTESTDATA("fixtures/combat-vitals-status.xml");
        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QFile changed(temporary.filePath("combat-vitals-status.xml"));
        QVERIFY(changed.open(QIODevice::WriteOnly));
        changed.write(fixture.readAll());
        changed.write("tampered");
        changed.close();

        QString error;
        QVERIFY(!GrayEngine::FixtureManifest::validate(temporary.filePath("manifest.json"), nullptr, &error));
        QVERIFY(error.contains(QStringLiteral("hash mismatch")));
    }

    void createsDeterministicReplayChunks() {
        const QByteArray payload("abcdefghijklmnopqrstuvwxyz");
        const QList<QByteArray> whole = GrayEngine::ProtocolReplay::chunks(
            payload, GrayEngine::ProtocolReplay::ChunkMode::Whole);
        QCOMPARE(whole.size(), 1);
        QCOMPARE(whole.first(), payload);

        const QList<QByteArray> fixed = GrayEngine::ProtocolReplay::chunks(
            payload, GrayEngine::ProtocolReplay::ChunkMode::Fixed, 4);
        QCOMPARE(fixed.size(), 7);
        QCOMPARE(join(fixed), payload);

        const QList<QByteArray> randomA = GrayEngine::ProtocolReplay::chunks(
            payload, GrayEngine::ProtocolReplay::ChunkMode::SeededRandom, 7, 42);
        const QList<QByteArray> randomB = GrayEngine::ProtocolReplay::chunks(
            payload, GrayEngine::ProtocolReplay::ChunkMode::SeededRandom, 7, 42);
        QCOMPARE(randomA, randomB);
        QCOMPARE(join(randomA), payload);
    }

    void roundTripsBidirectionalCapture() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        GrayEngine::CaptureFile capture;
        capture.provenance = QStringLiteral("synthetic");
        capture.sanitized = true;
        capture.description = QStringLiteral("unit test");
        GrayEngine::CaptureEvent outbound;
        outbound.offsetMilliseconds = 0;
        outbound.direction = QStringLiteral("outbound");
        outbound.payload = QByteArray("look\r\n");
        capture.events.append(outbound);
        GrayEngine::CaptureEvent inbound;
        inbound.offsetMilliseconds = 12;
        inbound.direction = QStringLiteral("inbound");
        inbound.payload = QByteArray("<prompt>></prompt>");
        capture.events.append(inbound);

        QString error;
        const QString path = temporary.filePath("capture.jsonl");
        QVERIFY2(GrayEngine::ProtocolReplay::saveCapture(path, capture, &error), qPrintable(error));
        GrayEngine::CaptureFile loaded;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(path, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.provenance, capture.provenance);
        QCOMPARE(loaded.sanitized, true);
        QCOMPARE(loaded.events.size(), 2);
        QCOMPARE(loaded.events.at(0).direction, QStringLiteral("outbound"));
        QCOMPARE(loaded.events.at(1).payload, QByteArray("<prompt>></prompt>"));
    }

    void recordsExactBidirectionalBytesThroughPrivateProxy() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        QTcpServer upstreamServer;
        QVERIFY(upstreamServer.listen(QHostAddress::LocalHost));

        GrayEngine::CaptureProxy proxy;
        QSignalSpy finished(&proxy, &GrayEngine::CaptureProxy::finished);
        QString error;
        const QString capturePath = temporary.filePath("private-capture.jsonl");
        QVERIFY2(proxy.start(QStringLiteral("127.0.0.1"), upstreamServer.serverPort(), 0,
                             capturePath, QStringLiteral("local fake socket test"), &error),
                 qPrintable(error));

        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, proxy.listenPort());
        QVERIFY(client.waitForConnected(2000));
        QTRY_VERIFY_WITH_TIMEOUT(upstreamServer.hasPendingConnections(), 2000);
        QTcpSocket* upstreamPeer = upstreamServer.nextPendingConnection();

        const QByteArray outbound("raw-outbound\0bytes", 18);
        client.write(outbound);
        client.flush();
        QTRY_VERIFY_WITH_TIMEOUT(upstreamPeer->bytesAvailable() >= outbound.size(), 2000);
        QCOMPARE(upstreamPeer->read(outbound.size()), outbound);

        const QByteArray inbound("raw-inbound\0bytes", 17);
        upstreamPeer->write(inbound);
        upstreamPeer->flush();
        QTRY_VERIFY_WITH_TIMEOUT(client.bytesAvailable() >= inbound.size(), 2000);
        QCOMPARE(client.read(inbound.size()), inbound);

        client.disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 2000);
        GrayEngine::CaptureFile loaded;
        QVERIFY2(GrayEngine::ProtocolReplay::loadCapture(capturePath, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.sanitized, false);
        QCOMPARE(loaded.events.size(), 2);
        QCOMPARE(loaded.events.at(0).direction, QStringLiteral("outbound"));
        QCOMPARE(loaded.events.at(0).payload, outbound);
        QCOMPARE(loaded.events.at(1).direction, QStringLiteral("inbound"));
        QCOMPARE(loaded.events.at(1).payload, inbound);
    }

    void replaysRecordedRoomAcrossChunkModes() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-flowered-path.xml");
        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));
        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");

        verifyRoom(payload, GrayEngine::ProtocolReplay::ChunkMode::Whole, payload.size(), 1);
        verifyRoom(payload, GrayEngine::ProtocolReplay::ChunkMode::Fixed, 1, 1);
        verifyRoom(payload, GrayEngine::ProtocolReplay::ChunkMode::Fixed, 17, 1);
        verifyRoom(payload, GrayEngine::ProtocolReplay::ChunkMode::SeededRandom, 31, 20260810);
    }

    // Andreshlew sends "(**)" instead of a room number (Brachius 2026-11-01):
    // the bridge asks the map for the event room with this title and
    // description and puts its key in the state; with no answer the room
    // stays unnumbered, as before.
    void unnumberedRoomTakesTheMapsEventRoomKey() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-andreshlew-south-dock.xml");
        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));
        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        QString seenTitle, seenDescription;
        GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(
            [&](const QString& title, const QString& description) -> qint64 {
                seenTitle = title;
                seenDescription = description;
                return description.startsWith(QStringLiteral("Overhead, sea plants")) ? 4503601774854393LL : -1;
            });
        {
            GameDataContainer* data = GameDataContainer::Create(this);
            XmlParserThread parser(this, data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, this);
            parser.onProcess(payload);
            QCOMPARE(bridge.state().roomNumber(), QStringLiteral("4503601774854393"));
            QVERIFY(seenTitle.contains(QStringLiteral("Andreshlew, South Dock")));
        }
        GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(
            [](const QString&, const QString&) -> qint64 { return -1; });
        {
            GameDataContainer* data = GameDataContainer::Create(this);
            XmlParserThread parser(this, data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, this);
            parser.onProcess(payload);
            QCOMPARE(bridge.state().roomNumber(), QStringLiteral("**"));
        }
        GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(nullptr);

        // A number the map lacks (the game numbered Pearl Road 9000206,
        // the community map has it as unnumbered h52): the event room
        // wins; a number the map knows is kept as it is.
        GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(
            [](const QString&, const QString& description) -> qint64 {
                return description.startsWith(QStringLiteral("A small, well-tended path")) ? 4503601774854196LL : -1;
            });
        QFile numberedFixture(QFINDTESTDATA("fixtures/room-flowered-path.xml"));
        QVERIFY(numberedFixture.open(QIODevice::ReadOnly | QIODevice::Text));
        QByteArray numbered = numberedFixture.readAll();
        numbered.replace("\n", "\r\n");
        GrayEngine::ParserSignalBridge::setKnownRoomCheck([](qint64) { return false; });
        {
            GameDataContainer* data = GameDataContainer::Create(this);
            XmlParserThread parser(this, data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, this);
            parser.onProcess(numbered);
            QCOMPARE(bridge.state().roomNumber(), QStringLiteral("4503601774854196"));
        }
        GrayEngine::ParserSignalBridge::setKnownRoomCheck([](qint64 room) { return room == 2030044; });
        {
            GameDataContainer* data = GameDataContainer::Create(this);
            XmlParserThread parser(this, data);
            GrayEngine::ParserSignalBridge bridge(&parser, data, this);
            parser.onProcess(numbered);
            QCOMPARE(bridge.state().roomNumber(), QStringLiteral("2030044"));
        }
        GrayEngine::ParserSignalBridge::setKnownRoomCheck(nullptr);
        GrayEngine::ParserSignalBridge::setUnnumberedRoomResolver(nullptr);
    }

private:
    static QByteArray join(const QList<QByteArray>& chunks) {
        QByteArray result;
        for (const QByteArray& chunk : chunks) result.append(chunk);
        return result;
    }

    void verifyRoom(const QByteArray& payload, GrayEngine::ProtocolReplay::ChunkMode mode,
                    int maximumChunkSize, quint32 seed) {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        const QList<QByteArray> chunks = GrayEngine::ProtocolReplay::chunks(
            payload, mode, maximumChunkSize, seed);
        for (const QByteArray& chunk : chunks) parser.onProcess(chunk);
        QCOMPARE(bridge.state().roomNumber(), QStringLiteral("2030044"));
        QVERIFY(bridge.state().roomTitle().contains(QStringLiteral("Flowered Path")));
        QVERIFY(!bridge.state().roomExitDirections().isEmpty());
    }
};

QTEST_MAIN(EngineDevLabTest)
#include "tst_engine_devlab.moc"
