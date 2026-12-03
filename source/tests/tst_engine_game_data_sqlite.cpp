#include <QtTest>

#include <QFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "spellpackbuilder.h"
#include "sqlitegamedataservice.h"

using namespace GrayEngine;

namespace {

struct FixtureSpell {
    const char *name;
    const char *abbreviation;
    const char *skill;
    const char *guild;
    const char *manaType;
    int mana;
};

QByteArray fixtureSource() {
    const FixtureSpell spells[] = {
        {"Alpha Force", "AF", "Utility", "Bard", "ap", 5},
        {"Beta Ward", "BW", "Warding", "Ranger", "life", 8},
        {"Delta Fire", "DF", "Targeted Magic", "Warrior Mage", "elemental", 12},
        {"Epsilon Ease", "EE", "Utility", "Bard", "ap", 3},
        {"Gamma Glow", "GG", "Utility", "Ranger", "life", 6},
        {"Zeta Zephyr", "ZZ", "Warding", "Bard", "ap", 10}
    };
    QByteArray source = QByteArrayLiteral("---\nspell_data:\n");
    for (const FixtureSpell &spell : spells) {
        source += "  ";
        source += spell.name;
        source += ":\n    skill: ";
        source += spell.skill;
        source += "\n    abbrev: ";
        source += spell.abbreviation;
        source += "\n    mana: ";
        source += QByteArray::number(spell.mana);
        source += "\n    mana_type: ";
        source += spell.manaType;
        source += "\n    prep: prepare\n    guild: ";
        source += spell.guild;
        source += "\n    minrank: 0\n    maxrank: 500\n    minmana: 1\n    maxmana: 100\n";
    }
    return source;
}

QString buildFixturePack(QTemporaryDir *temporary) {
    const QString path = temporary->filePath(QStringLiteral("spells.sqlite3"));
    const SpellPackBuildResult result = SpellPackBuilder::build(
            fixtureSource(), QStringLiteral("sqlite-service-fixture.yaml"), path);
    if (!result.ok)
        qWarning("Fixture pack failed: %s", qPrintable(result.diagnostic));
    return result.ok ? path : QString();
}

QString uniqueConnection(const QString &prefix) {
    return prefix + QLatin1Char('-') +
            QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QSqlDatabase openDatabase(const QString &path,
                          const QString &name,
                          bool immutable) {
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    if (immutable) {
        QUrl url = QUrl::fromLocalFile(path);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("immutable"), QStringLiteral("1"));
        url.setQuery(query);
        database.setConnectOptions(
                QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        database.setDatabaseName(url.toString(QUrl::FullyEncoded));
    } else {
        database.setDatabaseName(path);
    }
    return database;
}

void closeDatabase(QSqlDatabase *database, const QString &name) {
    database->close();
    *database = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

class CrossThreadLookup : public QThread {
public:
    explicit CrossThreadLookup(SqliteGameDataService *service)
        : service_(service) {}

    SpellLookupResult result;

protected:
    void run() override {
        result = service_->lookupSpell(SpellLookupQuery(QStringLiteral("AF")));
    }

private:
    SqliteGameDataService *service_;
};

} // namespace

class EngineGameDataSqliteTest : public QObject {
    Q_OBJECT

private slots:
    void realPackContractWhenRequested();
    void validatedPackInfoAndConnectionLifetime();
    void exactLookupByNameAndAbbreviation();
    void keysetPagesAreOrderedBoundedAndFilterBound();
    void schemaProvidesNamedIndexPlansAndSortOrdinals();
    void unavailableCorruptAndIncompatiblePacksStayDistinct();
    void serviceIsConfinedToItsOwnerThread();
    void concreteHeaderDoesNotPolluteTheCoreContract();
};

void EngineGameDataSqliteTest::realPackContractWhenRequested() {
    const QString packPath = QString::fromLocal8Bit(
            qgetenv("GRAYDR_GAME_DATA_PACK"));
    if (packPath.isEmpty())
        return;

    SqliteGameDataService service(packPath);
    const GameDataPackInfo info = service.packInfo();
    QVERIFY2(info.available(), qPrintable(info.diagnostic));
    const int expectedCount = qEnvironmentVariableIntValue(
            "GRAYDR_GAME_DATA_EXPECTED_SPELLS");
    if (expectedCount > 0)
        QCOMPARE(info.spellCount, expectedCount);
    const QByteArray expectedSource = qgetenv(
            "GRAYDR_GAME_DATA_EXPECTED_SOURCE_SHA256");
    if (!expectedSource.isEmpty())
        QCOMPARE(info.sourceSha256, expectedSource);

    SpellPageQuery query;
    query.limit = 37;
    int recordCount = 0;
    int pageCount = 0;
    QString firstName;
    QSet<QByteArray> continuations;
    while (true) {
        const SpellPageResult page = service.findSpells(query);
        QVERIFY2(page.ok(), qPrintable(page.diagnostic));
        QVERIFY(page.spells.size() <= query.limit);
        QCOMPARE(page.packGeneration, info.generation);
        if (firstName.isEmpty() && !page.spells.isEmpty())
            firstName = page.spells.first().name;
        recordCount += page.spells.size();
        ++pageCount;
        QVERIFY(pageCount < 128);
        if (!page.hasMore)
            break;
        QVERIFY(!page.continuation.isEmpty());
        QVERIFY(!continuations.contains(page.continuation));
        continuations.insert(page.continuation);
        query.continuation = page.continuation;
    }
    QCOMPARE(recordCount, info.spellCount);
    QVERIFY(!firstName.isEmpty());
    const SpellLookupResult lookup = service.lookupSpell(
            SpellLookupQuery(firstName));
    QVERIFY2(lookup.ok(), qPrintable(lookup.diagnostic));
    QVERIFY(lookup.found);
    QCOMPARE(lookup.spell.name, firstName);
}

void EngineGameDataSqliteTest::validatedPackInfoAndConnectionLifetime() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = buildFixturePack(&temporary);
    QVERIFY(!path.isEmpty());
    const QStringList baselineNames = QSqlDatabase::connectionNames();
    QSet<QString> baseline;
    for (const QString &name : baselineNames)
        baseline.insert(name);
    {
        SqliteGameDataService service(path);
        const GameDataPackInfo info = service.packInfo();
        QVERIFY2(info.available(), qPrintable(info.diagnostic));
        QCOMPARE(info.schemaVersion, SpellPackBuilder::SchemaVersion);
        QCOMPARE(info.spellCount, 6);
        QCOMPARE(info.sourceSha256.size(), 64);
        QVERIFY(info.generation > 0);
        QCOMPARE(QSqlDatabase::connectionNames().size(), baseline.size() + 1);
    }
    const QStringList afterNames = QSqlDatabase::connectionNames();
    QSet<QString> after;
    for (const QString &name : afterNames)
        after.insert(name);
    QCOMPARE(after, baseline);
}

void EngineGameDataSqliteTest::exactLookupByNameAndAbbreviation() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = buildFixturePack(&temporary);
    QVERIFY(!path.isEmpty());
    SqliteGameDataService service(path);

    SpellLookupResult result = service.lookupSpell(
            SpellLookupQuery(QStringLiteral("alpha force")));
    QVERIFY2(result.ok(), qPrintable(result.diagnostic));
    QVERIFY(result.found);
    QCOMPARE(result.spell.name, QStringLiteral("Alpha Force"));
    QCOMPARE(result.spell.abbreviation, QStringLiteral("AF"));
    QCOMPARE(result.spell.skill, QStringLiteral("Utility"));
    QCOMPARE(result.spell.guild, QStringLiteral("Bard"));
    QCOMPARE(result.spell.manaType, QStringLiteral("ap"));
    QCOMPARE(result.spell.baseMana, 5);
    QCOMPARE(result.packGeneration, service.packInfo().generation);

    result = service.lookupSpell(SpellLookupQuery(QStringLiteral("bw")));
    QVERIFY(result.ok());
    QVERIFY(result.found);
    QCOMPARE(result.spell.name, QStringLiteral("Beta Ward"));

    result = service.lookupSpell(SpellLookupQuery(QStringLiteral("Missing")));
    QVERIFY(result.ok());
    QVERIFY(!result.found);

    result = service.lookupSpell(SpellLookupQuery(QStringLiteral(" bad ")));
    QCOMPARE(result.error, GameDataError::InvalidQuery);
    QVERIFY(!result.found);
}

void EngineGameDataSqliteTest::keysetPagesAreOrderedBoundedAndFilterBound() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = buildFixturePack(&temporary);
    QVERIFY(!path.isEmpty());
    SqliteGameDataService service(path);

    SpellPageQuery query;
    query.limit = 2;
    SpellPageResult first = service.findSpells(query);
    QVERIFY2(first.ok(), qPrintable(first.diagnostic));
    QCOMPARE(first.spells.size(), 2);
    QCOMPARE(first.spells.at(0).name, QStringLiteral("Alpha Force"));
    QCOMPARE(first.spells.at(1).name, QStringLiteral("Beta Ward"));
    QVERIFY(first.hasMore);
    QVERIFY(!first.continuation.isEmpty());
    QVERIFY(first.continuation.size() < 80);

    query.continuation = first.continuation;
    SpellPageResult second = service.findSpells(query);
    QVERIFY(second.ok());
    QCOMPARE(second.spells.at(0).name, QStringLiteral("Delta Fire"));
    QCOMPARE(second.spells.at(1).name, QStringLiteral("Epsilon Ease"));
    QVERIFY(second.hasMore);
    QVERIFY(second.continuation != first.continuation);

    query.continuation = second.continuation;
    SpellPageResult third = service.findSpells(query);
    QVERIFY(third.ok());
    QCOMPARE(third.spells.at(0).name, QStringLiteral("Gamma Glow"));
    QCOMPARE(third.spells.at(1).name, QStringLiteral("Zeta Zephyr"));
    QVERIFY(!third.hasMore);
    QVERIFY(third.continuation.isEmpty());

    SpellPageQuery utility;
    utility.skill = QStringLiteral("Utility");
    utility.limit = 2;
    const SpellPageResult utilityFirst = service.findSpells(utility);
    QVERIFY(utilityFirst.ok());
    QCOMPARE(utilityFirst.spells.size(), 2);
    QCOMPARE(utilityFirst.spells.at(0).name, QStringLiteral("Alpha Force"));
    QCOMPARE(utilityFirst.spells.at(1).name, QStringLiteral("Epsilon Ease"));
    QVERIFY(utilityFirst.hasMore);

    utility.continuation = utilityFirst.continuation;
    const SpellPageResult utilitySecond = service.findSpells(utility);
    QVERIFY(utilitySecond.ok());
    QCOMPARE(utilitySecond.spells.size(), 1);
    QCOMPARE(utilitySecond.spells.at(0).name, QStringLiteral("Gamma Glow"));
    QVERIFY(!utilitySecond.hasMore);

    SpellPageQuery prefix;
    prefix.namePrefix = QStringLiteral("g");
    prefix.limit = 10;
    const SpellPageResult prefixResult = service.findSpells(prefix);
    QVERIFY(prefixResult.ok());
    QCOMPARE(prefixResult.spells.size(), 1);
    QCOMPARE(prefixResult.spells.first().name, QStringLiteral("Gamma Glow"));

    SpellPageQuery reused;
    reused.skill = QStringLiteral("Warding");
    reused.limit = 2;
    reused.continuation = utilityFirst.continuation;
    const SpellPageResult reusedResult = service.findSpells(reused);
    QCOMPARE(reusedResult.error, GameDataError::InvalidQuery);
    QVERIFY(reusedResult.spells.isEmpty());

    SpellPageQuery malformed;
    malformed.limit = 2;
    malformed.continuation = QByteArrayLiteral("not-a-token");
    const SpellPageResult malformedResult = service.findSpells(malformed);
    QCOMPARE(malformedResult.error, GameDataError::InvalidQuery);
}

void EngineGameDataSqliteTest::schemaProvidesNamedIndexPlansAndSortOrdinals() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = buildFixturePack(&temporary);
    QVERIFY(!path.isEmpty());
    const QString name = uniqueConnection(QStringLiteral("query-plan"));
    QSqlDatabase database = openDatabase(path, name, true);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));

    QSqlQuery columns(database);
    QVERIFY(columns.exec(QStringLiteral("PRAGMA table_info(spells)")));
    bool hasSortOrdinal = false;
    while (columns.next())
        hasSortOrdinal = hasSortOrdinal || columns.value(1).toString() ==
                QStringLiteral("sort_ordinal");
    QVERIFY(hasSortOrdinal);

    QSqlQuery ordinals(database);
    QVERIFY(ordinals.exec(QStringLiteral(
            "SELECT sort_ordinal FROM spells ORDER BY sort_ordinal")));
    int expected = 0;
    while (ordinals.next())
        QCOMPARE(ordinals.value(0).toInt(), expected++);
    QCOMPARE(expected, 6);

    QSqlQuery exactPlan(database);
    QVERIFY(exactPlan.exec(QStringLiteral(
            "EXPLAIN QUERY PLAN SELECT name FROM spells WHERE name_key = 'alpha force'")));
    QVERIFY(exactPlan.next());
    QVERIFY(exactPlan.value(3).toString().contains(
            QStringLiteral("idx_spells_name_key")));

    QSqlQuery pagePlan(database);
    QVERIFY(pagePlan.exec(QStringLiteral(
            "EXPLAIN QUERY PLAN SELECT name FROM spells WHERE sort_ordinal > 1 "
            "ORDER BY sort_ordinal LIMIT 3")));
    QVERIFY(pagePlan.next());
    QVERIFY(pagePlan.value(3).toString().contains(QStringLiteral("idx_spells_page")));

    QSqlQuery filteredPlan(database);
    QVERIFY(filteredPlan.exec(QStringLiteral(
            "EXPLAIN QUERY PLAN SELECT name FROM spells "
            "WHERE skill = 'Utility' AND guild = 'Bard' AND mana_type = 'ap' "
            "AND sort_ordinal > 1 ORDER BY sort_ordinal LIMIT 3")));
    QVERIFY(filteredPlan.next());
    QVERIFY(filteredPlan.value(3).toString().contains(
            QStringLiteral("idx_spells_filters")));
    closeDatabase(&database, name);
}

void EngineGameDataSqliteTest::unavailableCorruptAndIncompatiblePacksStayDistinct() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString goodPath = buildFixturePack(&temporary);
    QVERIFY(!goodPath.isEmpty());

    SqliteGameDataService unavailable(temporary.filePath(QStringLiteral("missing.sqlite3")));
    QCOMPARE(unavailable.packInfo().error, GameDataError::Unavailable);
    QCOMPARE(unavailable.lookupSpell(SpellLookupQuery(QStringLiteral("AF"))).error,
             GameDataError::Unavailable);

    const QString corruptPath = temporary.filePath(QStringLiteral("corrupt.sqlite3"));
    QVERIFY(QFile::copy(goodPath, corruptPath));
    QFile corrupt(corruptPath);
    QVERIFY(corrupt.open(QIODevice::ReadWrite));
    QVERIFY(corrupt.resize(64));
    corrupt.close();
    SqliteGameDataService corruptService(corruptPath);
    QCOMPARE(corruptService.packInfo().error, GameDataError::CorruptPack);

    const QString incompatiblePath = temporary.filePath(
            QStringLiteral("incompatible.sqlite3"));
    QVERIFY(QFile::copy(goodPath, incompatiblePath));
    const QString name = uniqueConnection(QStringLiteral("incompatible-service"));
    QSqlDatabase database = openDatabase(incompatiblePath, name, false);
    QVERIFY2(database.open(), qPrintable(database.lastError().text()));
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 999")));
    closeDatabase(&database, name);
    SqliteGameDataService incompatibleService(incompatiblePath);
    QCOMPARE(incompatibleService.packInfo().error, GameDataError::IncompatiblePack);
}

void EngineGameDataSqliteTest::serviceIsConfinedToItsOwnerThread() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString path = buildFixturePack(&temporary);
    QVERIFY(!path.isEmpty());
    SqliteGameDataService service(path);
    QVERIFY(service.packInfo().available());

    CrossThreadLookup worker(&service);
    worker.start();
    QVERIFY(worker.wait(5000));
    QCOMPARE(worker.result.error, GameDataError::Unavailable);
    QVERIFY(worker.result.diagnostic.contains(QStringLiteral("thread"),
                                               Qt::CaseInsensitive));
    const SpellLookupResult ownerResult = service.lookupSpell(
            SpellLookupQuery(QStringLiteral("AF")));
    QVERIFY(ownerResult.ok());
    QVERIFY(ownerResult.found);
}

void EngineGameDataSqliteTest::concreteHeaderDoesNotPolluteTheCoreContract() {
    QFile adapter(QFINDTESTDATA("../gamedata/sqlitegamedataservice.h"));
    QVERIFY(adapter.open(QIODevice::ReadOnly));
    const QByteArray adapterSource = adapter.readAll();
    QVERIFY(adapterSource.contains("class SqliteGameDataService"));
    QVERIFY(!adapterSource.contains("QWidget"));
    QVERIFY(!adapterSource.contains("QJson"));

    QFile contract(QFINDTESTDATA("../engine/gamedataservice.h"));
    QVERIFY(contract.open(QIODevice::ReadOnly));
    const QByteArray contractSource = contract.readAll();
    QVERIFY(!contractSource.contains("QSql"));
    QVERIFY(!contractSource.contains("sqlite"));
    QVERIFY(!contractSource.contains("packPath"));
}

QTEST_APPLESS_MAIN(EngineGameDataSqliteTest)

#include "tst_engine_game_data_sqlite.moc"
