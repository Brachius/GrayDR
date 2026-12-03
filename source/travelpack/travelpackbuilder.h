#ifndef GRAYENGINE_TRAVELPACKBUILDER_H
#define GRAYENGINE_TRAVELPACKBUILDER_H

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include "travelpackformat.h"

namespace GrayEngine {

enum class TravelPackError {
    None,
    InvalidSource,
    SchemaDrift,
    DuplicateRecord,
    StorageFailure,
    IncompatiblePack,
    CorruptPack
};

struct TravelPackBuildResult {
    bool ok = false;
    TravelPackError error = TravelPackError::InvalidSource;
    QString diagnostic;
    QByteArray sourceSha256;
    QByteArray packSha256;
    int roomCount = 0;
    int edgeCount = 0;
    int syntheticKeyCount = 0;
    int excludedEdgeCount = 0;
    int unsupportedActionCount = 0;
    int droppedTagCount = 0;
    int metadataTagCount = 0;
    int extraTitleCount = 0;
    int droppedTitleVariantCount = 0;
    int descriptionCount = 0;
    int droppedDescriptionCount = 0;
    int overrideEdgeCount = 0;
    // Machine-generated ("optional": true) entries skipped because they
    // matched no edge or failed to classify — informational, never fatal.
    int skippedOptionalOverrideCount = 0;
    // Learned-map supplement: rooms and edges recorded from live play
    // and merged at the lowest priority.
    int supplementRoomCount = 0;
    int supplementEdgeCount = 0;
    // Rooms given extra tags by the overrides' "rooms" list (a dark room
    // marked in the Data Editor, 2026-10-10).
    int roomTagOverrideCount = 0;
    // Rooms carrying a community map picture and pixel box (schema v4).
    int mapPositionCount = 0;
    // Rooms keyed by an event-room name (data/event-rooms.json).
    int eventRoomCount = 0;
    // Wordings data/event-rooms.json lists for a named room that the map
    // source lacks (the game's night text, Brachius 2026-11-15), added to it.
    int eventDescriptionCount = 0;
    quint64 generation = 0;
};

struct TravelPackValidationResult {
    bool ok = false;
    TravelPackError error = TravelPackError::CorruptPack;
    QString diagnostic;
    int schemaVersion = 0;
    QByteArray sourceSha256;
    QByteArray packSha256;
    int roomCount = 0;
    int edgeCount = 0;
    quint64 generation = 0;
};

// Development/package tooling boundary (ENGINE_TRAVEL.md slice 2). This
// converts a legacy DragonRealms map-*.json source into an immutable,
// deterministic, versioned SQLite pack, run offline and one time. The
// GrayDR runtime never opens the source JSON and never executes any
// map-provided text; unsupported legacy action forms are classified into a
// bounded, unexecuted quarantine tag instead of being interpreted.
class TravelPackBuilder {
public:
    static const int SchemaVersion = TravelPackFormat::SchemaVersion;

    // overridesJson (optional) is the native per-route crossing data:
    // {"edges":[{"from":<uid>,"to":<uid>,"action":"go gate","cost_ms":400}]}
    // Each entry replaces the action of an EXISTING edge (fail-closed if
    // the edge is missing or the action does not classify as executable).
    // This is how quarantined lich-script crossings come back natively,
    // one live-verified route at a time.
    static TravelPackBuildResult build(const QByteArray &jsonSource,
                                       const QString &sourceName,
                                       const QString &destinationPath,
                                       const QByteArray &overridesJson =
                                           QByteArray());
    static TravelPackValidationResult validate(const QString &packPath);
};

} // namespace GrayEngine

#endif // GRAYENGINE_TRAVELPACKBUILDER_H
