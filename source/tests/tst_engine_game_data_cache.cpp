#include <QtTest>

#include <QElapsedTimer>
#include <QFile>
#include <QHash>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

#include "cachinggamedataservice.h"
#include "sqlitegamedataservice.h"

using namespace GrayEngine;

namespace {

class CountingGameDataService final : public GameDataService {
public:
    CountingGameDataService() {
        info_.schemaVersion = 2;
        info_.generation = 1;
        info_.sourceSha256 = QByteArray(64, 'a');
        info_.spellCount = 100;
    }

    GameDataPackInfo packInfo() const override { return info_; }

    SpellLookupResult lookupSpell(const SpellLookupQuery &query) override {
        ++lookupCalls;
        ++lookupCallsByKey[query.term.toCaseFolded()];
        SpellLookupResult result;
        result.packGeneration = info_.generation;
        if (query.term.compare(QStringLiteral("error"), Qt::CaseInsensitive) == 0) {
            result.error = GameDataError::Unavailable;
            result.diagnostic = QStringLiteral("synthetic failure");
            return result;
        }
        if (query.term.compare(QStringLiteral("missing"), Qt::CaseInsensitive) == 0)
            return result;
        result.found = true;
        result.spell.name = canonicalName(query.term);
        result.spell.abbreviation = result.spell.name.left(2).toUpper();
        result.spell.skill = QStringLiteral("Utility");
        return result;
    }

    SpellPageResult findSpells(const SpellPageQuery &) override {
        ++pageCalls;
        SpellPageResult result;
        result.packGeneration = info_.generation;
        SpellRecord spell;
        spell.name = QStringLiteral("Page Result");
        result.spells.append(spell);
        return result;
    }

    RecipePageResult findRecipes(const RecipePageQuery &) override {
        ++pageCalls;
        RecipePageResult result;
        result.packGeneration = info_.generation;
        return result;
    }

    void setGeneration(quint64 generation) { info_.generation = generation; }

    int lookupCalls = 0;
    int pageCalls = 0;
    QHash<QString, int> lookupCallsByKey;

private:
    static QString canonicalName(const QString &term) {
        if (term.isEmpty())
            return term;
        QString value = term.toCaseFolded();
        value[0] = value.at(0).toUpper();
        return value;
    }

    GameDataPackInfo info_;
};

quint64 privateBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX counters;
    ZeroMemory(&counters, sizeof(counters));
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
            sizeof(counters))) {
        return static_cast<quint64>(counters.PrivateUsage);
    }
#endif
    return 0;
}

} // namespace

class EngineGameDataCacheTest : public QObject {
    Q_OBJECT

private slots:
    void defaultsAndPublicHeaderStayBoundedAndNeutral();
    void repeatedExactAndMissingLookupsShareEntries();
    void leastRecentlyUsedEntriesRespectCountCap();
    void byteCapRejectsOversizedEntries();
    void failuresAreNotCachedAndGenerationChangesClearState();
    void pagesPassThroughWithoutRetention();
    void sixtyFourConsumersShareOneBoundedCache();
    void realPackColdWarmEvidenceWhenRequested();
};

void EngineGameDataCacheTest::defaultsAndPublicHeaderStayBoundedAndNeutral() {
    const GameDataCacheLimits limits;
    QVERIFY(limits.maximumEntries > 0);
    QVERIFY(limits.maximumEntries <= 1024);
    QVERIFY(limits.maximumRetainedBytes >= 64 * 1024);
    QVERIFY(limits.maximumRetainedBytes <= 4 * 1024 * 1024);
    QCOMPARE(GameDataCacheLimits::hardMaximumEntries(), 4096);
    QCOMPARE(GameDataCacheLimits::hardMaximumRetainedBytes(),
             qint64(4 * 1024 * 1024));
    QVERIFY(sizeof(CachingGameDataService) <= 32);

    CountingGameDataService sourceService;
    GameDataCacheLimits excessive;
    excessive.maximumEntries = GameDataCacheLimits::hardMaximumEntries() + 1;
    CachingGameDataService disabled(&sourceService, excessive);
    QVERIFY(!disabled.stats().enabled);
    disabled.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    disabled.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    QCOMPARE(sourceService.lookupCalls, 2);
    QCOMPARE(disabled.stats().entries, 0);

    CachingGameDataService unavailable(nullptr);
    QVERIFY(!unavailable.stats().enabled);
    QCOMPARE(unavailable.packInfo().error, GameDataError::Unavailable);
    QCOMPARE(unavailable.lookupSpell(
            SpellLookupQuery(QStringLiteral("Alpha"))).error,
            GameDataError::Unavailable);
    SpellPageQuery page;
    page.limit = 1;
    QCOMPARE(unavailable.findSpells(page).error, GameDataError::Unavailable);

    QFile header(QFINDTESTDATA("../gamedata/cachinggamedataservice.h"));
    QVERIFY(header.open(QIODevice::ReadOnly));
    const QByteArray source = header.readAll();
    QVERIFY(source.contains("class CachingGameDataService"));
    QVERIFY(!source.contains("QSql"));
    QVERIFY(!source.contains("sqlite"));
    QVERIFY(!source.contains("QWidget"));
    QVERIFY(!source.contains("packPath"));
}

void EngineGameDataCacheTest::repeatedExactAndMissingLookupsShareEntries() {
    CountingGameDataService source;
    CachingGameDataService cache(&source);

    SpellLookupResult result = cache.lookupSpell(
            SpellLookupQuery(QStringLiteral("Alpha")));
    QVERIFY(result.ok());
    QVERIFY(result.found);
    result = cache.lookupSpell(SpellLookupQuery(QStringLiteral("alpha")));
    QVERIFY(result.ok());
    QCOMPARE(result.spell.name, QStringLiteral("Alpha"));
    QCOMPARE(source.lookupCallsByKey.value(QStringLiteral("alpha")), 1);

    QVERIFY(!cache.lookupSpell(SpellLookupQuery(QStringLiteral("missing"))).found);
    QVERIFY(!cache.lookupSpell(SpellLookupQuery(QStringLiteral("MISSING"))).found);
    QCOMPARE(source.lookupCallsByKey.value(QStringLiteral("missing")), 1);

    const GameDataCacheStats stats = cache.stats();
    QCOMPARE(stats.entries, 2);
    QCOMPARE(stats.hits, quint64(2));
    QCOMPARE(stats.misses, quint64(2));
    QCOMPARE(stats.inserts, quint64(2));
    QVERIFY(stats.retainedBytes > 0);
    QVERIFY(stats.retainedBytes <= GameDataCacheLimits().maximumRetainedBytes);
}

void EngineGameDataCacheTest::leastRecentlyUsedEntriesRespectCountCap() {
    CountingGameDataService source;
    GameDataCacheLimits limits;
    limits.maximumEntries = 2;
    limits.maximumRetainedBytes = 1024 * 1024;
    CachingGameDataService cache(&source, limits);

    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Beta")));
    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Gamma")));
    QCOMPARE(source.lookupCalls, 3);
    QCOMPARE(cache.stats().entries, 2);
    QCOMPARE(cache.stats().evictions, quint64(1));

    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Beta")));
    QCOMPARE(source.lookupCalls, 4);
    QCOMPARE(cache.stats().entries, 2);
    QCOMPARE(cache.stats().evictions, quint64(2));
}

void EngineGameDataCacheTest::byteCapRejectsOversizedEntries() {
    CountingGameDataService source;
    GameDataCacheLimits limits;
    limits.maximumEntries = 8;
    limits.maximumRetainedBytes = 1;
    CachingGameDataService cache(&source, limits);

    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    QCOMPARE(source.lookupCalls, 2);
    QCOMPARE(cache.stats().entries, 0);
    QCOMPARE(cache.stats().retainedBytes, qint64(0));
    QCOMPARE(cache.stats().oversizedSkips, quint64(2));
}

void EngineGameDataCacheTest::failuresAreNotCachedAndGenerationChangesClearState() {
    CountingGameDataService source;
    CachingGameDataService cache(&source);

    QCOMPARE(cache.lookupSpell(SpellLookupQuery(QStringLiteral("error"))).error,
             GameDataError::Unavailable);
    QCOMPARE(cache.lookupSpell(SpellLookupQuery(QStringLiteral("ERROR"))).error,
             GameDataError::Unavailable);
    QCOMPARE(source.lookupCallsByKey.value(QStringLiteral("error")), 2);
    QCOMPARE(cache.stats().failedSkips, quint64(2));
    QCOMPARE(cache.stats().entries, 0);

    cache.lookupSpell(SpellLookupQuery(QStringLiteral("Alpha")));
    QCOMPARE(cache.stats().entries, 1);
    source.setGeneration(2);
    const SpellLookupResult refreshed = cache.lookupSpell(
            SpellLookupQuery(QStringLiteral("Alpha")));
    QVERIFY(refreshed.ok());
    QCOMPARE(refreshed.packGeneration, quint64(2));
    QCOMPARE(source.lookupCallsByKey.value(QStringLiteral("alpha")), 2);
    QCOMPARE(cache.stats().generationResets, quint64(1));
    QCOMPARE(cache.stats().generation, quint64(2));
    QCOMPARE(cache.stats().entries, 1);
}

void EngineGameDataCacheTest::pagesPassThroughWithoutRetention() {
    CountingGameDataService source;
    CachingGameDataService cache(&source);
    SpellPageQuery query;
    query.limit = 10;

    QCOMPARE(cache.findSpells(query).spells.size(), 1);
    QCOMPARE(cache.findSpells(query).spells.size(), 1);
    QCOMPARE(source.pageCalls, 2);
    QCOMPARE(cache.stats().entries, 0);
    QCOMPARE(cache.stats().pagePassThroughs, quint64(2));
}

void EngineGameDataCacheTest::sixtyFourConsumersShareOneBoundedCache() {
    CountingGameDataService source;
    GameDataCacheLimits limits;
    limits.maximumEntries = 32;
    limits.maximumRetainedBytes = 128 * 1024;
    CachingGameDataService cache(&source, limits);
    QStringList terms;
    for (int index = 0; index < 16; ++index)
        terms.append(QStringLiteral("Spell %1").arg(index, 2, 10, QLatin1Char('0')));

    for (int character = 0; character < 64; ++character) {
        for (const QString &term : terms) {
            const SpellLookupResult result = cache.lookupSpell(
                    SpellLookupQuery(term));
            QVERIFY(result.ok());
            QVERIFY(result.found);
        }
    }

    const GameDataCacheStats stats = cache.stats();
    QCOMPARE(source.lookupCalls, terms.size());
    QCOMPARE(stats.entries, terms.size());
    QCOMPARE(stats.misses, quint64(terms.size()));
    QCOMPARE(stats.hits, quint64((64 - 1) * terms.size()));
    QVERIFY(stats.retainedBytes <= limits.maximumRetainedBytes);
}

void EngineGameDataCacheTest::realPackColdWarmEvidenceWhenRequested() {
    const QString packPath = QString::fromLocal8Bit(
            qgetenv("GRAYDR_GAME_DATA_PACK"));
    if (packPath.isEmpty())
        return;

    SqliteGameDataService source(packPath);
    QVERIFY2(source.packInfo().available(),
             qPrintable(source.packInfo().diagnostic));
    SpellPageQuery pageQuery;
    pageQuery.limit = 16;
    const SpellPageResult page = source.findSpells(pageQuery);
    QVERIFY2(page.ok(), qPrintable(page.diagnostic));
    QCOMPARE(page.spells.size(), 16);

    QStringList terms;
    for (const SpellRecord &spell : page.spells)
        terms.append(spell.name);
    GameDataCacheLimits limits;
    limits.maximumEntries = 64;
    limits.maximumRetainedBytes = 256 * 1024;
    CachingGameDataService cache(&source, limits);
    const quint64 privateBefore = privateBytes();

    QElapsedTimer coldTimer;
    coldTimer.start();
    for (const QString &term : terms)
        QVERIFY(cache.lookupSpell(SpellLookupQuery(term)).found);
    const qint64 coldNanoseconds = coldTimer.nsecsElapsed();
    const quint64 privateAfterCold = privateBytes();

    QElapsedTimer warmTimer;
    warmTimer.start();
    for (int character = 1; character < 64; ++character) {
        for (const QString &term : terms)
            QVERIFY(cache.lookupSpell(SpellLookupQuery(term)).found);
    }
    const qint64 warmNanoseconds = warmTimer.nsecsElapsed();
    const quint64 privateAfterCacheHits = privateBytes();

    QElapsedTimer uncachedTimer;
    uncachedTimer.start();
    for (int character = 1; character < 64; ++character) {
        for (const QString &term : terms)
            QVERIFY(source.lookupSpell(SpellLookupQuery(term)).found);
    }
    const qint64 uncachedNanoseconds = uncachedTimer.nsecsElapsed();
    const quint64 privateAfterUncached = privateBytes();
    const GameDataCacheStats stats = cache.stats();
    QCOMPARE(stats.entries, terms.size());
    QCOMPARE(stats.misses, quint64(terms.size()));
    QCOMPARE(stats.hits, quint64((64 - 1) * terms.size()));
    QVERIFY(stats.retainedBytes <= limits.maximumRetainedBytes);

    const quint64 cachePrivatePeak = qMax(privateAfterCold,
                                          privateAfterCacheHits);
    const quint64 cachePrivateDelta = cachePrivatePeak > privateBefore
            ? cachePrivatePeak - privateBefore : 0;
    const quint64 comparisonPrivatePeak = qMax(cachePrivatePeak,
                                               privateAfterUncached);
    const quint64 comparisonPrivateDelta = comparisonPrivatePeak > privateBefore
            ? comparisonPrivatePeak - privateBefore : 0;
    if (privateBefore > 0) {
        QVERIFY(cachePrivateDelta <= 4 * 1024 * 1024);
        QVERIFY(comparisonPrivateDelta <= 4 * 1024 * 1024);
    }
    QVERIFY2(warmNanoseconds < uncachedNanoseconds,
             "Shared-cache warm access must beat the same real SQLite workload.");
    qInfo().noquote()
            << "game-data-cache-evidence|characters=64|terms=" +
               QString::number(terms.size()) +
               "|entries=" + QString::number(stats.entries) +
               "|accounted_retained_bytes=" +
               QString::number(stats.retainedBytes) +
               "|private_delta_bytes=" + QString::number(cachePrivateDelta) +
               "|uncached_comparison_private_delta_bytes=" +
               QString::number(comparisonPrivateDelta) +
               "|cold_ns=" + QString::number(coldNanoseconds) +
               "|warm_ns=" + QString::number(warmNanoseconds) +
               "|uncached_ns=" + QString::number(uncachedNanoseconds) +
               "|cold_ns_per_lookup=" +
               QString::number(coldNanoseconds / terms.size()) +
               "|warm_ns_per_lookup=" +
               QString::number(warmNanoseconds / ((64 - 1) * terms.size())) +
               "|uncached_ns_per_lookup=" +
               QString::number(uncachedNanoseconds /
                               ((64 - 1) * terms.size())) +
               "|hits=" + QString::number(stats.hits) +
               "|misses=" + QString::number(stats.misses);
}

QTEST_APPLESS_MAIN(EngineGameDataCacheTest)

#include "tst_engine_game_data_cache.moc"
