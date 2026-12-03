#include "packagedgamedataruntime.h"

#include "sqlitegamedataservice.h"

#include <QDir>

namespace GrayEngine {

struct PackagedGameDataRuntime::Impl {
    std::unique_ptr<SqliteGameDataService> storage;
    std::unique_ptr<CachingGameDataService> cache;

    Impl(const QString &applicationDirectory,
         const GameDataCacheLimits &cacheLimits) {
        const QString artifact = QDir(QDir::cleanPath(applicationDirectory))
                .filePath(QStringLiteral("game-data/spells.sqlite3"));
        storage.reset(new SqliteGameDataService(artifact));
        cache.reset(new CachingGameDataService(storage.get(), cacheLimits));
    }
};

PackagedGameDataRuntime::PackagedGameDataRuntime(
        const QString &applicationDirectory,
        const GameDataCacheLimits &cacheLimits)
    : impl_(new Impl(applicationDirectory, cacheLimits)) {}

PackagedGameDataRuntime::~PackagedGameDataRuntime() = default;

GameDataService *PackagedGameDataRuntime::service() {
    return impl_->cache.get();
}

GameDataPackInfo PackagedGameDataRuntime::packInfo() const {
    return impl_->cache->packInfo();
}

GameDataCacheStats PackagedGameDataRuntime::cacheStats() const {
    return impl_->cache->stats();
}

} // namespace GrayEngine
