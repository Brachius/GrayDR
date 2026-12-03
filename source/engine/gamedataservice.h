#ifndef GRAYENGINE_GAMEDATASERVICE_H
#define GRAYENGINE_GAMEDATASERVICE_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <utility>

namespace GrayEngine {

enum class GameDataError {
    None,
    InvalidQuery,
    Unavailable,
    IncompatiblePack,
    CorruptPack,
    ResultTooLarge
};

struct GameDataQueryLimits {
    int maximumLookupUtf8Bytes = 128;
    int maximumLookupResultUtf8Bytes = 4 * 1024;
    int maximumFilterUtf8Bytes = 128;
    int maximumRecordFieldUtf8Bytes = 512;
    int maximumContinuationBytes = 256;
    int defaultPageRows = 25;
    int maximumPageRows = 100;
    qint64 maximumPageUtf8Bytes = 256 * 1024;
};

struct GameDataValidationResult {
    bool valid = false;
    GameDataError error = GameDataError::InvalidQuery;
    QString diagnostic;
};

// This first record is intentionally a typed, evidence-backed subset of the
// current spell corpus. More fields remain provisional until their consumers
// and source semantics have fixture coverage.
struct SpellRecord {
    QString name;
    QString abbreviation;
    QString skill;
    QString manaType;
    QString preparation;
    QString guild;
    int baseMana = -1;
    int minimumMana = -1;
    int maximumMana = -1;
    int minimumRank = -1;
    int maximumRank = -1;
    bool harmless = false;
    bool ritual = false;
    bool cyclic = false;
};

struct SpellLookupQuery {
    SpellLookupQuery() = default;
    explicit SpellLookupQuery(QString lookupTerm)
        : term(std::move(lookupTerm)) {}

    // Exact canonical-name or abbreviation lookup. Matching rules are owned
    // by the service and must be deterministic for one pack generation.
    QString term;
};

struct SpellPageQuery {
    QString namePrefix;
    QString skill;
    QString guild;
    QString manaType;
    QByteArray continuation;
    int limit = 25;
};

struct SpellLookupResult {
    GameDataError error = GameDataError::None;
    QString diagnostic;
    bool found = false;
    SpellRecord spell;
    quint64 packGeneration = 0;

    bool ok() const { return error == GameDataError::None; }
};

struct SpellPageResult {
    GameDataError error = GameDataError::None;
    QString diagnostic;
    QList<SpellRecord> spells;
    QByteArray continuation;
    bool hasMore = false;
    quint64 packGeneration = 0;

    bool ok() const { return error == GameDataError::None; }
    qint64 retainedUtf8Bytes() const;
};

struct GameDataPackInfo {
    GameDataError error = GameDataError::None;
    QString diagnostic;
    int schemaVersion = 0;
    quint64 generation = 0;
    QByteArray sourceSha256;
    int spellCount = 0;
    int recipeCount = 0;

    bool available() const { return error == GameDataError::None && schemaVersion > 0; }
};

// Crafting recipe subset used by the crafting activities (sew/forge/
// workorders now; remedy/enchant fields carried for their coming ports).
// Integers use -1 for "absent"; parts is the ordered assembly-part list.
struct RecipeRecord {
    QString name;
    QString noun;
    QString type;
    int chapter = -1;
    int volume = -1;
    QString material;
    bool workOrder = false;
    QStringList parts;
    QString herb1;
    int herb1Stock = -1;
    QString herb2;
    int herb2Stock = -1;
    QString container;
    int item = -1;
    int enchantStock1 = -1;
    QString enchantStockName1;
    int enchantStock2 = -1;
    QString enchantStockName2;
    int enchantStock3 = -1;
    QString enchantStockName3;
    int enchantStock4 = -1;
    QString enchantStockName4;
};

struct RecipePageQuery {
    // Case-insensitive substring of the recipe name (Lich recipe_lookup /
    // workorder_recipes override semantics).
    QString nameContains;
    // Up to four discipline types matched case-insensitively (OR).
    QStringList types;
    QString material;
    bool workOrderOnly = false;
    QByteArray continuation;
    int limit = 25;
};

struct RecipePageResult {
    GameDataError error = GameDataError::None;
    QString diagnostic;
    QList<RecipeRecord> recipes;
    QByteArray continuation;
    bool hasMore = false;
    quint64 packGeneration = 0;

    bool ok() const { return error == GameDataError::None; }
};

class GameDataQueryPolicy {
public:
    static GameDataValidationResult validate(
            const SpellLookupQuery &query,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
    static GameDataValidationResult validate(
            const SpellPageQuery &query,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
    static GameDataValidationResult validate(
            const SpellLookupResult &result,
            const SpellLookupQuery &query,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
    static GameDataValidationResult validate(
            const SpellPageResult &result,
            const SpellPageQuery &query,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
    static GameDataValidationResult validate(
            const RecipePageQuery &query,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
};

// Frontends and script adapters depend only on this typed logical boundary.
// Storage paths, storage statements, and complete-table access are not public.
class GameDataService {
public:
    virtual ~GameDataService() = default;

    virtual GameDataPackInfo packInfo() const = 0;
    virtual SpellLookupResult lookupSpell(
            const SpellLookupQuery &query) = 0;
    virtual SpellPageResult findSpells(const SpellPageQuery &query) = 0;
    virtual RecipePageResult findRecipes(const RecipePageQuery &query) = 0;

    // Diagnostic memory accounting (.memory report, 2026-08-31):
    // approximate bytes and entry count retained by internal caches.
    // Zero when the implementation keeps none.
    virtual qint64 cacheRetainedBytes() const { return 0; }
    virtual int cacheEntries() const { return 0; }
};

} // namespace GrayEngine

#endif // GRAYENGINE_GAMEDATASERVICE_H
