#ifndef GRAYENGINE_SPELLPACKBUILDER_H
#define GRAYENGINE_SPELLPACKBUILDER_H

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include "spellpackformat.h"

namespace GrayEngine {

enum class SpellPackError {
    None,
    InvalidSource,
    DuplicateRecord,
    StorageFailure,
    IncompatiblePack,
    CorruptPack
};

struct SpellPackBuildResult {
    bool ok = false;
    SpellPackError error = SpellPackError::InvalidSource;
    QString diagnostic;
    QByteArray sourceSha256;
    QByteArray packSha256;
    int spellCount = 0;
    int recipeCount = 0;
    quint64 generation = 0;
};

struct SpellPackValidationResult {
    bool ok = false;
    SpellPackError error = SpellPackError::CorruptPack;
    QString diagnostic;
    int schemaVersion = 0;
    QByteArray sourceSha256;
    QByteArray packSha256;
    int spellCount = 0;
    int recipeCount = 0;
    quint64 generation = 0;
};

// Development/package tooling boundary. Runtime consumers depend on
// GameDataService and never receive source paths, SQL, or this builder.
class SpellPackBuilder {
public:
    static const int SchemaVersion = SpellPackFormat::SchemaVersion;

    // Spells-only build: the pack carries an empty recipes table.
    static SpellPackBuildResult build(const QByteArray &yamlSource,
                                      const QString &sourceName,
                                      const QString &destinationPath);
    // Full build: spells plus crafting recipes (base-recipes.yaml).
    static SpellPackBuildResult build(const QByteArray &yamlSource,
                                      const QString &sourceName,
                                      const QByteArray &recipesYamlSource,
                                      const QString &recipesSourceName,
                                      const QString &destinationPath);
    static SpellPackValidationResult validate(const QString &packPath);
};

} // namespace GrayEngine

#endif // GRAYENGINE_SPELLPACKBUILDER_H
