#include "cachinggamedataservice.h"

#include <QHash>

#include <list>
#include <limits>

namespace GrayEngine {
namespace {

void incrementSaturated(quint64 *value) {
    if (*value < std::numeric_limits<quint64>::max())
        ++(*value);
}

SpellLookupResult unavailableLookup() {
    SpellLookupResult result;
    result.error = GameDataError::Unavailable;
    result.diagnostic = QStringLiteral("game-data cache has no source service");
    return result;
}

SpellPageResult unavailablePage() {
    SpellPageResult result;
    result.error = GameDataError::Unavailable;
    result.diagnostic = QStringLiteral("game-data cache has no source service");
    return result;
}

qint64 stringCapacityBytes(const QString &value) {
    return static_cast<qint64>(value.capacity()) *
            static_cast<qint64>(sizeof(QChar));
}

} // namespace

struct CachingGameDataService::Impl {
    struct Entry {
        QString key;
        SpellLookupResult result;
        qint64 retainedBytes = 0;
    };

    typedef std::list<Entry> EntryList;
    typedef EntryList::iterator EntryIterator;

    GameDataService *source = nullptr;
    GameDataCacheLimits limits;
    GameDataCacheStats stats;
    EntryList entries;
    QHash<QString, EntryIterator> byKey;

    Impl(GameDataService *sourceService, const GameDataCacheLimits &cacheLimits)
        : source(sourceService), limits(cacheLimits) {
        stats.enabled = source != nullptr && limits.maximumEntries > 0 &&
                limits.maximumEntries <= GameDataCacheLimits::hardMaximumEntries() &&
                limits.maximumRetainedBytes > 0 &&
                limits.maximumRetainedBytes <=
                    GameDataCacheLimits::hardMaximumRetainedBytes();
    }

    static qint64 entryBytes(const QString &key,
                             const SpellLookupResult &result) {
        // Includes fixed headroom for the list/hash allocation nodes. Qt
        // strings are implicitly shared between the list entry and hash key,
        // so their backing capacity is counted once here.
        qint64 bytes = static_cast<qint64>(sizeof(Entry)) + 128;
        bytes += stringCapacityBytes(key);
        bytes += stringCapacityBytes(result.diagnostic);
        bytes += stringCapacityBytes(result.spell.name);
        bytes += stringCapacityBytes(result.spell.abbreviation);
        bytes += stringCapacityBytes(result.spell.skill);
        bytes += stringCapacityBytes(result.spell.manaType);
        bytes += stringCapacityBytes(result.spell.preparation);
        bytes += stringCapacityBytes(result.spell.guild);
        return bytes;
    }

    void clearEntries() {
        entries.clear();
        byKey.clear();
        stats.entries = 0;
        stats.retainedBytes = 0;
    }

    void synchronizeGeneration() {
        if (source == nullptr)
            return;
        const GameDataPackInfo info = source->packInfo();
        if (!info.available()) {
            if (!entries.empty())
                clearEntries();
            stats.generation = 0;
            return;
        }
        if (stats.generation != 0 && stats.generation != info.generation) {
            clearEntries();
            incrementSaturated(&stats.generationResets);
        }
        stats.generation = info.generation;
    }

    bool find(const QString &key, SpellLookupResult *result) {
        const auto found = byKey.find(key);
        if (found == byKey.end())
            return false;
        entries.splice(entries.begin(), entries, found.value());
        *result = entries.front().result;
        incrementSaturated(&stats.hits);
        return true;
    }

    void evictBack() {
        EntryIterator last = entries.end();
        --last;
        stats.retainedBytes -= last->retainedBytes;
        byKey.remove(last->key);
        entries.erase(last);
        --stats.entries;
        incrementSaturated(&stats.evictions);
    }

    void insert(const QString &key, const SpellLookupResult &result) {
        const qint64 retainedBytes = entryBytes(key, result);
        if (retainedBytes > limits.maximumRetainedBytes) {
            incrementSaturated(&stats.oversizedSkips);
            return;
        }
        Entry entry;
        entry.key = key;
        entry.result = result;
        entry.retainedBytes = retainedBytes;
        entries.push_front(entry);
        byKey.insert(entries.front().key, entries.begin());
        ++stats.entries;
        stats.retainedBytes += retainedBytes;
        incrementSaturated(&stats.inserts);
        while (stats.entries > limits.maximumEntries ||
               stats.retainedBytes > limits.maximumRetainedBytes) {
            evictBack();
        }
    }
};

CachingGameDataService::CachingGameDataService(
        GameDataService *source, const GameDataCacheLimits &limits)
    : impl_(new Impl(source, limits)) {}

CachingGameDataService::~CachingGameDataService() = default;

GameDataPackInfo CachingGameDataService::packInfo() const {
    if (impl_->source == nullptr) {
        GameDataPackInfo result;
        result.error = GameDataError::Unavailable;
        result.diagnostic = QStringLiteral("game-data cache has no source service");
        return result;
    }
    return impl_->source->packInfo();
}

SpellLookupResult CachingGameDataService::lookupSpell(
        const SpellLookupQuery &query) {
    if (impl_->source == nullptr)
        return unavailableLookup();
    if (!impl_->stats.enabled)
        return impl_->source->lookupSpell(query);

    impl_->synchronizeGeneration();
    const QString key = query.term.toCaseFolded();
    SpellLookupResult result;
    if (impl_->find(key, &result))
        return result;

    incrementSaturated(&impl_->stats.misses);
    result = impl_->source->lookupSpell(query);
    if (!result.ok() || result.packGeneration == 0 ||
            result.packGeneration != impl_->stats.generation) {
        incrementSaturated(&impl_->stats.failedSkips);
        return result;
    }
    impl_->insert(key, result);
    return result;
}

SpellPageResult CachingGameDataService::findSpells(
        const SpellPageQuery &query) {
    if (impl_->source == nullptr)
        return unavailablePage();
    incrementSaturated(&impl_->stats.pagePassThroughs);
    return impl_->source->findSpells(query);
}

RecipePageResult CachingGameDataService::findRecipes(
        const RecipePageQuery &query) {
    if (impl_->source == nullptr) {
        RecipePageResult result;
        result.error = GameDataError::Unavailable;
        result.diagnostic = QStringLiteral("game-data source is unavailable");
        return result;
    }
    incrementSaturated(&impl_->stats.pagePassThroughs);
    return impl_->source->findRecipes(query);
}

GameDataCacheStats CachingGameDataService::stats() const {
    return impl_->stats;
}

void CachingGameDataService::clear() {
    impl_->clearEntries();
}

} // namespace GrayEngine
