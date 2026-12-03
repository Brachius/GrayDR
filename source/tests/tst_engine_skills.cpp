#include <QtTest/QtTest>

#include "commandrouter.h"
#include "luaengine.h"
#include "sessionstate.h"
#include "skillcatalogparser.h"
#include "skillstateparser.h"

class EngineSkillsTest : public QObject {
    Q_OBJECT

private slots:
    void parsesFullAndBriefValues() {
        GrayEngine::SkillParseResult full = GrayEngine::SkillStateParser::parse(
            QStringLiteral("Climbing"),
            QStringLiteral("        Climbing:  222 53% cogitating   "), false);
        QVERIFY2(full.valid, qPrintable(full.error));
        QCOMPARE(full.record.name, QStringLiteral("Climbing"));
        QCOMPARE(full.record.rank, 222);
        QCOMPARE(full.record.percent, 53);
        QCOMPARE(full.record.mindstate, 24);

        GrayEngine::SkillParseResult brief = GrayEngine::SkillStateParser::parse(
            QStringLiteral("Light Crossbow"),
            QStringLiteral("     LX:  394 62%  [14/34]"), true);
        QVERIFY2(brief.valid, qPrintable(brief.error));
        QCOMPARE(brief.record.name, QStringLiteral("Light Crossbow"));
        QCOMPARE(brief.record.rank, 394);
        QCOMPARE(brief.record.percent, 62);
        QCOMPARE(brief.record.mindstate, 14);
    }

    void normalizesCappedSkillsToPermanentMindLock() {
        const GrayEngine::SkillParseResult capped =
            GrayEngine::SkillStateParser::parse(
                QStringLiteral("Locksmithing"),
                QStringLiteral("Locksmithing: 1750 00% clear"), false);
        QVERIFY2(capped.valid, qPrintable(capped.error));
        QCOMPARE(capped.record.rank, GrayEngine::CappedSkillRank);
        QCOMPARE(capped.record.mindstate, GrayEngine::CappedSkillMindstate);

        GrayEngine::SessionState state;
        GrayEngine::SkillRecord direct;
        direct.name = QStringLiteral("Appraisal");
        direct.rank = 1750;
        direct.percent = 0;
        direct.mindstate = 0;
        QVERIFY(state.upsertSkill(direct, 1, QStringLiteral("synthetic")));
        QCOMPARE(state.skillRecord(QStringLiteral("Appraisal")).mindstate, 34);
        QVERIFY(state.clearSkillMindstate(QStringLiteral("Appraisal"), 2,
                                         QStringLiteral("clear")));
        QCOMPARE(state.skillRecord(QStringLiteral("Appraisal")).mindstate, 34);
        QCOMPARE(state.clearSkillMindstates(3, QStringLiteral("clear-all")), 1);
        QCOMPARE(state.skillRecord(QStringLiteral("Appraisal")).mindstate, 34);
    }

    void parsesLiveDerivedTwoColumnCatalogLinesWithinBounds() {
        QVERIFY(GrayEngine::SkillCatalogParser::isCatalogCommand(
            QStringLiteral("  EXP   ALL  0 ")));
        QVERIFY(!GrayEngine::SkillCatalogParser::isCatalogCommand(
            QStringLiteral("exp")));

        const QList<GrayEngine::SkillRecord> records =
            GrayEngine::SkillCatalogParser::parseLine(QStringLiteral(
                "<span>Shield Usage: 123 45% very focused (21/34)  "
                "Light Edged: 98 7% clear (0/34)</span>"));
        QCOMPARE(records.size(), 2);
        QCOMPARE(records.at(0).name, QStringLiteral("Shield Usage"));
        QCOMPARE(records.at(0).rank, 123);
        QCOMPARE(records.at(0).percent, 45);
        QCOMPARE(records.at(0).mindstate, 21);
        QCOMPARE(records.at(1).name, QStringLiteral("Light Edged"));
        QCOMPARE(records.at(1).mindstate, 0);

        QVERIFY(GrayEngine::SkillCatalogParser::parseLine(
            QStringLiteral("Not a skill line")).isEmpty());
        QVERIFY(GrayEngine::SkillCatalogParser::parseLine(
            QStringLiteral("Broken: 10 200% clear (0/34)")).isEmpty());
        QVERIFY(GrayEngine::SkillCatalogParser::parseLine(
            QString(GrayEngine::MaximumSkillCatalogLineUtf8Bytes + 1,
                    QLatin1Char('x'))).isEmpty());
    }

    void recognizesEveryCanonicalMindstate() {
        const QStringList expected = {
            QStringLiteral("clear"), QStringLiteral("dabbling"),
            QStringLiteral("perusing"), QStringLiteral("learning"),
            QStringLiteral("thoughtful"), QStringLiteral("thinking"),
            QStringLiteral("considering"), QStringLiteral("pondering"),
            QStringLiteral("ruminating"), QStringLiteral("concentrating"),
            QStringLiteral("attentive"), QStringLiteral("deliberative"),
            QStringLiteral("interested"), QStringLiteral("examining"),
            QStringLiteral("understanding"), QStringLiteral("absorbing"),
            QStringLiteral("intrigued"), QStringLiteral("scrutinizing"),
            QStringLiteral("analyzing"), QStringLiteral("studious"),
            QStringLiteral("focused"), QStringLiteral("very focused"),
            QStringLiteral("engaged"), QStringLiteral("very engaged"),
            QStringLiteral("cogitating"), QStringLiteral("fascinated"),
            QStringLiteral("captivated"), QStringLiteral("engrossed"),
            QStringLiteral("riveted"), QStringLiteral("very riveted"),
            QStringLiteral("rapt"), QStringLiteral("very rapt"),
            QStringLiteral("enthralled"), QStringLiteral("nearly locked"),
            QStringLiteral("mind lock")
        };
        QCOMPARE(expected.size(), 35);
        for (int index = 0; index < expected.size(); ++index) {
            QCOMPARE(GrayEngine::SkillStateParser::mindstateName(index),
                     expected.at(index));
            const QString value = QStringLiteral("Test Skill: 1 02% %1")
                                      .arg(expected.at(index));
            const GrayEngine::SkillParseResult parsed =
                GrayEngine::SkillStateParser::parse(
                    QStringLiteral("Test Skill"), value, false);
            QVERIFY2(parsed.valid, qPrintable(parsed.error));
            QCOMPARE(parsed.record.mindstate, index);
        }
    }

    void rejectsMalformedAndOversizedValues() {
        const auto parse = [](const QString& name, const QString& text,
                              bool brief = false) {
            return GrayEngine::SkillStateParser::parse(name, text, brief);
        };
        QVERIFY(!parse(QString(), QStringLiteral("X: 1 2% clear")).valid);
        QCOMPARE(parse(QString(), QStringLiteral("X: 1 2% clear")).error,
                 QStringLiteral("invalid_name"));
        QCOMPARE(parse(QString(129, QLatin1Char('x')),
                       QStringLiteral("X: 1 2% clear")).error,
                 QStringLiteral("name_too_long"));
        QCOMPARE(parse(QStringLiteral("X"), QString(513, QLatin1Char('x'))).error,
                 QStringLiteral("value_too_long"));
        QCOMPARE(parse(QStringLiteral("X"), QStringLiteral("X: rank unknown")).error,
                 QStringLiteral("invalid_format"));
        QCOMPARE(parse(QStringLiteral("X"), QStringLiteral("X: 1 101% clear")).error,
                 QStringLiteral("invalid_percent"));
        QCOMPARE(parse(QStringLiteral("X"), QStringLiteral("X: 1 2% brilliant")).error,
                 QStringLiteral("invalid_mindstate"));
        QCOMPARE(parse(QStringLiteral("X"), QStringLiteral("X: 1 2% [35/34]"), true).error,
                 QStringLiteral("invalid_mindstate"));
    }

    void keepsTypedStateExactBoundedAndAtomic() {
        GrayEngine::SessionState state;
        const GrayEngine::SkillParseResult athletics =
            GrayEngine::SkillStateParser::parse(
                QStringLiteral("Athletics"),
                QStringLiteral("Athletics: 542 37% analyzing"), false);
        QVERIFY(athletics.valid);
        QVERIFY(state.upsertSkill(athletics.record, 10,
                                  QStringLiteral("synthetic")));

        bool found = false;
        GrayEngine::SkillRecord record = state.skillRecord(
            QStringLiteral("aThLeTiCs"), &found);
        QVERIFY(found);
        QCOMPARE(record.rank, 542);
        QCOMPARE(record.metadata.sourceSequence, 10);
        QCOMPARE(record.metadata.provenance, QStringLiteral("synthetic"));

        const GrayEngine::SkillParseResult malformed =
            GrayEngine::SkillStateParser::parse(
                QStringLiteral("Athletics"),
                QStringLiteral("Athletics: 999 200% clear"), false);
        QVERIFY(!malformed.valid);
        if (malformed.valid)
            state.upsertSkill(malformed.record, 11, QStringLiteral("synthetic"));
        QCOMPARE(state.skillRecord(QStringLiteral("Athletics"), &found).rank, 542);

        QVERIFY(!state.removeSkill(QStringLiteral("Ath")));
        QVERIFY(state.removeSkill(QStringLiteral("ATHLETICS")));
        state.skillRecord(QStringLiteral("Athletics"), &found);
        QVERIFY(!found);
    }

    void tracksRefreshCompletenessWithoutStaleRecords() {
        GrayEngine::SessionState state;
        GrayEngine::SkillRecord oldRecord;
        oldRecord.name = QStringLiteral("Old Skill");
        oldRecord.rank = 1;
        oldRecord.percent = 2;
        oldRecord.mindstate = 3;
        QVERIFY(state.upsertSkill(oldRecord, 1, QStringLiteral("synthetic")));

        state.beginSkillRefresh(20, QStringLiteral("legacy-recorded-reference"));
        QCOMPARE(state.skillCount(), 0);
        QVERIFY(!state.skillCollectionMetadata().complete);
        QCOMPARE(state.skillCollectionMetadata().sourceSequence, 20);

        const GrayEngine::SkillParseResult appraisal =
            GrayEngine::SkillStateParser::parse(
                QStringLiteral("Appraisal"),
                QStringLiteral("Appraisal: 559 26% intrigued"), false);
        QVERIFY(state.upsertSkill(appraisal.record, 21,
                                  QStringLiteral("legacy-recorded-reference")));
        QVERIFY(!state.skillCollectionMetadata().complete);
        state.completeSkillRefresh(22, QStringLiteral("parser-prompt"));
        QVERIFY(state.skillCollectionMetadata().complete);
        QCOMPARE(state.skillCollectionMetadata().sourceSequence, 22);
        QCOMPARE(state.skillRecords().size(), 1);
    }

    void capsRetainedRecordsAndAllowsReplacementAtCapacity() {
        GrayEngine::SessionState state;
        for (int index = 0; index < GrayEngine::MaximumSkillRecords; ++index) {
            GrayEngine::SkillRecord record;
            record.name = QStringLiteral("Skill %1").arg(index);
            record.rank = index;
            record.percent = index % 101;
            record.mindstate = index % 35;
            QVERIFY(state.upsertSkill(record, index, QStringLiteral("synthetic")));
        }
        QCOMPARE(state.skillCount(), GrayEngine::MaximumSkillRecords);

        GrayEngine::SkillRecord overflow;
        overflow.name = QStringLiteral("Overflow Skill");
        overflow.rank = 1;
        overflow.percent = 1;
        overflow.mindstate = 1;
        QVERIFY(!state.upsertSkill(overflow, 300, QStringLiteral("synthetic")));

        GrayEngine::SkillRecord replacement = overflow;
        replacement.name = QStringLiteral("Skill 0");
        replacement.rank = 900;
        QVERIFY(state.upsertSkill(replacement, 301, QStringLiteral("synthetic")));
        bool found = false;
        QCOMPARE(state.skillRecord(QStringLiteral("skill 0"), &found).rank, 900);
        QVERIFY(found);
        QCOMPARE(state.skillCount(), GrayEngine::MaximumSkillRecords);
    }

    void exposesReadOnlyBoundedLuaApi() {
        GrayEngine::SessionState state;
        state.beginSkillRefresh(1, QStringLiteral("synthetic"));
        for (const QString& value : {
                 QStringLiteral("Athletics: 542 37% analyzing"),
                 QStringLiteral("Appraisal: 1750 00% clear")}) {
            const QString name = value.left(value.indexOf(QLatin1Char(':')));
            const GrayEngine::SkillParseResult parsed =
                GrayEngine::SkillStateParser::parse(name, value, false);
            QVERIFY(state.upsertSkill(parsed.record, 2, QStringLiteral("synthetic")));
        }
        state.completeSkillRefresh(3, QStringLiteral("synthetic"));

        GrayEngine::CommandRouter router;
        GrayEngine::LuaEngine lua(&router, &state);
        QString error;
        QVERIFY2(lua.run(
            "local a,e=dr.skills.get('athletics'); assert(e==nil); "
            "assert(a.name=='Athletics' and a.rank==542 and a.percent==37); "
            "assert(a.mindstate==18 and a.mindstate_name=='analyzing' and not a.capped); "
            "local c=dr.skills.get('Appraisal'); "
            "assert(c.rank==1750 and c.mindstate==34 and c.mindstate_name=='mind lock' and c.capped); "
            "local m,r=dr.skills.get('Missing'); assert(m==nil and r=='not_found'); "
            "local s=dr.skills.snapshot(); assert(s.complete and #s.skills==2); "
            "assert(s.skills[1].name=='Appraisal' and s.skills[2].name=='Athletics'); "
            "assert(dr.skills.clear==nil and dr.skills.set==nil)", &error),
            qPrintable(error));

        QVERIFY(!lua.run("dr.skills.get(7)", &error));
        QVERIFY(error.contains(QStringLiteral("string")));
        error.clear();
        QVERIFY(!lua.run("dr.skills.get(string.rep('x',129))", &error));
        QVERIFY(error.contains(QStringLiteral("128 UTF-8 bytes")));
    }

    void exposesRecordedGainsToLua() {
        GrayEngine::SessionState state;
        QVERIFY(!state.observeSkillMindstate(
            QStringLiteral("First Aid"), 7, false, 0));
        GrayEngine::SkillGainRecord gain;
        QVERIFY(state.observeSkillMindstate(
            QStringLiteral("First Aid"), 9, false, 0, &gain));
        QCOMPARE(gain.change, 2);
        QCOMPARE(gain.from, 7);
        QVERIFY(!state.observeSkillMindstate(
            QStringLiteral("First Aid"), 8, false, 0));
        // A skill the experience line has not reported yet takes its
        // starting point from the skill record.
        QVERIFY(state.observeSkillMindstate(
            QStringLiteral("Evasion"), 5, true, 4));

        GrayEngine::CommandRouter router;
        GrayEngine::LuaEngine lua(&router, &state);
        QString error;
        QVERIFY2(lua.run(
            "local all=dr.skills.gains(); "
            "assert(all.serial==2 and #all.gains==2); "
            "local g=all.gains[1]; "
            "assert(g.skill=='First Aid' and g.change==2 and g.from==7 and g.to==9); "
            "assert(all.gains[2].skill=='Evasion' and all.gains[2].change==1); "
            "local later=dr.skills.gains(1); "
            "assert(#later.gains==1 and later.gains[1].serial==2); "
            "assert(#dr.skills.gains(2).gains==0)", &error),
            qPrintable(error));

        // The record is bounded: the oldest steps fall off.
        for (int index = 0;
             index < 2 * (GrayEngine::MaximumSkillGainRecords + 10); ++index) {
            state.observeSkillMindstate(QStringLiteral("Tactics"),
                                        index % 2 == 0 ? 0 : 3, false, 0);
        }
        QCOMPARE(state.skillGainsSince(0).size(),
                 GrayEngine::MaximumSkillGainRecords);
    }

    void distinguishesUnobservedAbsenceInLua() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine lua(&router, &state);
        QString error;
        QVERIFY2(lua.run(
            "local skill,reason=dr.skills.get('Athletics'); "
            "assert(skill==nil and reason=='not_observed'); "
            "local s=dr.skills.snapshot(); assert(not s.complete and #s.skills==0)",
            &error), qPrintable(error));
    }
};

QTEST_MAIN(EngineSkillsTest)
#include "tst_engine_skills.moc"
