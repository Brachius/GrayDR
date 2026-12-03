#ifndef GRAYENGINE_CACHINGGAMEDATASERVICE_H
#define GRAYENGINE_CACHINGGAMEDATASERVICE_H

#include "gamedataservice.h"

#include <memory>

namespace GrayEngine {

struct GameDataCacheLimits {
    int maximumEntries = 256;
    qint64 maximumRetainedBytes = 512 * 1024;

    static int hardMaximumEntries() { return 4096; }
    static qint64 hardMaximumRetainedBytes() { return 4 * 1024 * 1024; }
};

struct GameDataCacheStats {
    bool enabled = false;
    int entries = 0;
    qint64 retainedBytes = 0;
    quint64 generation = 0;
    quint64 hits = 0;
    quint64 misses = 0;
    quint64 inserts = 0;
    quint64 evictions = 0;
    quint64 oversizedSkips = 0;
    quint64 failedSkips = 0;
    quint64 generationResets = 0;
    quint64 pagePassThroughs = 0;
};

// Thread-confined, process/execution-context shared cache over one logical
// service. It retains only bounded exact lookup results; pages always pass
// through so browse traffic cannot duplicate large result sets in memory.
// The caller owns source and must keep it alive longer than this wrapper.
class CachingGameDataService final : public GameDataService {
public:
    explicit CachingGameDataService(
            GameDataService *source,
            const GameDataCacheLimits &limits = GameDataCacheLimits());
    ~CachingGameDataService() override;

    CachingGameDataService(const CachingGameDataService &) = delete;
    CachingGameDataService &operator=(const CachingGameDataService &) = delete;

    GameDataPackInfo packInfo() const override;
    SpellLookupResult lookupSpell(const SpellLookupQuery &query) override;
    SpellPageResult findSpells(const SpellPageQuery &query) override;
    // Recipe pages pass through uncached, exactly like spell pages.
    RecipePageResult findRecipes(const RecipePageQuery &query) override;

    GameDataCacheStats stats() const;
    void clear();

    qint64 cacheRetainedBytes() const override {
        return stats().retainedBytes;
    }
    int cacheEntries() const override { return stats().entries; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace GrayEngine

#endif // GRAYENGINE_CACHINGGAMEDATASERVICE_H
