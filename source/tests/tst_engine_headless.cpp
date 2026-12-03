#include <QtTest/QtTest>

#include <QTcpServer>
#include <QTcpSocket>

#include "headlessconnection.h"
#include "commandrouter.h"
#include "enginesession.h"
#include "luaengine.h"
#include "responsejournal.h"
#include "transportledger.h"

class EngineHeadlessTest : public QObject {
    Q_OBJECT

private:
    static void completeAutomaticSkillBootstrap(
            QTcpSocket* peer, const QByteArray& commandPrefix = QByteArray()) {
        const QByteArray infoCommand = commandPrefix + "info\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(
            peer->bytesAvailable() >= infoCommand.size(), 2000);
        QCOMPARE(peer->read(infoCommand.size()), infoCommand);
        peer->write(
            "Name: Test  Guild: Commoner  Circle: 1\r\n"
            "<prompt time='1665949177'>s&gt;</prompt>\r\n");
        peer->flush();

        const QByteArray command = commandPrefix + "exp all 0\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= command.size(), 2000);
        QCOMPARE(peer->read(command.size()), command);
        peer->write(
            "Athletics: 600 12% thoughtful (4/34)\r\n"
            "<prompt time='1665949177'>s&gt;</prompt>\r\n");
        peer->flush();

        const QByteArray abilityCommand = commandPrefix + "ability\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(
            peer->bytesAvailable() >= abilityCommand.size(), 2000);
        QCOMPARE(peer->read(abilityCommand.size()), abilityCommand);
        peer->write(
            "You have no abilities.\r\n"
            "<prompt time='1665949178'>s&gt;</prompt>\r\n");
        peer->flush();

        const QByteArray modifiersCommand = commandPrefix + "exp mods\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(
            peer->bytesAvailable() >= modifiersCommand.size(), 2000);
        QCOMPARE(peer->read(modifiersCommand.size()), modifiersCommand);
        peer->write("<prompt time='1665949179'>s&gt;</prompt>\r\n");
        peer->flush();
    }

private slots:
    void sendsScriptCommandsThroughNativeSocket() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);

        QTcpSocket* peer = server.nextPendingConnection();
        QString error;
        QVERIFY2(connection.lua()->run("dr.send('look')", &error), qPrintable(error));
        QVERIFY(peer->bytesAvailable() == 0);
        peer->write("<prompt time='1665949176'>s&gt;</prompt>");
        peer->flush();
        QTest::qWait(50);
        QVERIFY(peer->bytesAvailable() == 0);
        peer->write("\r\n");
        peer->flush();
        completeAutomaticSkillBootstrap(peer);
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 2000);
        QCOMPARE(QString::fromUtf8(peer->readAll()), QString("look\r\n"));

        connection.close();
        QTRY_VERIFY_WITH_TIMEOUT(!connection.isConnected(), 2000);
    }

    // Full-stack check for the 2026-08-13 live-gate symptom: the login-time
    // room block (nav rm + subtitle uid + roomName text) must surface the
    // room number through the real socket -> parser thread -> session state
    // path that scripts read, not just through a directly-driven parser.
    void populatesRoomNumberFromLiveLoginStream() {
        const QString fixturePath = QFINDTESTDATA("fixtures/room-login-2026-capture.xml");
        QVERIFY2(!fixturePath.isEmpty(), "login capture fixture was not found");
        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));
        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");

        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
        QTcpSocket* peer = server.nextPendingConnection();

        // Deliver in mid-tag / mid-stream splits like real socket reads.
        const int first = payload.indexOf("<compDef id='room players'");
        const int second = payload.indexOf("subtitle=\" - [The Crossing");
        QVERIFY(first > 0 && second > first);
        peer->write(payload.left(first));
        peer->flush();
        QTest::qWait(20);
        peer->write(payload.mid(first, second - first));
        peer->flush();
        QTest::qWait(20);
        peer->write(payload.mid(second));
        peer->flush();

        QTRY_COMPARE_WITH_TIMEOUT(connection.engineSession()->state()->roomNumber(),
                                  QString("10028"), 3000);
        QCOMPARE(connection.engineSession()->state()->roomTitle(),
                 QString("[The Crossing, Town Green North]"));

        connection.close();
        QTRY_VERIFY_WITH_TIMEOUT(!connection.isConnected(), 2000);
    }

    void resumesLuaFromParsedPromptAndSendsNextCommand() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);

        QTcpSocket* peer = server.nextPendingConnection();
        QString error;
        QVERIFY2(connection.lua()->run("dr.wait_prompt(); dr.send('look')", &error), qPrintable(error));
        QVERIFY(!connection.router()->hasPending());

        peer->write("<prompt time='1665949176'>s&gt;</prompt>\r\n");
        peer->flush();
        completeAutomaticSkillBootstrap(peer);
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 2000);
        QCOMPARE(QString::fromUtf8(peer->readAll()), QString("look\r\n"));
    }

    void startsKeyedStormfrontSessionAndPrefixesCommands() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort(), "SESSION-KEY");
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);

        QTcpSocket* peer = server.nextPendingConnection();
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >=
                                 QByteArray("<c>SESSION-KEY\r\n<c>/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n").size(),
                                 2000);
        QCOMPARE(QString::fromUtf8(peer->readAll()),
                 QString("<c>SESSION-KEY\r\n<c>/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n"));

        QString error;
        QVERIFY2(connection.lua()->run("dr.send('look')", &error), qPrintable(error));
        QVERIFY(peer->bytesAvailable() == 0);
        peer->write("<prompt time='1665949176'>s&gt;</prompt>\r\n");
        peer->flush();
        completeAutomaticSkillBootstrap(peer, QByteArray("<c>"));
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 2000);
        QCOMPARE(QString::fromUtf8(peer->readAll()), QString("<c>look\r\n"));
    }

    void exposesCaptureBoundaryAfterSecretAndHandshakeAreJournaled() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        int boundaryCount = 0;
        int ledgerSizeAtBoundary = 0;
        QByteArray secretAtBoundary;
        QByteArray handshakeAtBoundary;
        connect(&connection, &GrayEngine::HeadlessConnection::frontendHandshakeWritten,
                this, [&]() {
            ++boundaryCount;
            const QList<GrayEngine::TransportEvent> events =
                connection.engineSession()->transportLedger()->eventsAfter(0);
            ledgerSizeAtBoundary = events.size();
            secretAtBoundary = events.value(1).payload;
            handshakeAtBoundary = events.value(2).payload;
            QVERIFY(events.value(1).containsAuthenticationSecret);
            QVERIFY(!events.value(2).containsAuthenticationSecret);
        });

        connection.open("127.0.0.1", server.serverPort(), "SESSION-KEY");
        QTRY_COMPARE_WITH_TIMEOUT(boundaryCount, 1, 2000);
        QCOMPARE(ledgerSizeAtBoundary, 3);
        QCOMPARE(secretAtBoundary, QByteArray("<c>SESSION-KEY\r\n"));
        QCOMPARE(handshakeAtBoundary,
                 QByteArray("<c>/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n"));
    }

    void answersStormfrontSettingsMetadata() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);

        QTcpSocket* peer = server.nextPendingConnection();
        peer->write("<settingsInfo/>\r\n");
        peer->flush();

        const QByteArray expected =
            "\r\n_STATE CHATMODE OFF\r\n\r\n_swclose sooc\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= expected.size(), 2000);
        QCOMPARE(peer->readAll(), expected);
    }

    void recordsExactOrderedPrivateTransportAndLabelsSecrets() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));

        GrayEngine::HeadlessConnection connection;
        connection.open("127.0.0.1", server.serverPort(), "SESSION-KEY");
        QTRY_VERIFY_WITH_TIMEOUT(connection.isConnected(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);

        QTcpSocket* peer = server.nextPendingConnection();
        const QByteArray startup =
            "<c>SESSION-KEY\r\n"
            "<c>/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n";
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= startup.size(), 2000);
        QCOMPARE(peer->read(startup.size()), startup);

        const GrayEngine::TransportLedger* ledger =
            connection.engineSession()->transportLedger();
        QTRY_VERIFY_WITH_TIMEOUT(ledger->size() >= 3, 2000);
        QList<GrayEngine::TransportEvent> transport = ledger->eventsAfter(0);
        QCOMPARE(transport.at(0).kind, GrayEngine::TransportEventKind::Connected);
        QCOMPARE(transport.at(0).connectionEpoch, qint64(1));
        QCOMPARE(transport.at(1).payload, QByteArray("<c>SESSION-KEY\r\n"));
        QVERIFY(transport.at(1).privateData);
        QVERIFY(transport.at(1).containsAuthenticationSecret);
        QCOMPARE(transport.at(2).payload,
                 QByteArray("<c>/FE:STORMFRONT /VERSION:1.0.1.26 /P:WIN_UNKNOWN /XML\r\n"));
        QVERIFY(!transport.at(2).containsAuthenticationSecret);

        const QByteArray inbound("<prompt time='1665949176'>s&gt;</prompt>\r\n");
        peer->write(inbound);
        peer->flush();
        QTRY_VERIFY_WITH_TIMEOUT(
            connection.engineSession()->responseJournal()->size() >= 2, 2000);
        completeAutomaticSkillBootstrap(peer, QByteArray("<c>"));

        transport = ledger->eventsAfter(0);
        qint64 inboundSequence = 0;
        for (const GrayEngine::TransportEvent& event : transport) {
            if (event.kind == GrayEngine::TransportEventKind::InboundBytes
                    && event.payload == inbound) {
                inboundSequence = event.sequence;
            }
        }
        QVERIFY(inboundSequence > 0);

        qint64 promptSequence = 0;
        const QList<GrayEngine::ResponseEvent> responseEvents =
            connection.engineSession()->responseJournal()->eventsAfter(0);
        for (const GrayEngine::ResponseEvent& event : responseEvents) {
            if (event.kind == GrayEngine::ResponseEventKind::Prompt) {
                promptSequence = event.sequence;
            }
        }
        QVERIFY(promptSequence > inboundSequence);

        QString error;
        QVERIFY2(connection.lua()->run("dr.send('look')", &error), qPrintable(error));
        const QByteArray command("<c>look\r\n");
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= command.size(), 2000);
        QCOMPARE(peer->read(command.size()), command);

        transport = ledger->eventsAfter(0);
        qint64 outboundSequence = 0;
        qint64 commandId = 0;
        for (const GrayEngine::TransportEvent& event : transport) {
            if (event.kind == GrayEngine::TransportEventKind::OutboundBytes
                    && event.purpose == QStringLiteral("command")
                    && event.payload == command) {
                QCOMPARE(event.payload, command);
                QCOMPARE(event.commandSource,
                         static_cast<int>(GrayEngine::CommandSource::Script));
                // This fixture intentionally drives the lower-level LuaEngine
                // rather than EngineSession, so it retains the raw bridge
                // owner identity.
                QCOMPARE(event.commandOwner, QStringLiteral("lua"));
                outboundSequence = event.sequence;
                commandId = event.commandId;
            }
        }
        QVERIFY(commandId > 0);

        qint64 dispatchSequence = 0;
        const QList<GrayEngine::ResponseEvent> afterCommand =
            connection.engineSession()->responseJournal()->eventsAfter(promptSequence);
        for (const GrayEngine::ResponseEvent& event : afterCommand) {
            if (event.kind == GrayEngine::ResponseEventKind::CommandDispatched
                    && event.commandId == commandId) {
                dispatchSequence = event.sequence;
            }
        }
        QVERIFY(dispatchSequence > promptSequence);
        QVERIFY(outboundSequence > dispatchSequence);

        connection.close();
        QTRY_VERIFY_WITH_TIMEOUT(!connection.isConnected(), 2000);
        transport = ledger->eventsAfter(outboundSequence);
        QVERIFY(!transport.isEmpty());
        QCOMPARE(transport.last().kind, GrayEngine::TransportEventKind::Disconnected);
        QCOMPARE(transport.last().connectionEpoch, qint64(1));
    }
};

// Guiless: no windows, so no Qt platform plugin is needed to run this
// binary outside the tool's environment.
QTEST_GUILESS_MAIN(EngineHeadlessTest)
#include "tst_engine_headless.moc"
