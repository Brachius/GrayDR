#include <QtTest>

#include <memory>
#include <vector>

#include "cachinggamedataservice.h"
#include "gamedataservice.h"
#include "luaengine.h"
#include "packagedgamedataruntime.h"
#include "sessionstate.h"

using namespace GrayEngine;

namespace {

SpellRecord completeSpell(const QString &name = QStringLiteral("Manifest Force")) {
    SpellRecord spell;
    spell.name = name;
    spell.abbreviation = QStringLiteral("MAF");
    spell.skill = QStringLiteral("Debilitation");
    spell.manaType = QStringLiteral("Arcane");
    spell.preparation = QStringLiteral("prepare /mana");
    spell.guild = QStringLiteral("Moon Mage");
    spell.baseMana = 10;
    spell.minimumMana = 5;
    spell.maximumMana = 30;
    spell.minimumRank = 1;
    spell.maximumRank = 1000;
    spell.harmless = false;
    spell.ritual = true;
    spell.cyclic = false;
    return spell;
}

class LuaGameDataStub final : public GameDataService {
public:
    LuaGameDataStub() {
        info.schemaVersion = 2;
        info.generation = 77;
        info.sourceSha256 = QByteArray(64, 'a');
        info.spellCount = 3;
    }

    GameDataPackInfo packInfo() const override { return info; }

    SpellLookupResult lookupSpell(const SpellLookupQuery &query) override {
        ++lookupCalls;
        lastLookup = query;
        SpellLookupResult result;
        result.packGeneration = info.generation;
        if (query.term == QStringLiteral("missing"))
            return result;
        if (query.term.startsWith(QStringLiteral("failure:"))) {
            result.error = errorForName(query.term.mid(8));
            result.diagnostic = QStringLiteral(
                    "C:\\private\\pack.sqlite3 SELECT secret_column");
            return result;
        }
        result.found = true;
        result.spell = completeSpell();
        return result;
    }

    SpellPageResult findSpells(const SpellPageQuery &query) override {
        ++pageCalls;
        lastPage = query;
        SpellPageResult result;
        result.packGeneration = info.generation;
        if (query.skill == QStringLiteral("failure")) {
            result.error = GameDataError::ResultTooLarge;
            result.diagnostic = QStringLiteral(
                    "C:\\private\\pack.sqlite3 query returned too much");
            return result;
        }
        if (query.skill == QStringLiteral("malformed")) {
            for (int index = 0; index <= query.limit; ++index)
                result.spells.append(completeSpell(
                        QStringLiteral("Overflow %1").arg(index, 3, 10,
                                                         QLatin1Char('0'))));
            return result;
        }
        result.spells.append(completeSpell(QStringLiteral("Alpha Ward")));
        result.spells.append(completeSpell(QStringLiteral("Beta Force")));
        result.hasMore = true;
        result.continuation = QByteArrayLiteral("opaque-next-page");
        return result;
    }

    RecipePageResult findRecipes(const RecipePageQuery &query) override {
        ++recipeCalls;
        lastRecipePage = query;
        RecipePageResult result;
        result.packGeneration = info.generation;
        RecipeRecord recipe;
        recipe.name = QStringLiteral("a metal throwing dagger");
        recipe.noun = QStringLiteral("dagger");
        recipe.type = QStringLiteral("weaponsmithing");
        recipe.chapter = 1;
        recipe.volume = 2;
        recipe.workOrder = true;
        recipe.parts = QStringList{QStringLiteral("hilt")};
        result.recipes.append(recipe);
        return result;
    }

    static GameDataError errorForName(const QString &name) {
        if (name == QStringLiteral("invalid_query"))
            return GameDataError::InvalidQuery;
        if (name == QStringLiteral("incompatible_pack"))
            return GameDataError::IncompatiblePack;
        if (name == QStringLiteral("corrupt_pack"))
            return GameDataError::CorruptPack;
        if (name == QStringLiteral("result_too_large"))
            return GameDataError::ResultTooLarge;
        return GameDataError::Unavailable;
    }

    GameDataPackInfo info;
    SpellLookupQuery lastLookup;
    SpellPageQuery lastPage;
    RecipePageQuery lastRecipePage;
    int lookupCalls = 0;
    int pageCalls = 0;
    int recipeCalls = 0;
};

} // namespace

class EngineGameDataLuaTest : public QObject {
    Q_OBJECT

private slots:
    void exactLookupReturnsTypedRecordAndOrdinaryMissing();
    void serviceFailuresExposeStableCodesWithoutDiagnostics();
    void pageQueryMapsStrictOptionsAndOpaqueContinuation();
    void invalidArgumentsAndMalformedResultsFailBeforeMaterialization();
    void recipeQueryMapsOptionsAndReturnsTypedRecords();
    void sixtyFourLuaStatesShareOneExactLookupCache();
    void repeatedPagesDoNotAccumulateEngineRetainedState();
    void realPackWhenRequested();
};

void EngineGameDataLuaTest::exactLookupReturnsTypedRecordAndOrdinaryMissing() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaGameDataStub service;
    lua.setGameDataService(&service);
    QString error;
    QVERIFY2(lua.run(R"lua(
assert(type(dr.game_data) == 'table')
local spell, failure = dr.game_data.spell('MAF')
assert(failure == nil and type(spell) == 'table')
assert(spell.name == 'Manifest Force' and spell.abbreviation == 'MAF')
assert(spell.skill == 'Debilitation' and spell.mana_type == 'Arcane')
assert(spell.preparation == 'prepare /mana' and spell.guild == 'Moon Mage')
assert(spell.base_mana == 10 and spell.minimum_mana == 5 and spell.maximum_mana == 30)
assert(spell.minimum_rank == 1 and spell.maximum_rank == 1000)
assert(spell.harmless == false and spell.ritual == true and spell.cyclic == false)
assert(spell.path == nil and spell.sql == nil and spell.diagnostic == nil)
local missing, missing_error = dr.game_data.spell('missing')
assert(missing == nil and missing_error == nil)
)lua", &error), qPrintable(error));
    QCOMPARE(service.lookupCalls, 2);
    QCOMPARE(service.lastLookup.term, QStringLiteral("missing"));
}

void EngineGameDataLuaTest::serviceFailuresExposeStableCodesWithoutDiagnostics() {
    const QStringList codes = {
        QStringLiteral("invalid_query"), QStringLiteral("unavailable"),
        QStringLiteral("incompatible_pack"), QStringLiteral("corrupt_pack"),
        QStringLiteral("result_too_large")
    };
    for (const QString &code : codes) {
        SessionState state;
        LuaEngine lua(nullptr, &state);
        LuaGameDataStub service;
        lua.setGameDataService(&service);
        QString error;
        const QString script = QStringLiteral(
                "local value, reason=dr.game_data.spell('failure:%1'); "
                "assert(value==nil and reason=='%1'); "
                "assert(not tostring(reason):find('private',1,true))").arg(code);
        QVERIFY2(lua.run(script, &error), qPrintable(error));
    }

    SessionState state;
    LuaEngine unavailable(nullptr, &state);
    QString error;
    QVERIFY2(unavailable.run(
            "local value, reason=dr.game_data.spell('MAF'); "
            "assert(value==nil and reason=='unavailable')", &error),
            qPrintable(error));
}

void EngineGameDataLuaTest::pageQueryMapsStrictOptionsAndOpaqueContinuation() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaGameDataStub service;
    lua.setGameDataService(&service);
    QString error;
    QVERIFY2(lua.run(R"lua(
local page, failure = dr.game_data.find_spells({
  name_prefix='M', skill='Debilitation', guild='Moon Mage',
  mana_type='Arcane', continuation='opaque-current-page', limit=2
})
assert(failure == nil and type(page) == 'table')
assert(#page.spells == 2 and page.spells[1].name == 'Alpha Ward')
assert(page.spells[2].name == 'Beta Force')
assert(page.has_more == true and page.continuation == 'opaque-next-page')
assert(page.path == nil and page.sql == nil and page.diagnostic == nil)
)lua", &error), qPrintable(error));
    QCOMPARE(service.pageCalls, 1);
    QCOMPARE(service.lastPage.namePrefix, QStringLiteral("M"));
    QCOMPARE(service.lastPage.skill, QStringLiteral("Debilitation"));
    QCOMPARE(service.lastPage.guild, QStringLiteral("Moon Mage"));
    QCOMPARE(service.lastPage.manaType, QStringLiteral("Arcane"));
    QCOMPARE(service.lastPage.continuation, QByteArray("opaque-current-page"));
    QCOMPARE(service.lastPage.limit, 2);

    QVERIFY2(lua.run(
            "local page, reason=dr.game_data.find_spells({skill='failure',limit=2}); "
            "assert(page==nil and reason=='result_too_large')", &error),
            qPrintable(error));
}

void EngineGameDataLuaTest::recipeQueryMapsOptionsAndReturnsTypedRecords() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaGameDataStub service;
    lua.setGameDataService(&service);
    QString error;
    QVERIFY2(lua.run(R"lua(
local page, failure = dr.game_data.find_recipes({
  name_contains='dagger', types={'weaponsmithing','blacksmithing'},
  work_order=true, limit=10
})
assert(failure == nil and type(page) == 'table')
assert(#page.recipes == 1)
local recipe = page.recipes[1]
assert(recipe.name == 'a metal throwing dagger')
assert(recipe.noun == 'dagger' and recipe.type == 'weaponsmithing')
assert(recipe.chapter == 1 and recipe.volume == 2)
assert(recipe.work_order == true)
assert(#recipe.part == 1 and recipe.part[1] == 'hilt')
)lua", &error), qPrintable(error));
    QCOMPARE(service.recipeCalls, 1);
    QCOMPARE(service.lastRecipePage.nameContains, QStringLiteral("dagger"));
    QCOMPARE(service.lastRecipePage.types.size(), 2);
    QVERIFY(service.lastRecipePage.workOrderOnly);
    QCOMPARE(service.lastRecipePage.limit, 10);

    QVERIFY(!lua.run("dr.game_data.find_recipes({sql='x'})", &error));
    QVERIFY(!lua.run(
        "dr.game_data.find_recipes({types={'a','b','c','d','e'}})", &error));
}

void EngineGameDataLuaTest::invalidArgumentsAndMalformedResultsFailBeforeMaterialization() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaGameDataStub service;
    lua.setGameDataService(&service);
    QString error;

    QVERIFY(!lua.run("dr.game_data.find_spells({sql='select *'})", &error));
    QVERIFY(error.contains(QStringLiteral("unsupported option")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.find_spells({limit=101})", &error));
    QVERIFY(error.contains(QStringLiteral("page size")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.find_spells({limit='2'})", &error));
    QVERIFY(error.contains(QStringLiteral("must be an integer")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.find_spells({limit=2.5})", &error));
    QVERIFY(error.contains(QStringLiteral("must be an integer")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY(!lua.run(
            "dr.game_data.find_spells({limit=9223372036854775807})", &error));
    QVERIFY(error.contains(QStringLiteral("page size")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.spell(string.rep('x',129))", &error));
    QVERIFY(error.contains(QStringLiteral("lookup")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.spell(123)", &error));
    QVERIFY(error.contains(QStringLiteral("must be a string")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run("dr.game_data.spell(string.char(255))", &error));
    QVERIFY(error.contains(QStringLiteral("valid UTF-8")));
    QCOMPARE(service.lookupCalls, 0);

    error.clear();
    QVERIFY(!lua.run(
            "dr.game_data.find_spells({name_prefix=string.char(255)})",
            &error));
    QVERIFY(error.contains(QStringLiteral("valid UTF-8")));
    QCOMPARE(service.pageCalls, 0);

    error.clear();
    QVERIFY2(lua.run(
            "local page, reason=dr.game_data.find_spells({skill='malformed',limit=2}); "
            "assert(page==nil and reason=='result_too_large')", &error),
            qPrintable(error));
    QCOMPARE(service.pageCalls, 1);
}

void EngineGameDataLuaTest::sixtyFourLuaStatesShareOneExactLookupCache() {
    LuaGameDataStub source;
    CachingGameDataService cache(&source);
    std::vector<std::unique_ptr<SessionState>> states;
    std::vector<std::unique_ptr<LuaEngine>> engines;
    states.reserve(64);
    engines.reserve(64);
    for (int index = 0; index < 64; ++index) {
        states.emplace_back(new SessionState);
        engines.emplace_back(new LuaEngine(nullptr, states.back().get()));
        engines.back()->setGameDataService(&cache);
        QString error;
        QVERIFY2(engines.back()->run(
                "local spell, failure=dr.game_data.spell('MAF'); "
                "assert(spell.name=='Manifest Force' and failure==nil)", &error),
                qPrintable(error));
    }
    QCOMPARE(source.lookupCalls, 1);
    QCOMPARE(cache.stats().entries, 1);
    QCOMPARE(cache.stats().misses, quint64(1));
    QCOMPARE(cache.stats().hits, quint64(63));
    quint64 totalLuaBytes = 0;
    for (const std::unique_ptr<LuaEngine> &engine : engines)
        totalLuaBytes += engine->luaMemoryBytes();
    qInfo("game-data-lua-evidence|lua_states=64|total_state_bytes=%llu|average_state_bytes=%llu|cache_entries=1|source_lookups=1",
          static_cast<unsigned long long>(totalLuaBytes),
          static_cast<unsigned long long>(totalLuaBytes / engines.size()));
}

void EngineGameDataLuaTest::repeatedPagesDoNotAccumulateEngineRetainedState() {
    SessionState state;
    LuaEngine lua(nullptr, &state);
    LuaGameDataStub service;
    lua.setGameDataService(&service);
    QString error;
    QVERIFY2(lua.run("collectgarbage('collect')", &error), qPrintable(error));
    const quint64 baseline = lua.luaMemoryBytes();
    QVERIFY2(lua.run(R"lua(
for index=1,500 do
  local page, failure=dr.game_data.find_spells({limit=2})
  assert(#page.spells==2 and failure==nil)
end
collectgarbage('collect')
)lua", &error), qPrintable(error));
    QVERIFY2(lua.luaMemoryBytes() <= baseline + 8192,
             qPrintable(QStringLiteral("baseline=%1 after=%2")
                        .arg(baseline).arg(lua.luaMemoryBytes())));
    QCOMPARE(service.pageCalls, 500);
    qInfo("game-data-lua-retention|queries=500|baseline_bytes=%llu|after_bytes=%llu|delta_bytes=%lld|peak_bytes=%llu",
          static_cast<unsigned long long>(baseline),
          static_cast<unsigned long long>(lua.luaMemoryBytes()),
          static_cast<long long>(lua.luaMemoryBytes())
              - static_cast<long long>(baseline),
          static_cast<unsigned long long>(lua.peakLuaMemoryBytes()));
}

void EngineGameDataLuaTest::realPackWhenRequested() {
    const QString packageRoot = QString::fromLocal8Bit(
            qgetenv("GRAYDR_GAME_DATA_PACKAGE_ROOT"));
    if (packageRoot.isEmpty())
        return;
    PackagedGameDataRuntime runtime(packageRoot);
    QVERIFY2(runtime.packInfo().available(), qPrintable(runtime.packInfo().diagnostic));
    SessionState state;
    LuaEngine lua(nullptr, &state);
    lua.setGameDataService(runtime.service());
    QString error;
    QVERIFY2(lua.run(R"lua(
local spell, failure=dr.game_data.spell('Manifest Force')
assert(failure==nil and spell.name=='Manifest Force')
local page, page_failure=dr.game_data.find_spells({limit=37})
assert(page_failure==nil and #page.spells==37)
assert(type(page.has_more)=='boolean')
)lua", &error), qPrintable(error));
}

QTEST_APPLESS_MAIN(EngineGameDataLuaTest)

#include "tst_engine_game_data_lua.moc"
