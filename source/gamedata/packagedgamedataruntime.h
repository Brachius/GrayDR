#ifndef GRAYENGINE_PACKAGEDGAMEDATARUNTIME_H
#define GRAYENGINE_PACKAGEDGAMEDATARUNTIME_H

#include "cachinggamedataservice.h"

#include <QString>

#include <memory>

namespace GrayEngine {

// Headless composition owner for one packaged immutable data service and one
// bounded cache. The fixed artifact convention and concrete storage objects
// remain in the implementation; consumers receive only GameDataService.
class PackagedGameDataRuntime final {
public:
    explicit PackagedGameDataRuntime(
            const QString &applicationDirectory,
            const GameDataCacheLimits &cacheLimits = GameDataCacheLimits());
    ~PackagedGameDataRuntime();

    PackagedGameDataRuntime(const PackagedGameDataRuntime &) = delete;
    PackagedGameDataRuntime &operator=(const PackagedGameDataRuntime &) = delete;

    GameDataService *service();
    GameDataPackInfo packInfo() const;
    GameDataCacheStats cacheStats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace GrayEngine

#endif // GRAYENGINE_PACKAGEDGAMEDATARUNTIME_H
