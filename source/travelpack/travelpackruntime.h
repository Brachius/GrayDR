#ifndef GRAYENGINE_TRAVELPACKRUNTIME_H
#define GRAYENGINE_TRAVELPACKRUNTIME_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

#include "travelgraph.h"
#include "travelpackbuilder.h"

namespace GrayEngine {

struct TravelPackLoadResult {
    bool ok = false;
    TravelPackError error = TravelPackError::CorruptPack;
    QString diagnostic;
    qint64 loadMs = 0;
    int roomCount = 0;
    int edgeCount = 0;
};

// One room's place on a community-drawn map picture (pack schema v4).
// Deliberately NOT part of the in-memory graph: the map window is opened
// rarely, so the ~14k positions are queried from the pack on demand and
// cost zero resident bytes until someone actually asks for them.
struct TravelMapPosition {
    qint64 roomId = 0;
    QString image;   // picture file name, e.g. "zoluren-1-crossing-...png"
    qint64 x1 = 0;
    qint64 y1 = 0;
    qint64 x2 = 0;
    qint64 y2 = 0;
    QString title;
};

// One immutable in-process travel graph loaded from a validated pack
// (ENGINE_TRAVEL.md slice 3). Intended ownership is one instance per
// EngineHost process, shared read-only by every character; consumers hold
// only a const reference plus their own bounded route state. The loader is
// strictly fail-closed: the pack is immutably validated first, and any
// row the typed graph contract rejects (unknown action kind or provenance,
// malformed payload, bound violation) aborts the load with a diagnostic
// instead of skipping content. Legacy-data normalization happens once in
// the offline converter, never here.
class TravelPackRuntime {
public:
    TravelPackLoadResult load(const QString &packPath);

    bool isLoaded() const { return loaded_; }
    const TravelGraph &graph() const { return graph_; }
    quint64 packGeneration() const { return packGeneration_; }
    QByteArray sourceSha256() const { return sourceSha256_; }
    QByteArray packSha256() const { return packSha256_; }

    // Where this room sits on a community map picture. False when the room
    // is on no picture at all (about a quarter of them, a gap in the
    // community artwork rather than in the pack).
    bool mapPosition(qint64 roomId, TravelMapPosition *out) const;
    // Every room drawn on one picture, for painting a whole map at once.
    QList<TravelMapPosition> roomsOnMapImage(const QString &image) const;
    // The event room (h12...) with this title + description, for a room
    // the game sent with no number; -1 when none or more than one match.
    qint64 unnumberedRoomKey(const QString &title, const QString &description) const;

private:
    TravelGraph graph_;
    // Event rooms only (a few hundred), identity -> key; -1 = ambiguous.
    QHash<QString, qint64> eventRooms_;
    bool loaded_ = false;
    quint64 packGeneration_ = 0;
    QByteArray sourceSha256_;
    QByteArray packSha256_;
    QString packPath_;
};

} // namespace GrayEngine

#endif // GRAYENGINE_TRAVELPACKRUNTIME_H
