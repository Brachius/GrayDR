#ifndef GRAYENGINE_SQLITEGAMEDATASERVICE_H
#define GRAYENGINE_SQLITEGAMEDATASERVICE_H

#include "gamedataservice.h"

#include <memory>

namespace GrayEngine {

// Thread-confined runtime adapter over one immutable spell pack. The logical
// GameDataService contract remains storage-neutral; construction/wiring owns
// the private pack path and this concrete type.
class SqliteGameDataService final : public GameDataService {
public:
    explicit SqliteGameDataService(
            const QString &packPath,
            const GameDataQueryLimits &limits = GameDataQueryLimits());
    ~SqliteGameDataService() override;

    SqliteGameDataService(const SqliteGameDataService &) = delete;
    SqliteGameDataService &operator=(const SqliteGameDataService &) = delete;

    GameDataPackInfo packInfo() const override;
    SpellLookupResult lookupSpell(const SpellLookupQuery &query) override;
    SpellPageResult findSpells(const SpellPageQuery &query) override;
    RecipePageResult findRecipes(const RecipePageQuery &query) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace GrayEngine

#endif // GRAYENGINE_SQLITEGAMEDATASERVICE_H
