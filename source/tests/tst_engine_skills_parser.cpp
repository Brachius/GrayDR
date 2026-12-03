#include <QtTest/QtTest>

#include <QFile>
#include <QSignalSpy>

#include "gamedatacontainer.h"
#include "parsersignalbridge.h"
#include "sessionstate.h"
#include "xml/xmlparserthread.h"

namespace {

QByteArray skillFixture() {
    const QString path = QFINDTESTDATA("fixtures/skills-legacy-reference.xml");
    if (path.isEmpty())
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QByteArray payload = file.readAll();
    payload.replace("\n", "\r\n");
    return payload;
}

void feedOneByteAtATime(XmlParserThread* parser, const QByteArray& payload) {
    for (const char byte : payload)
        parser->processReplayData(QByteArray(1, byte));
}

} // namespace

class EngineSkillsParserTest : public QObject {
    Q_OBJECT

private slots:
    void projectsLegacyFullBriefRemovalAndPrompt() {
        const QByteArray payload = skillFixture();
        QVERIFY2(!payload.isEmpty(), "skills fixture was not found");

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        parser.processReplayData(payload);

        QCOMPARE(bridge.state().skillCount(), 3);
        QVERIFY(!bridge.state().skillCollectionMetadata().complete);
        bool found = false;
        GrayEngine::SkillRecord climbing = bridge.state().skillRecord(
            QStringLiteral("climbing"), &found);
        QVERIFY(found);
        QCOMPARE(climbing.rank, 222);
        QCOMPARE(climbing.percent, 53);
        QCOMPARE(climbing.mindstate, 24);
        QCOMPARE(climbing.metadata.provenance,
                 QStringLiteral("experience-component"));
        GrayEngine::SkillRecord crossbow = bridge.state().skillRecord(
            QStringLiteral("LIGHT CROSSBOW"), &found);
        QVERIFY(found);
        QCOMPARE(crossbow.rank, 394);
        QCOMPARE(crossbow.percent, 62);
        QCOMPARE(crossbow.mindstate, 14);
        bridge.state().skillRecord(QStringLiteral("Appraisal"), &found);
        QVERIFY(found);
        const GrayEngine::SkillRecord appraisal = bridge.state().skillRecord(
            QStringLiteral("Appraisal"), &found);
        QVERIFY(found);
        QCOMPARE(appraisal.rank, 559);
        QCOMPARE(appraisal.percent, 26);
        QCOMPARE(appraisal.mindstate, 0);
    }

    void preservesResultsAcrossOneByteStreamBoundaries() {
        const QByteArray payload = skillFixture();
        QVERIFY2(!payload.isEmpty(), "skills fixture was not found");

        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        feedOneByteAtATime(&parser, payload);

        QCOMPARE(bridge.state().skillCount(), 3);
        QVERIFY(!bridge.state().skillCollectionMetadata().complete);
        bool found = false;
        QCOMPARE(bridge.state().skillRecord(QStringLiteral("Climbing"), &found).rank,
                 222);
        QVERIFY(found);
    }

    void clearResetsMindstatesWithoutDiscardingKnownRanks() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        parser.processReplayData(
            "<component id='exp Athletics'>Athletics: 542 37% analyzing</component>\r\n"
            "<prompt time='1786572000'>&gt;</prompt>\r\n");
        QCOMPARE(bridge.state().skillCount(), 1);
        QVERIFY(!data->getExp().isEmpty());

        parser.processReplayData("<clearStream id='experience'/>\r\n");
        QCOMPARE(bridge.state().skillCount(), 1);
        QVERIFY(!bridge.state().skillCollectionMetadata().complete);
        bool found = false;
        const GrayEngine::SkillRecord athletics = bridge.state().skillRecord(
            QStringLiteral("Athletics"), &found);
        QVERIFY(found);
        QCOMPARE(athletics.rank, 542);
        QCOMPARE(athletics.percent, 37);
        QCOMPARE(athletics.mindstate, 0);
        QVERIFY(data->getExp().isEmpty());
    }

    // Experience gains (2026-09-29): only a rise of the mind state is a
    // gain; the first sight of a skill, a drop, and the game resending the
    // whole experience list are not.
    void recordsOnlyUpwardMindstateSteps() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy gained(&bridge,
            &GrayEngine::ParserSignalBridge::skillGained);

        parser.processReplayData(
            "<component id='exp First Aid'>First Aid: 60 25% pondering</component>\r\n"
            "<prompt time='1786572000'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 0);

        parser.processReplayData(
            "<component id='exp First Aid'>First Aid: 60 25% concentrating</component>\r\n"
            "<prompt time='1786572001'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 1);
        QCOMPARE(gained.at(0).at(0).toString(), QStringLiteral("First Aid"));
        QCOMPARE(gained.at(0).at(1).toInt(), 2);
        QCOMPARE(gained.at(0).at(2).toInt(), 7);

        parser.processReplayData(
            "<component id='exp First Aid'>First Aid: 60 26% ruminating</component>\r\n"
            "<prompt time='1786572002'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 1);

        // The whole list is resent: every mind state is cleared first, then
        // the same value arrives again. That is not a gain of 8.
        parser.processReplayData(
            "<clearStream id='experience'/>\r\n"
            "<component id='exp First Aid'>First Aid: 60 26% ruminating</component>\r\n"
            "<prompt time='1786572003'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 1);

        parser.processReplayData(
            "<component id='exp First Aid'>First Aid: 60 27% attentive</component>\r\n"
            "<prompt time='1786572004'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 2);
        QCOMPARE(gained.at(1).at(1).toInt(), 2);
        QCOMPARE(gained.at(1).at(2).toInt(), 8);

        // An emptied line is clear; the next value is a gain from 0.
        parser.processReplayData(
            "<component id='exp First Aid'></component>\r\n"
            "<prompt time='1786572005'>&gt;</prompt>\r\n"
            "<component id='exp First Aid'>First Aid: 60 27% dabbling</component>\r\n"
            "<prompt time='1786572006'>&gt;</prompt>\r\n");
        QCOMPARE(gained.count(), 3);
        QCOMPARE(gained.at(2).at(1).toInt(), 1);
        QCOMPARE(gained.at(2).at(2).toInt(), 0);

        const QList<GrayEngine::SkillGainRecord> all =
            bridge.state().skillGainsSince(0);
        QCOMPARE(all.size(), 3);
        QCOMPARE(bridge.state().skillGainsSince(all.at(1).serial).size(), 1);
        QCOMPARE(bridge.state().latestSkillGainSerial(), all.at(2).serial);
    }

    void malformedReplacementDoesNotOverwriteTypedRecord() {
        GameDataContainer* data = GameDataContainer::Create(this);
        XmlParserThread parser(this, data);
        GrayEngine::ParserSignalBridge bridge(&parser, data, this);
        QSignalSpy rejectedSpy(&bridge,
            &GrayEngine::ParserSignalBridge::skillRejected);
        parser.processReplayData(
            "<component id='exp Athletics'>Athletics: 542 37% analyzing</component>\r\n");
        parser.processReplayData(
            "<component id='exp Athletics'>Athletics: 999 200% clear</component>\r\n");

        bool found = false;
        const GrayEngine::SkillRecord record = bridge.state().skillRecord(
            QStringLiteral("Athletics"), &found);
        QVERIFY(found);
        QCOMPARE(record.rank, 542);
        QCOMPARE(record.percent, 37);
        QCOMPARE(rejectedSpy.count(), 1);
        QCOMPARE(rejectedSpy.at(0).at(0).toString(), QStringLiteral("Athletics"));
        QCOMPARE(rejectedSpy.at(0).at(1).toString(),
                 QStringLiteral("invalid_percent"));
    }
};

QTEST_MAIN(EngineSkillsParserTest)
#include "tst_engine_skills_parser.moc"
