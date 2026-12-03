#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "spellpackbuilder.h"

using namespace GrayEngine;

namespace {

QString errorName(SpellPackError error) {
    switch (error) {
    case SpellPackError::None: return QStringLiteral("none");
    case SpellPackError::InvalidSource: return QStringLiteral("invalid_source");
    case SpellPackError::DuplicateRecord: return QStringLiteral("duplicate_record");
    case SpellPackError::StorageFailure: return QStringLiteral("storage_failure");
    case SpellPackError::IncompatiblePack: return QStringLiteral("incompatible_pack");
    case SpellPackError::CorruptPack: return QStringLiteral("corrupt_pack");
    }
    return QStringLiteral("unknown");
}

int emitResult(const QJsonObject &result, int exitCode) {
    QTextStream stream(stdout);
    stream << QJsonDocument(result).toJson(QJsonDocument::Compact) << '\n';
    stream.flush();
    return exitCode;
}

QJsonObject failure(const QString &operation,
                    SpellPackError error,
                    const QString &diagnostic) {
    return QJsonObject{
        {QStringLiteral("operation"), operation},
        {QStringLiteral("status"), QStringLiteral("error")},
        {QStringLiteral("error"), errorName(error)},
        {QStringLiteral("diagnostic"), diagnostic}
    };
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("EngineGameDataPackBuilder"));
    QCommandLineParser parser;
    parser.setApplicationDescription(
            QStringLiteral("Build or validate a deterministic Engine Lab spell pack"));
    parser.addHelpOption();
    QCommandLineOption sourceOption(
            QStringList() << QStringLiteral("source"),
            QStringLiteral("Source base-spells YAML file"), QStringLiteral("path"));
    QCommandLineOption outputOption(
            QStringList() << QStringLiteral("output"),
            QStringLiteral("Destination SQLite spell pack"), QStringLiteral("path"));
    QCommandLineOption recipesOption(
            QStringList() << QStringLiteral("recipes"),
            QStringLiteral("Source base-recipes YAML file (optional)"),
            QStringLiteral("path"));
    QCommandLineOption validateOption(
            QStringList() << QStringLiteral("validate"),
            QStringLiteral("Validate an existing immutable spell pack"),
            QStringLiteral("path"));
    parser.addOption(sourceOption);
    parser.addOption(recipesOption);
    parser.addOption(outputOption);
    parser.addOption(validateOption);
    parser.process(application);

    const QString validatePath = parser.value(validateOption);
    const QString sourcePath = parser.value(sourceOption);
    const QString outputPath = parser.value(outputOption);
    if (!validatePath.isEmpty()) {
        if (!sourcePath.isEmpty() || !outputPath.isEmpty()) {
            return emitResult(failure(QStringLiteral("validate"), SpellPackError::InvalidSource,
                                      QStringLiteral("--validate cannot be combined with --source or --output")), 2);
        }
        const SpellPackValidationResult result = SpellPackBuilder::validate(validatePath);
        if (!result.ok)
            return emitResult(failure(QStringLiteral("validate"), result.error,
                                      result.diagnostic), 1);
        return emitResult(QJsonObject{
            {QStringLiteral("operation"), QStringLiteral("validate")},
            {QStringLiteral("status"), QStringLiteral("ok")},
            {QStringLiteral("schema_version"), result.schemaVersion},
            {QStringLiteral("generation"), QString::number(result.generation)},
            {QStringLiteral("spell_count"), result.spellCount},
            {QStringLiteral("recipe_count"), result.recipeCount},
            {QStringLiteral("source_sha256"), QString::fromLatin1(result.sourceSha256)},
            {QStringLiteral("pack_sha256"), QString::fromLatin1(result.packSha256)}
        }, 0);
    }
    if (sourcePath.isEmpty() || outputPath.isEmpty()) {
        return emitResult(failure(QStringLiteral("build"), SpellPackError::InvalidSource,
                                  QStringLiteral("build requires --source and --output")), 2);
    }
    if (QFileInfo(sourcePath).absoluteFilePath() ==
            QFileInfo(outputPath).absoluteFilePath()) {
        return emitResult(failure(QStringLiteral("build"), SpellPackError::InvalidSource,
                                  QStringLiteral("source and output paths must differ")), 2);
    }
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 4 * 1024 * 1024) {
        return emitResult(failure(QStringLiteral("build"), SpellPackError::InvalidSource,
                                  QStringLiteral("source YAML is unavailable or exceeds 4 MiB")), 1);
    }
    QByteArray recipesYaml;
    const QString recipesPath = parser.value(recipesOption);
    if (!recipesPath.isEmpty()) {
        QFile recipes(recipesPath);
        if (!recipes.open(QIODevice::ReadOnly) ||
                recipes.size() > 8 * 1024 * 1024) {
            return emitResult(failure(QStringLiteral("build"), SpellPackError::InvalidSource,
                                      QStringLiteral("recipes YAML is unavailable or exceeds 8 MiB")), 1);
        }
        recipesYaml = recipes.readAll();
    }
    const SpellPackBuildResult result = SpellPackBuilder::build(
            source.readAll(), sourcePath, recipesYaml, recipesPath, outputPath);
    if (!result.ok)
        return emitResult(failure(QStringLiteral("build"), result.error, result.diagnostic), 1);
    return emitResult(QJsonObject{
        {QStringLiteral("operation"), QStringLiteral("build")},
        {QStringLiteral("status"), QStringLiteral("ok")},
        {QStringLiteral("schema_version"), SpellPackBuilder::SchemaVersion},
        {QStringLiteral("generation"), QString::number(result.generation)},
        {QStringLiteral("spell_count"), result.spellCount},
        {QStringLiteral("recipe_count"), result.recipeCount},
        {QStringLiteral("source_sha256"), QString::fromLatin1(result.sourceSha256)},
        {QStringLiteral("pack_sha256"), QString::fromLatin1(result.packSha256)}
    }, 0);
}
