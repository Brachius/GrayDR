#include <QtTest/QtTest>

#include "gamedatacontainer.h"
#include "ingressprovenance.h"
#include "parsersignalbridge.h"
#include "xml/xmlparserthread.h"

class EngineStateTest : public QObject {
    Q_OBJECT

private slots:
    void capturesIndependentParserState() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);

        const QString fixture =
            "<dialogData id='minivitals'><progressBar id='health' value='93'/></dialogData>"
            "<prompt time='1665949176'>s&gt;</prompt>";

        parser.onProcess(fixture.toLocal8Bit());

        QCOMPARE(bridge.state().vital("health"), QString("93"));
        QVERIFY(bridge.state().promptVisible());
    }

    void stateObjectsDoNotShareValues() {
        GrayEngine::SessionState first;
        GrayEngine::SessionState second;

        first.setVital("health", "80");
        first.setRoundtime(2500);

        QCOMPARE(first.vital("health"), QString("80"));
        QVERIFY(first.roundtime() > 2400);
        QVERIFY(first.roundtime() <= 2500);
        QVERIFY(second.vital("health").isEmpty());
        QCOMPARE(second.roundtime(), 0);
    }

    void alignsAbsoluteEndpointLikeWarlock() {
        GrayEngine::SessionState state;
        const qint64 localNowMs = 1700000000500LL;

        state.observeServerTime(1700000000LL, localNowMs);
        state.setRoundtimeEndpoint(1700000003LL);

        QCOMPARE(state.serverTimeOffsetMs(), qint64(0));
        QCOMPARE(state.roundtimeEndpointSeconds(), qint64(1700000003));
        QCOMPARE(state.roundtimeAt(localNowMs), 2500);
        QCOMPARE(state.roundtimeWithSafetyAt(localNowMs), 3500);
    }

    void preservesSafetyWindowWhenVisibleRemainderIsZero() {
        GrayEngine::SessionState state;
        const qint64 localNowMs = 1700000000500LL;

        state.observeServerTime(1700000000LL, localNowMs);
        state.setRoundtimeEndpoint(1700000000LL);

        QCOMPARE(state.roundtimeAt(localNowMs), 0);
        QCOMPARE(state.roundtimeWithSafetyAt(localNowMs), 500);
    }

    void castEndpointBecomesACountdownThroughTheServerOffset() {
        GrayEngine::SessionState state;
        const qint64 localNowMs = 1700000000500LL;

        // No prompt yet: the offset is unknown, the endpoint is ignored.
        state.setCastRoundtimeEndpoint(1700000019LL);
        QCOMPARE(state.castRoundtimeAt(localNowMs), 0);

        // Live shape: castTime 1789272589 against prompt 1789272570 = 19 s.
        state.observeServerTime(1700000000LL, localNowMs);
        state.setCastRoundtimeEndpoint(1700000019LL);
        // The countdown runs to the end of the named second (2026-09-14).
        QCOMPARE(state.castRoundtimeAt(localNowMs), 19500);
        QCOMPARE(state.castRoundtimeAt(localNowMs + 20000), 0);

        state.setCastRoundtimeEndpoint(0);
        QCOMPARE(state.castRoundtimeAt(localNowMs), 0);
    }

    // 2026-09-17 (Dehaka's assess loop, "...wait 1 seconds" every cycle):
    // the tag names the whole second the roundtime ends IN, and its own
    // prompt is stamped one second past the roundtime's start, so a raw
    // (tag - stamp) is a second short. The anchor waits (tag - stamp + 1)
    // from the prompt's LOCAL arrival: the named duration, never early.
    // Live: tag 845, prompt 841, "Roundtime: 5 seconds" -> a 5 s wait.
    void roundtimeAnchorsOnTheTagPacketsOwnPrompt() {
        GrayEngine::SessionState state;
        // Establish an "ahead" clock guess (offset snapped to a boundary).
        state.observeServerTime(1789660022LL, 1000000000000LL);
        state.observeServerTime(1789660022LL, 1000000001150LL);
        QCOMPARE(state.serverTimeOffsetMs(), 1789660023000LL - 1000000001150LL);

        // Packet 7: roundTime 028 ... its prompt stamped 024 (one second
        // into the roundtime, which started at ~023). The named length is 5.
        const qint64 tagArrivalMs = 1000000001300LL;
        state.setRoundtimeEndpoint(1789660028LL, 7);
        // Estimate alone (before the prompt) uses the tag second: 4850 ms.
        QCOMPARE(state.roundtimeAt(tagArrivalMs), 4850);

        const qint64 promptArrivalMs = tagArrivalMs + 5;
        state.observeServerTime(1789660024LL, promptArrivalMs, 7);
        // Anchored: (028 - 024 + 1) = 5 s from the prompt's arrival, and it
        // replaces the estimate for this tag (not a max against it).
        QCOMPARE(state.roundtimeAt(promptArrivalMs), 5000);
        QCOMPARE(state.roundtimeAt(promptArrivalMs + 4999), 1);
        QCOMPARE(state.roundtimeAt(promptArrivalMs + 5000), 0);

        // A later prompt from another packet (the game's own pushes during
        // the roundtime) must not move the anchored end.
        state.observeServerTime(1789660026LL, promptArrivalMs + 2600, 9);
        QCOMPARE(state.roundtimeAt(promptArrivalMs + 2600), 2400);

        // Ingress 0 (no packet identity) keeps the estimate path (tag
        // second, no +1): 2400 ms.
        GrayEngine::SessionState plain;
        plain.observeServerTime(1700000000LL, 1700000000500LL);
        plain.setRoundtimeEndpoint(1700000003LL);
        plain.observeServerTime(1700000000LL, 1700000000600LL);
        QCOMPARE(plain.roundtimeAt(1700000000600LL), 2400);
    }

// 2026-09-20 (Jang's Segoltha swim: every 1 s step waited 2 s): the
// printed "Roundtime: N sec." is the game's exact count, waited from
// the line's arrival. It replaces the (tag - stamp + 1) anchor. Live:
// tag 041, prompt 040, "Roundtime: 1 sec." -> 1 s, not 2.
void printedRoundtimeIsTheCountWaitedFromItsArrival() {
    GrayEngine::SessionState state;
    state.observeServerTime(1789937030LL, 1000000000000LL);

    // Line order as the game sends it: tag, text, prompt.
    const qint64 arrivalMs = 1000000001300LL;
    state.setRoundtimeEndpoint(1789937041LL, 7);
    state.observePrintedRoundtime(1, arrivalMs + 1, 7);
    QCOMPARE(state.roundtimeAt(arrivalMs + 1), 1000);
    state.observeServerTime(1789937040LL, arrivalMs + 3, 7);
    QCOMPARE(state.roundtimeAt(arrivalMs + 3), 998);
    QCOMPARE(state.roundtimeAt(arrivalMs + 1001), 0);

    // Dehaka's fiddle (tag 845, prompt 841, "Roundtime: 5 seconds."):
    // the count says 5 whatever the seconds arithmetic says.
    GrayEngine::SessionState fiddle;
    fiddle.observeServerTime(1789665830LL, 2000000000000LL);
    fiddle.setRoundtimeEndpoint(1789665845LL, 30);
    fiddle.observePrintedRoundtime(5, 2000000000500LL, 30);
    fiddle.observeServerTime(1789665841LL, 2000000000502LL, 30);
    QCOMPARE(fiddle.roundtimeAt(2000000000502LL), 4998);

    // Prompt before text (either order): the count still rules.
    GrayEngine::SessionState late;
    late.observeServerTime(1789937030LL, 3000000000000LL);
    late.setRoundtimeEndpoint(1789937041LL, 8);
    late.observeServerTime(1789937040LL, 3000000000100LL, 8);
    QCOMPARE(late.roundtimeAt(3000000000100LL), 2000);
    late.observePrintedRoundtime(1, 3000000000102LL, 8);
    QCOMPARE(late.roundtimeAt(3000000000102LL), 1000);

    // A printed count from another packet, or without a tag, is ignored.
    late.observePrintedRoundtime(9, 3000000000200LL, 9);
    QCOMPARE(late.roundtimeAt(3000000000200LL), 902);
    GrayEngine::SessionState bare;
    bare.observeServerTime(1789937030LL, 4000000000000LL);
    bare.observePrintedRoundtime(3, 4000000000100LL, 5);
    QCOMPARE(bare.roundtimeAt(4000000000100LL), 0);

    // Tirax's infuse (2026-09-25): two counts in one packet, "Roundtime: 2
    // sec." then "Roundtime: 1 sec." (tags 402 and 403), stack to 3 s from
    // the first count's arrival; the last count alone is never the answer.
    GrayEngine::SessionState stacked;
    stacked.observeServerTime(1790314400LL, 5000000000000LL);
    stacked.setRoundtimeEndpoint(1790314402LL, 12);
    stacked.setRoundtimeEndpoint(1790314403LL, 12);
    stacked.observePrintedRoundtime(2, 5000000000100LL, 12);
    QCOMPARE(stacked.roundtimeAt(5000000000100LL), 2000);
    stacked.observePrintedRoundtime(1, 5000000000101LL, 12);
    QCOMPARE(stacked.roundtimeAt(5000000000101LL), 2999);
    stacked.observeServerTime(1790314401LL, 5000000000105LL, 12);
    QCOMPARE(stacked.roundtimeAt(5000000000105LL), 2995);
}

// The same through the parser and bridge with packet provenance: the
// exact Jang packet (tag 041, "Roundtime: 1 sec.", prompt 040).
void parserPrintedRoundtimeReachesTheState() {
    GameDataContainer* data = GameDataContainer::Create(this);
    XmlParserThread parser(this, data);
    GrayEngine::ParserSignalBridge bridge(&parser, data, this);

    GrayEngine::IngressBatch batch;
    batch.append(QByteArray(
        "<roundTime value='1789937041'/>Roundtime: 1 sec.\r\n"
        "You swim north, moving sideways to the swift current.\r\n"
        "<prompt time=\"1789937040\">&gt;</prompt>\r\n"), 7);
    parser.processReplayData(batch);

    const int remaining = bridge.state().roundtime();
    QVERIFY2(remaining > 900 && remaining <= 1000,
             qPrintable(QStringLiteral("remaining=%1").arg(remaining)));
}

    void newerEndpointExtendsButOlderEndpointDoesNotShorten() {
        GrayEngine::SessionState state;
        const qint64 localNowMs = 1700000000500LL;
        state.observeServerTime(1700000000LL, localNowMs);

        state.setRoundtimeEndpoint(1700000003LL);
        state.setRoundtimeEndpoint(1700000005LL);
        state.setRoundtimeEndpoint(1700000004LL);

        QCOMPARE(state.roundtimeEndpointSeconds(), qint64(1700000005));
        QCOMPARE(state.roundtimeAt(localNowMs), 4500);
    }
};

QTEST_MAIN(EngineStateTest)
#include "tst_engine_state.moc"
