#include <QtTest>

#include <QDir>
#include <QFile>
#include <QSet>
#include <QSqlDatabase>
#include <QTemporaryDir>

#include "packagedgamedataruntime.h"
#include "spellpackbuilder.h"

using namespace GrayEngine;

namespace {

QByteArray fixtureSource() {
    return QByteArrayLiteral(
            "---\n"
            "spell_data:\n"
            "  Alpha Force:\n"
            "    skill: Utility\n"
            "    abbrev: AF\n"
            "    mana: 5\n"
            "    guild: Bard\n"
            "  Beta Ward:\n"
            "    skill: Warding\n"
            "    abbrev: BW\n"
            "    mana: 8\n"
            "    guild: Ranger\n");
}

QString createPackagedFixture(QTemporaryDir *temporary) {
    const QString directory = temporary->filePath(QStringLiteral("game-data"));
    if (!QDir().mkpath(directory))
        return QString();
    const QString path = QDir(directory).filePath(QStringLiteral("spells.sqlite3"));
    const SpellPackBuildResult result = SpellPackBuilder::build(
            fixtureSource(), QStringLiteral("packaged-runtime-fixture.yaml"), path);
    if (!result.ok)
        qWarning("Packaged runtime fixture failed: %s", qPrintable(result.diagnostic));
    return result.ok ? path : QString();
}

QSet<QString> connectionSet() {
    QSet<QString> result;
    for (const QString &name : QSqlDatabase::connectionNames())
        result.insert(name);
    return result;
}

} // namespace

class EngineGameDataRuntimeTest : public QObject {
    Q_OBJECT

private slots:
    void realPackWhenRequested();
    void fixedPrivateConventionLoadsAndCachesPack();
    void missingOrMisplacedPackFailsClosed();
    void teardownClosesThePrivateConnection();
    void publicCompositionHeaderDoesNotExposeStorageDetails();
};

void EngineGameDataRuntimeTest::realPackWhenRequested() {
    const QString applicationDirectory = QString::fromLocal8Bit(
            qgetenv("GRAYDR_GAME_DATA_PACKAGE_ROOT"));
    if (applicationDirectory.isEmpty())
        return;
    PackagedGameDataRuntime runtime(applicationDirectory);
    const GameDataPackInfo info = runtime.packInfo();
    QVERIFY2(info.available(), qPrintable(info.diagnostic));
    QCOMPARE(info.spellCount, 379);
    QVERIFY(runtime.service() != nullptr);
    const SpellLookupResult lookup = runtime.service()->lookupSpell(
            SpellLookupQuery(QStringLiteral("Manifest Force")));
    QVERIFY2(lookup.ok(), qPrintable(lookup.diagnostic));
    QVERIFY(lookup.found);
    QCOMPARE(lookup.spell.name, QStringLiteral("Manifest Force"));
}

void EngineGameDataRuntimeTest::fixedPrivateConventionLoadsAndCachesPack() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QVERIFY(!createPackagedFixture(&temporary).isEmpty());

    PackagedGameDataRuntime runtime(temporary.path());
    const GameDataPackInfo info = runtime.packInfo();
    QVERIFY2(info.available(), qPrintable(info.diagnostic));
    QCOMPARE(info.spellCount, 2);
    QVERIFY(runtime.service() != nullptr);

    SpellLookupResult result = runtime.service()->lookupSpell(
            SpellLookupQuery(QStringLiteral("af")));
    QVERIFY2(result.ok(), qPrintable(result.diagnostic));
    QVERIFY(result.found);
    QCOMPARE(result.spell.name, QStringLiteral("Alpha Force"));
    result = runtime.service()->lookupSpell(
            SpellLookupQuery(QStringLiteral("AF")));
    QVERIFY(result.ok());
    QVERIFY(result.found);
    const GameDataCacheStats stats = runtime.cacheStats();
    QCOMPARE(stats.entries, 1);
    QCOMPARE(stats.misses, quint64(1));
    QCOMPARE(stats.hits, quint64(1));
}

void EngineGameDataRuntimeTest::missingOrMisplacedPackFailsClosed() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    PackagedGameDataRuntime missingRuntime(missing.path());
    QCOMPARE(missingRuntime.packInfo().error, GameDataError::Unavailable);
    QVERIFY(missingRuntime.service() != nullptr);
    QCOMPARE(missingRuntime.service()->lookupSpell(
            SpellLookupQuery(QStringLiteral("AF"))).error,
            GameDataError::Unavailable);

    QTemporaryDir misplaced;
    QVERIFY(misplaced.isValid());
    const QString wrongPath = misplaced.filePath(QStringLiteral("spells.sqlite3"));
    const SpellPackBuildResult result = SpellPackBuilder::build(
            fixtureSource(), QStringLiteral("misplaced.yaml"), wrongPath);
    QVERIFY2(result.ok, qPrintable(result.diagnostic));
    PackagedGameDataRuntime misplacedRuntime(misplaced.path());
    QCOMPARE(misplacedRuntime.packInfo().error, GameDataError::Unavailable);
}

void EngineGameDataRuntimeTest::teardownClosesThePrivateConnection() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QVERIFY(!createPackagedFixture(&temporary).isEmpty());
    const QSet<QString> before = connectionSet();
    {
        PackagedGameDataRuntime runtime(temporary.path());
        QVERIFY(runtime.packInfo().available());
        QCOMPARE(connectionSet().size(), before.size() + 1);
    }
    QCOMPARE(connectionSet(), before);
}

void EngineGameDataRuntimeTest::publicCompositionHeaderDoesNotExposeStorageDetails() {
    QFile header(QFINDTESTDATA("../gamedata/packagedgamedataruntime.h"));
    QVERIFY(header.open(QIODevice::ReadOnly));
    const QByteArray source = header.readAll();
    QVERIFY(source.contains("class PackagedGameDataRuntime"));
    QVERIFY(!source.contains("QSql"));
    QVERIFY(!source.contains("sqlite"));
    QVERIFY(!source.contains("packPath"));
    QVERIFY(!source.contains("QWidget"));
    QVERIFY(!source.contains("QJson"));
}

QTEST_APPLESS_MAIN(EngineGameDataRuntimeTest)

#include "tst_engine_game_data_runtime.moc"
