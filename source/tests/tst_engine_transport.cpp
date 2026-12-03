#include <QtTest/QtTest>

#include "eventsequence.h"
#include "responsejournal.h"
#include "transportledger.h"

class EngineTransportTest : public QObject {
    Q_OBJECT

private slots:
    void preservesBytesEpochsAndSharedOrdering() {
        GrayEngine::EventSequence sequence;
        GrayEngine::ResponseJournal responses(16, &sequence);
        GrayEngine::TransportLedger transport(&sequence, 16, 1024);

        const qint64 connected = transport.beginConnection(100);
        const QByteArray authentication("<c>SESSION-KEY\r\n");
        const qint64 authenticationWrite = transport.appendOutbound(
            authentication, 101, 0, -1, true, QStringLiteral("session-key"));
        const QByteArray inbound("raw\0bytes", 9);
        const qint64 inboundRead = transport.appendInbound(inbound, 102);
        const qint64 text = responses.appendText(
            QStringLiteral("raw bytes"), QStringLiteral("raw bytes"), true, 103);
        const qint64 dispatch = responses.appendCommandDispatched(
            42, QStringLiteral("look"), 1, 104);
        const QByteArray command("<c>look\r\n");
        const qint64 commandWrite = transport.appendOutbound(
            command, 105, 42, 1, false, QStringLiteral("command"),
            QStringLiteral("training-script"));
        const qint64 disconnected = transport.endConnection(106);
        const qint64 reconnected = transport.beginConnection(107);

        QVERIFY(connected < authenticationWrite);
        QVERIFY(authenticationWrite < inboundRead);
        QVERIFY(inboundRead < text);
        QVERIFY(text < dispatch);
        QVERIFY(dispatch < commandWrite);
        QVERIFY(commandWrite < disconnected);
        QVERIFY(disconnected < reconnected);
        QCOMPARE(sequence.current(), reconnected);
        QCOMPARE(transport.currentEpoch(), qint64(2));

        const QList<GrayEngine::TransportEvent> events = transport.eventsAfter(0);
        QCOMPARE(events.size(), 6);
        QCOMPARE(events.at(0).kind, GrayEngine::TransportEventKind::Connected);
        QCOMPARE(events.at(0).connectionEpoch, qint64(1));
        QCOMPARE(events.at(1).payload, authentication);
        QVERIFY(events.at(1).containsAuthenticationSecret);
        QCOMPARE(events.at(2).payload, inbound);
        QCOMPARE(events.at(3).commandId, qint64(42));
        QCOMPARE(events.at(3).commandSource, 1);
        QCOMPARE(events.at(3).commandOwner, QStringLiteral("training-script"));
        QCOMPARE(events.at(3).purpose, QStringLiteral("command"));
        QCOMPARE(events.at(5).connectionEpoch, qint64(2));
    }

    void reportsRetentionLossExplicitly() {
        GrayEngine::EventSequence sequence;
        GrayEngine::TransportLedger transport(&sequence, 3, 8);

        transport.beginConnection(1);
        transport.appendInbound(QByteArray("1234"), 2);
        transport.appendInbound(QByteArray("5678"), 3);
        transport.appendInbound(QByteArray("90"), 4);

        QCOMPARE(transport.size(), 2);
        QCOMPARE(transport.retainedPayloadBytes(), qint64(6));
        QCOMPARE(transport.discardedEvents(), qint64(2));
        QCOMPARE(transport.discardedPayloadBytes(), qint64(4));
        QVERIFY(transport.hasDataLossAfter(0));
        QVERIFY(!transport.hasDataLossAfter(transport.discardedThroughSequence()));
    }

    void sharedSequenceGapsAreNotResponseDataLoss() {
        GrayEngine::EventSequence sequence;
        GrayEngine::ResponseJournal responses(4, &sequence);
        GrayEngine::TransportLedger transport(&sequence, 8, 1024);
        GrayEngine::ResponseTransaction transaction(
            responses.sequence(), {{QStringLiteral("ready"), {}}});
        transaction.activate(1);

        transport.beginConnection(2);
        transport.appendInbound(QByteArray("<output>"), 3);
        responses.appendText(QStringLiteral("ready"), QStringLiteral("ready"), true, 4);

        const GrayEngine::ResponseTransactionResult result = transaction.evaluate(responses, 4);
        QCOMPARE(result.reason, GrayEngine::ResponseReason::Match);
        QVERIFY(!result.diagnosticsTruncated);
    }

    void disabledRetentionReleasesPayloadsButKeepsObservers() {
        class Observer final : public GrayEngine::TransportEventObserver {
        public:
            bool recordTransportEvent(const GrayEngine::TransportEvent& event,
                                      QString*) override {
                ++count;
                lastPayload = event.payload;
                return true;
            }
            int count = 0;
            QByteArray lastPayload;
        } observer;

        GrayEngine::TransportLedger transport(nullptr, 16, 1024);
        transport.appendInbound(QByteArray("retained"), 1);
        QVERIFY(transport.retainedPayloadBytes() > 0);

        transport.setEventObserver(&observer);
        transport.setRetentionEnabled(false);
        QVERIFY(!transport.retentionEnabled());
        QCOMPARE(transport.size(), 0);
        QCOMPARE(transport.retainedPayloadBytes(), qint64(0));

        transport.appendInbound(QByteArray("observed-only"), 2);
        QCOMPARE(observer.count, 1);
        QCOMPARE(observer.lastPayload, QByteArray("observed-only"));
        QCOMPARE(transport.size(), 0);
        QCOMPARE(transport.retainedPayloadBytes(), qint64(0));

        transport.setRetentionEnabled(true);
        transport.appendInbound(QByteArray("future"), 3);
        QCOMPARE(transport.size(), 1);
        QCOMPARE(transport.retainedPayloadBytes(), qint64(6));
    }
};

QTEST_APPLESS_MAIN(EngineTransportTest)
#include "tst_engine_transport.moc"
