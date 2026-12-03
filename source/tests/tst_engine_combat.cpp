#include <QtTest/QtTest>

#include <QFile>
#include <QSignalSpy>

#include "gamedatacontainer.h"
#include "parsersignalbridge.h"
#include "sessionstate.h"
#include "xml/xmlparserthread.h"

class EngineCombatTest : public QObject {
    Q_OBJECT

private slots:
    void preservesCombatVitalsStatusAndRoundtimeFromRecordedOutput() {
        const QString fixturePath = QFINDTESTDATA("fixtures/combat-vitals-status.xml");
        QVERIFY2(!fixturePath.isEmpty(), "combat fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy combatSpy(&bridge, &GrayEngine::ParserSignalBridge::combatChanged);
        QSignalSpy statusSpy(&bridge, &GrayEngine::ParserSignalBridge::statusChanged);

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        QCOMPARE(bridge.state().vital("health"), QString("81"));
        QCOMPARE(bridge.state().vital("stamina"), QString("74"));
        QCOMPARE(bridge.state().status("IconSTUNNED"), QString("y"));
        QCOMPARE(bridge.state().status("IconHIDDEN"), QString("n"));
        // The historical prompt is aligned using Warlock's whole-second
        // ambiguity rule, placing "now" at the following boundary. This
        // fixture's tag has no matching-packet prompt, so it stays on the
        // server-clock estimate (the +1 truncation recovery lives in the
        // live anchor path, not here).
        QVERIFY(bridge.state().roundtime() > 1900);
        QVERIFY(bridge.state().roundtime() <= 2000);
        QVERIFY(bridge.state().roundtimeWithSafety() > 1900);
        QVERIFY(bridge.state().roundtimeWithSafety() <= 2000);
        QVERIFY(combatSpy.count() > 0);
        QVERIFY(bridge.state().combatText().contains("musk hog"));
        QVERIFY(statusSpy.count() >= 2);
        const GrayEngine::VitalRecord health = bridge.state().vitalRecord(
            QStringLiteral("health"));
        QCOMPARE(health.metadata.schemaVersion, 1);
        QCOMPARE(health.metadata.provenance, QStringLiteral("parser"));
        QVERIFY(health.metadata.complete);
        QVERIFY(health.numericValueKnown);
        QCOMPARE(health.numericValue, 81.0);
        const GrayEngine::VitalRecord stamina = bridge.state().vitalRecord(
            QStringLiteral("stamina"));
        QVERIFY(stamina.numericValueKnown);
        QCOMPARE(stamina.numericValue, 74.0);
        const GrayEngine::StatusRecord stunned = bridge.state().statusRecord(
            QStringLiteral("IconSTUNNED"));
        QCOMPARE(stunned.value, QStringLiteral("y"));
        QVERIFY(stunned.activeKnown);
        QVERIFY(stunned.active);
        const GrayEngine::StatusRecord hidden = bridge.state().statusRecord(
            QStringLiteral("IconHIDDEN"));
        QVERIFY(hidden.activeKnown);
        QVERIFY(!hidden.active);
    }

    void keepsLoginAndCombatVisibleInMainOutput() {
        const QString fixturePath = QFINDTESTDATA("fixtures/login-combat-main-output.xml");
        QVERIFY2(!fixturePath.isEmpty(), "login/combat fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);

        QStringList mainOutput;
        bool promptSeen = false;
        connect(&bridge, &GrayEngine::ParserSignalBridge::rawText,
                this, [&mainOutput, &promptSeen](QByteArray text, bool prompt) {
                    mainOutput.append(QString::fromUtf8(text));
                    promptSeen = promptSeen || prompt;
                });

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        parser.onProcess(payload);

        const QString output = mainOutput.join("\n");
        QVERIFY(output.contains("Lich connection established."));
        QVERIFY(output.contains("You strike at a stone golem."));
        QVERIFY(output.contains("The blow lands hard."));
        QVERIFY(promptSeen);
        QVERIFY(bridge.state().combatText().contains("stone golem"));
    }

    void preservesStreamRoutingAcrossArbitraryTcpChunks() {
        const QString fixturePath = QFINDTESTDATA("fixtures/login-combat-main-output.xml");
        QVERIFY2(!fixturePath.isEmpty(), "login/combat fixture was not found");

        QFile fixture(fixturePath);
        QVERIFY(fixture.open(QIODevice::ReadOnly | QIODevice::Text));

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);

        QStringList mainOutput;
        bool promptSeen = false;
        connect(&bridge, &GrayEngine::ParserSignalBridge::rawText,
                this, [&mainOutput, &promptSeen](QByteArray text, bool prompt) {
                    mainOutput.append(QString::fromUtf8(text));
                    promptSeen = promptSeen || prompt;
                });

        QByteArray payload = fixture.readAll();
        payload.replace("\n", "\r\n");
        for (int index = 0; index < payload.size(); ++index) {
            parser.onProcess(payload.mid(index, 1));
        }

        const QString output = mainOutput.join("\n");
        QVERIFY(output.contains("Lich connection established."));
        QVERIFY(output.contains("You strike at a stone golem."));
        QVERIFY(output.contains("The blow lands hard."));
        QVERIFY(promptSeen);
        QVERIFY(bridge.state().combatText().contains("stone golem"));
    }

    void preservesEarliestIngressForSplitLinesWithoutTaintingLaterLines() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);

        struct SeenLine {
            QString text;
            qint64 ingressSequence = 0;
        };
        QList<SeenLine> seen;
        connect(&bridge, &GrayEngine::ParserSignalBridge::rawTextWithProvenance,
                this, [&seen](QByteArray text, bool, qint64, qint64 ingress) {
                    seen.append({QString::fromUtf8(text), ingress});
                });

        GrayEngine::IngressBatch batch;
        batch.append(QByteArray("You bull-"), 71);
        batch.append(QByteArray(
            "rush at an adult wyvern.\r\nYou bob suddenly.\r\n"), 72);
        parser.processReplayData(batch);

        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen.at(0).text, QStringLiteral(
            "You bull-rush at an adult wyvern."));
        QCOMPARE(seen.at(0).ingressSequence, qint64(71));
        QCOMPARE(seen.at(1).text, QStringLiteral("You bob suddenly."));
        QCOMPARE(seen.at(1).ingressSequence, qint64(72));
    }
};

QTEST_MAIN(EngineCombatTest)
#include "tst_engine_combat.moc"
