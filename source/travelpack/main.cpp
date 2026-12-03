#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "travelpackbuilder.h"

using namespace GrayEngine;

namespace {

QString errorName(TravelPackError error) {
    switch (error) {
    case TravelPackError::None: return QStringLiteral("none");
    case TravelPackError::InvalidSource: return QStringLiteral("invalid_source");
    case TravelPackError::SchemaDrift: return QStringLiteral("schema_drift");
    case TravelPackError::DuplicateRecord: return QStringLiteral("duplicate_record");
    case TravelPackError::StorageFailure: return QStringLiteral("storage_failure");
    case TravelPackError::IncompatiblePack: return QStringLiteral("incompatible_pack");
    case TravelPackError::CorruptPack: return QStringLiteral("corrupt_pack");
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
                    TravelPackError error,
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
    QCoreApplication::setApplicationName(QStringLiteral("EngineMapPackBuilder"));
    QCommandLineParser parser;
    parser.setApplicationDescription(
            QStringLiteral("Build or validate a deterministic Engine Lab travel map pack "
                           "(ENGINE_TRAVEL.md slice 2, offline/one-time)"));
    parser.addHelpOption();
    QCommandLineOption sourceOption(
            QStringList() << QStringLiteral("source"),
            QStringLiteral("Source map-*.json file"), QStringLiteral("path"));
    QCommandLineOption outputOption(
            QStringList() << QStringLiteral("output"),
            QStringLiteral("Destination SQLite travel pack"), QStringLiteral("path"));
    QCommandLineOption validateOption(
            QStringList() << QStringLiteral("validate"),
            QStringLiteral("Validate an existing immutable travel pack"),
            QStringLiteral("path"));
    QCommandLineOption overridesOption(
            QStringList() << QStringLiteral("overrides"),
            QStringLiteral("Native per-route edge override JSON "
                           "(live-verified crossing data)"),
            QStringLiteral("path"));
    parser.addOption(sourceOption);
    parser.addOption(outputOption);
    parser.addOption(validateOption);
    parser.addOption(overridesOption);
    parser.process(application);

    const QString validatePath = parser.value(validateOption);
    const QString sourcePath = parser.value(sourceOption);
    const QString outputPath = parser.value(outputOption);
    if (!validatePath.isEmpty()) {
        if (!sourcePath.isEmpty() || !outputPath.isEmpty()) {
            return emitResult(failure(QStringLiteral("validate"), TravelPackError::InvalidSource,
                                      QStringLiteral("--validate cannot be combined with --source or --output")), 2);
        }
        const TravelPackValidationResult result = TravelPackBuilder::validate(validatePath);
        if (!result.ok)
            return emitResult(failure(QStringLiteral("validate"), result.error,
                                      result.diagnostic), 1);
        return emitResult(QJsonObject{
            {QStringLiteral("operation"), QStringLiteral("validate")},
            {QStringLiteral("status"), QStringLiteral("ok")},
            {QStringLiteral("schema_version"), result.schemaVersion},
            {QStringLiteral("generation"), QString::number(result.generation)},
            {QStringLiteral("room_count"), result.roomCount},
            {QStringLiteral("edge_count"), result.edgeCount},
            {QStringLiteral("source_sha256"), QString::fromLatin1(result.sourceSha256)},
            {QStringLiteral("pack_sha256"), QString::fromLatin1(result.packSha256)}
        }, 0);
    }
    if (sourcePath.isEmpty() || outputPath.isEmpty()) {
        return emitResult(failure(QStringLiteral("build"), TravelPackError::InvalidSource,
                                  QStringLiteral("build requires --source and --output")), 2);
    }
    if (QFileInfo(sourcePath).absoluteFilePath() ==
            QFileInfo(outputPath).absoluteFilePath()) {
        return emitResult(failure(QStringLiteral("build"), TravelPackError::InvalidSource,
                                  QStringLiteral("source and output paths must differ")), 2);
    }
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly) || source.size() > 64 * 1024 * 1024) {
        return emitResult(failure(QStringLiteral("build"), TravelPackError::InvalidSource,
                                  QStringLiteral("source JSON is unavailable or exceeds 64 MiB")), 1);
    }
    QByteArray overridesJson;
    const QString overridesPath = parser.value(overridesOption);
    if (!overridesPath.isEmpty()) {
        QFile overrides(overridesPath);
        if (!overrides.open(QIODevice::ReadOnly) ||
                overrides.size() > 4 * 1024 * 1024) {
            return emitResult(failure(QStringLiteral("build"), TravelPackError::InvalidSource,
                                      QStringLiteral("edge override JSON is unavailable or exceeds 4 MiB")), 1);
        }
        overridesJson = overrides.readAll();
    }
    const TravelPackBuildResult result = TravelPackBuilder::build(
            source.readAll(), sourcePath, outputPath, overridesJson);
    if (!result.ok)
        return emitResult(failure(QStringLiteral("build"), result.error, result.diagnostic), 1);
    return emitResult(QJsonObject{
        {QStringLiteral("operation"), QStringLiteral("build")},
        {QStringLiteral("status"), QStringLiteral("ok")},
        {QStringLiteral("schema_version"), TravelPackBuilder::SchemaVersion},
        {QStringLiteral("generation"), QString::number(result.generation)},
        {QStringLiteral("room_count"), result.roomCount},
        {QStringLiteral("edge_count"), result.edgeCount},
        {QStringLiteral("synthetic_key_count"), result.syntheticKeyCount},
        {QStringLiteral("excluded_edge_count"), result.excludedEdgeCount},
        {QStringLiteral("unsupported_action_count"), result.unsupportedActionCount},
        {QStringLiteral("dropped_tag_count"), result.droppedTagCount},
        {QStringLiteral("metadata_tag_count"), result.metadataTagCount},
        {QStringLiteral("extra_title_count"), result.extraTitleCount},
        {QStringLiteral("dropped_title_variant_count"),
         result.droppedTitleVariantCount},
        {QStringLiteral("description_count"), result.descriptionCount},
        {QStringLiteral("dropped_description_count"),
         result.droppedDescriptionCount},
        {QStringLiteral("override_edge_count"), result.overrideEdgeCount},
        {QStringLiteral("map_position_count"), result.mapPositionCount},
        {QStringLiteral("event_room_count"), result.eventRoomCount},
        {QStringLiteral("event_description_count"), result.eventDescriptionCount},
        {QStringLiteral("skipped_optional_override_count"),
         result.skippedOptionalOverrideCount},
        {QStringLiteral("supplement_room_count"), result.supplementRoomCount},
        {QStringLiteral("room_tag_override_count"), result.roomTagOverrideCount},
        {QStringLiteral("supplement_edge_count"), result.supplementEdgeCount},
        {QStringLiteral("source_sha256"), QString::fromLatin1(result.sourceSha256)},
        {QStringLiteral("pack_sha256"), QString::fromLatin1(result.packSha256)}
    }, 0);
}
