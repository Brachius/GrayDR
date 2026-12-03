#include <QtTest>

#include <QFile>

#include "gamedataservice.h"

using namespace GrayEngine;

class EngineGameDataContractTest : public QObject {
    Q_OBJECT

private slots:
    void limitsAreExplicitAndBounded();
    void exactLookupRejectsInvalidTerms();
    void exactLookupResultsAreBounded();
    void pageQueryUsesBoundedKeysetPagination();
    void pageResultsEnforceOrderingCountAndByteBounds();
    void missingLookupIsDistinctFromServiceFailure();
    void publicContractIsFrontendAndStorageNeutral();
};

void EngineGameDataContractTest::limitsAreExplicitAndBounded() {
    const GameDataQueryLimits limits;
    QCOMPARE(limits.maximumLookupUtf8Bytes, 128);
    QCOMPARE(limits.maximumLookupResultUtf8Bytes, 4 * 1024);
    QCOMPARE(limits.maximumFilterUtf8Bytes, 128);
    QCOMPARE(limits.maximumContinuationBytes, 256);
    QCOMPARE(limits.maximumPageRows, 100);
    QCOMPARE(limits.maximumPageUtf8Bytes, 256 * 1024);
    QVERIFY(limits.defaultPageRows > 0);
    QVERIFY(limits.defaultPageRows <= limits.maximumPageRows);
}

void EngineGameDataContractTest::exactLookupResultsAreBounded() {
    const SpellLookupQuery query(QStringLiteral("MAF"));
    const GameDataQueryLimits limits;
    SpellLookupResult result;
    result.found = true;
    result.spell.name = QStringLiteral("Manifest Force");
    result.spell.abbreviation = QStringLiteral("MAF");
    result.spell.skill = QStringLiteral("Warding");
    QVERIFY(GameDataQueryPolicy::validate(result, query, limits).valid);

    result.spell.minimumMana = 100;
    result.spell.maximumMana = 1;
    QVERIFY(!GameDataQueryPolicy::validate(result, query, limits).valid);

    result.spell.minimumMana = -1;
    result.spell.maximumMana = -1;
    result.spell.skill = QString(513, QLatin1Char('x'));
    QVERIFY(!GameDataQueryPolicy::validate(result, query, limits).valid);

    result.found = false;
    result.error = GameDataError::Unavailable;
    QVERIFY(GameDataQueryPolicy::validate(result, query, limits).valid);
    result.found = true;
    QVERIFY(!GameDataQueryPolicy::validate(result, query, limits).valid);
}

void EngineGameDataContractTest::exactLookupRejectsInvalidTerms() {
    const GameDataQueryLimits limits;
    QVERIFY(GameDataQueryPolicy::validate(
            SpellLookupQuery(QStringLiteral("Manifest Force")), limits).valid);

    GameDataValidationResult result = GameDataQueryPolicy::validate(
            SpellLookupQuery(QStringLiteral("   ")), limits);
    QVERIFY(!result.valid);
    QCOMPARE(result.error, GameDataError::InvalidQuery);

    result = GameDataQueryPolicy::validate(
            SpellLookupQuery(QString(129, QLatin1Char('x'))), limits);
    QVERIFY(!result.valid);
    QCOMPARE(result.error, GameDataError::InvalidQuery);

    result = GameDataQueryPolicy::validate(
            SpellLookupQuery(QStringLiteral("Manifest\nForce")), limits);
    QVERIFY(!result.valid);
}

void EngineGameDataContractTest::pageQueryUsesBoundedKeysetPagination() {
    const GameDataQueryLimits limits;
    SpellPageQuery query;
    query.namePrefix = QStringLiteral("M");
    query.skill = QStringLiteral("Warding");
    query.limit = limits.maximumPageRows;
    query.continuation = QByteArrayLiteral("opaque_cursor_1");
    QVERIFY(GameDataQueryPolicy::validate(query, limits).valid);

    query.limit = 0;
    QVERIFY(!GameDataQueryPolicy::validate(query, limits).valid);
    query.limit = limits.maximumPageRows + 1;
    QVERIFY(!GameDataQueryPolicy::validate(query, limits).valid);

    query.limit = 10;
    query.continuation = QByteArray(limits.maximumContinuationBytes + 1, 'x');
    QVERIFY(!GameDataQueryPolicy::validate(query, limits).valid);
    query.continuation = QByteArray("bad\0cursor", 10);
    QVERIFY(!GameDataQueryPolicy::validate(query, limits).valid);

    query.continuation.clear();
    query.guild = QString(129, QLatin1Char('g'));
    QVERIFY(!GameDataQueryPolicy::validate(query, limits).valid);
}

void EngineGameDataContractTest::pageResultsEnforceOrderingCountAndByteBounds() {
    const GameDataQueryLimits limits;
    SpellPageQuery query;
    query.limit = 2;

    SpellRecord burden;
    burden.name = QStringLiteral("Burden");
    burden.abbreviation = QStringLiteral("BURDEN");
    burden.skill = QStringLiteral("Debilitation");
    burden.manaType = QStringLiteral("ap");
    burden.preparation = QStringLiteral("prepare");
    burden.baseMana = 1;

    SpellRecord dispel;
    dispel.name = QStringLiteral("Dispel");
    dispel.abbreviation = QStringLiteral("DISPEL");
    dispel.skill = QStringLiteral("Utility");
    dispel.manaType = QStringLiteral("ap");
    dispel.preparation = QStringLiteral("prepare");
    dispel.baseMana = 15;

    SpellPageResult page;
    page.spells = {burden, dispel};
    page.hasMore = true;
    page.continuation = QByteArrayLiteral("after_dispel");
    QVERIFY(GameDataQueryPolicy::validate(page, query, limits).valid);
    QVERIFY(page.retainedUtf8Bytes() > 0);
    QVERIFY(page.retainedUtf8Bytes() < limits.maximumPageUtf8Bytes);

    page.spells = {dispel, burden};
    QVERIFY(!GameDataQueryPolicy::validate(page, query, limits).valid);

    page.spells = {burden, dispel, burden};
    QVERIFY(!GameDataQueryPolicy::validate(page, query, limits).valid);

    page.spells = {burden};
    page.continuation.clear();
    QVERIFY(!GameDataQueryPolicy::validate(page, query, limits).valid);

    page.spells.clear();
    page.hasMore = true;
    page.continuation = QByteArrayLiteral("impossible_empty_page");
    QVERIFY(!GameDataQueryPolicy::validate(page, query, limits).valid);

    GameDataQueryLimits tiny = limits;
    tiny.maximumPageUtf8Bytes = 8;
    page.spells = {burden};
    page.hasMore = false;
    page.continuation.clear();
    QVERIFY(!GameDataQueryPolicy::validate(page, query, tiny).valid);
}

void EngineGameDataContractTest::missingLookupIsDistinctFromServiceFailure() {
    SpellLookupResult missing;
    QVERIFY(missing.ok());
    QVERIFY(!missing.found);

    SpellLookupResult unavailable;
    unavailable.error = GameDataError::Unavailable;
    unavailable.diagnostic = QStringLiteral("game-data pack is unavailable");
    QVERIFY(!unavailable.ok());
    QVERIFY(!unavailable.found);
}

void EngineGameDataContractTest::publicContractIsFrontendAndStorageNeutral() {
    QFile header(QFINDTESTDATA("../engine/gamedataservice.h"));
    QVERIFY(header.open(QIODevice::ReadOnly));
    const QByteArray source = header.readAll();
    QVERIFY(!source.contains("QSql"));
    QVERIFY(!source.contains("QWidget"));
    QVERIFY(!source.contains("QJson"));
    QVERIFY(!source.contains("QVariant"));
    QVERIFY(!source.contains("sqlite"));
    QVERIFY(source.contains("class GameDataService"));
    QVERIFY(source.contains("lookupSpell"));
    QVERIFY(source.contains("findSpells"));
}

QTEST_APPLESS_MAIN(EngineGameDataContractTest)

#include "tst_engine_game_data_contract.moc"
