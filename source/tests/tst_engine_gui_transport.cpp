#include <QtTest/QtTest>

#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>

#include "tcpclient.h"
#include "lich/lich.h"
#include "responsepresentationqueue.h"

// TcpClient's optional Lich integration is outside this transport harness.
// These no-op definitions satisfy that legacy seam without starting Ruby or
// touching a real frontend session.
Lich::Lich(QObject* parent)
    : QObject(parent), mainWindow(nullptr), windowFacade(nullptr), lich_proc(nullptr),
      clientSettings(nullptr) {}
Lich::~Lich() = default;
void Lich::run(QString, QString) {}
bool Lich::isRunning() { return false; }
void Lich::waitUntilRunning() {}
void Lich::killLich() {}
void Lich::sendMessage(QByteArray) {}
void Lich::displayOutputMsg() {}
void Lich::displayErrorMsg() {}
void Lich::start() {}
void Lich::finish(int) {}
void Lich::handleError(QProcess::ProcessError) {}

class EngineGuiTransportTest : public QObject {
    Q_OBJECT

private slots:
    // The queue groups a response's lines but NEVER reorders them: the
    // matched receipt stays in stream position. Promoting it to the front
    // inverted melee responses whose receipt (Roundtime) is the last line
    // (live 2026-08-26); Lich paints pure stream order.
    void groupedLinesKeepStreamOrderIncludingTheMatchedReceipt() {
        ResponsePresentationQueue queue;
        QVERIFY(queue.begin(41).isEmpty());
        QVERIFY(queue.accept(QByteArray("an enemy attacks"), false).isEmpty());
        queue.journalText(101);
        QVERIFY(queue.accept(QByteArray("You swing at the enemy."), false).isEmpty());
        queue.journalText(102);
        QVERIFY(queue.accept(QByteArray("[Roundtime 2 sec.]"), false).isEmpty());
        queue.journalText(103);

        const QList<ResponsePresentationQueue::Line> visible =
            queue.finish(41, 103);
        QCOMPARE(visible.size(), 3);
        QCOMPARE(visible.at(0).text, QByteArray("an enemy attacks"));
        QCOMPARE(visible.at(1).text, QByteArray("You swing at the enemy."));
        QCOMPARE(visible.at(2).text, QByteArray("[Roundtime 2 sec.]"));
        QVERIFY(!queue.active());
    }

    // The command echo (our annotation, not game text) defers and paints
    // directly ABOVE its own response, so command and result read as one
    // paragraph while game lines keep stream order.
    void deferredEchoLeadsItsOwnResponseGroup() {
        ResponsePresentationQueue queue;
        QVERIFY(queue.begin(41).isEmpty());
        QVERIFY(queue.deferEcho(41, QByteArray("[hunt]&gt;jab")).isEmpty());
        QVERIFY(queue.accept(QByteArray("an enemy attacks"), false).isEmpty());
        queue.journalText(101);
        QVERIFY(queue.accept(QByteArray("You swing at the enemy."), false).isEmpty());
        queue.journalText(102);

        const QList<ResponsePresentationQueue::Line> visible =
            queue.finish(41, 102);
        QCOMPARE(visible.size(), 3);
        QCOMPARE(visible.at(0).text, QByteArray("[hunt]&gt;jab"));
        QVERIFY(visible.at(0).echoWindow);
        QCOMPARE(visible.at(1).text, QByteArray("an enemy attacks"));
        QCOMPARE(visible.at(2).text, QByteArray("You swing at the enemy."));
    }

    // Without an open response group (Immediate/pipelined commands), the
    // echo paints at dispatch exactly as before.
    void echoWithoutAGroupPaintsImmediately() {
        ResponsePresentationQueue queue;
        const QList<ResponsePresentationQueue::Line> visible =
            queue.deferEcho(7, QByteArray("[travel]&gt;east"));
        QCOMPARE(visible.size(), 1);
        QCOMPARE(visible.at(0).text, QByteArray("[travel]&gt;east"));
        QVERIFY(visible.at(0).echoWindow);
    }

    void nonMatchCompletionFlushesOriginalOrder() {
        ResponsePresentationQueue queue;
        queue.begin(7);
        queue.accept(QByteArray("first"), false);
        queue.journalText(201);
        queue.accept(QByteArray("second"), false);
        queue.journalText(202);

        const QList<ResponsePresentationQueue::Line> visible =
            queue.finish(7, 0);
        QCOMPARE(visible.size(), 2);
        QCOMPARE(visible.at(0).text, QByteArray("first"));
        QCOMPARE(visible.at(1).text, QByteArray("second"));
    }

    void recordsExactCommandAndInboundBytesOverAFakeSocket() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        TcpClient client(nullptr, nullptr, false, false);
        QSignalSpy connectedSpy(&client, &TcpClient::transportConnected);
        QSignalSpy writtenSpy(&client, &TcpClient::transportBytesWritten);
        QSignalSpy readSpy(&client, &TcpClient::transportBytesRead);

        client.connectToLocalPort(QString::number(server.serverPort()));
        QTRY_COMPARE_WITH_TIMEOUT(connectedSpy.count(), 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
        QTcpSocket* peer = server.nextPendingConnection();

        client.writeDispatchedCommand(QStringLiteral("look"), 42, 1,
                                      QStringLiteral("graydr-command-line"));
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= 6, 2000);
        QCOMPARE(peer->readAll(), QByteArray("look\r\n"));
        QCOMPARE(writtenSpy.count(), 1);
        QCOMPARE(writtenSpy.at(0).at(0).toByteArray(), QByteArray("look\r\n"));
        QCOMPARE(writtenSpy.at(0).at(1).toLongLong(), qint64(42));
        QCOMPARE(writtenSpy.at(0).at(2).toInt(), 1);
        QVERIFY(!writtenSpy.at(0).at(3).toBool());
        QCOMPARE(writtenSpy.at(0).at(4).toString(), QStringLiteral("command"));
        QCOMPARE(writtenSpy.at(0).at(5).toString(),
                 QStringLiteral("graydr-command-line"));

        const QByteArray inbound("<prompt>ready</prompt>\r\n");
        peer->write(inbound);
        peer->flush();
        QTRY_COMPARE_WITH_TIMEOUT(readSpy.count(), 1, 2000);
        QCOMPARE(readSpy.at(0).at(0).toByteArray(), inbound);
    }

    void labelsKeyedStartupWritesBeforeGameCommands() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        TcpClient client(nullptr, nullptr, false, false);
        QSignalSpy connectedSpy(&client, &TcpClient::transportConnected);
        QSignalSpy writtenSpy(&client, &TcpClient::transportBytesWritten);
        QStringList eventOrder;
        connect(&client, &TcpClient::transportConnected, &client,
                [&eventOrder]() { eventOrder.append(QStringLiteral("connected")); });
        connect(&client, &TcpClient::transportBytesWritten, &client,
                [&eventOrder](QByteArray, qint64, int, bool, QString purpose, QString) {
            eventOrder.append(purpose);
        });

        QVERIFY(client.connectToHost(QStringLiteral("127.0.0.1"),
                                     QString::number(server.serverPort()),
                                     QStringLiteral("SECRET")));
        QTRY_COMPARE_WITH_TIMEOUT(connectedSpy.count(), 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
        QTcpSocket* peer = server.nextPendingConnection();
        QTRY_COMPARE_WITH_TIMEOUT(writtenSpy.count(), 2, 2000);

        QCOMPARE(writtenSpy.at(0).at(0).toByteArray(), QByteArray("<c>SECRET\r\n"));
        QVERIFY(writtenSpy.at(0).at(3).toBool());
        QCOMPARE(writtenSpy.at(0).at(4).toString(), QStringLiteral("session-key"));
        QVERIFY(!writtenSpy.at(1).at(3).toBool());
        QCOMPARE(writtenSpy.at(1).at(4).toString(), QStringLiteral("frontend-handshake"));
        QCOMPARE(eventOrder,
                 QStringList({QStringLiteral("connected"), QStringLiteral("session-key"),
                              QStringLiteral("frontend-handshake")}));
        QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 2000);
    }

    void remoteDisconnectEmitsOneTransportAndDomainNotification() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        TcpClient client(nullptr, nullptr, false, false);
        QSignalSpy transportSpy(&client, &TcpClient::transportDisconnected);
        QSignalSpy domainSpy(&client, &TcpClient::diconnected);

        client.connectToLocalPort(QString::number(server.serverPort()));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
        QTcpSocket* peer = server.nextPendingConnection();
        peer->disconnectFromHost();

        QTRY_COMPARE_WITH_TIMEOUT(transportSpy.count(), 1, 2000);
        QCOMPARE(domainSpy.count(), 1);
    }

    void explicitDisconnectDoesNotDuplicateNotifications() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        TcpClient client(nullptr, nullptr, false, false);
        QSignalSpy transportSpy(&client, &TcpClient::transportDisconnected);
        QSignalSpy domainSpy(&client, &TcpClient::diconnected);
        QSignalSpy writtenSpy(&client, &TcpClient::transportBytesWritten);

        client.connectToLocalPort(QString::number(server.serverPort()));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
        QTcpSocket* peer = server.nextPendingConnection();
        client.disconnectFromServer();

        QTRY_COMPARE_WITH_TIMEOUT(transportSpy.count(), 1, 2000);
        QCOMPARE(domainSpy.count(), 1);
        QCOMPARE(writtenSpy.count(), 1);
        QCOMPARE(writtenSpy.at(0).at(0).toByteArray(), QByteArray("quit\r\n"));
        QCOMPARE(writtenSpy.at(0).at(4).toString(), QStringLiteral("disconnect"));
        Q_UNUSED(peer)
    }
};

QTEST_MAIN(EngineGuiTransportTest)
#include "tst_engine_gui_transport.moc"
