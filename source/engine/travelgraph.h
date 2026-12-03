#ifndef GRAYDR_ENGINE_TRAVELGRAPH_H
#define GRAYDR_ENGINE_TRAVELGRAPH_H

#include <QChar>
#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

#include "travelaction.h"

namespace GrayEngine {

// Provisional synthetic travel graph contract (ENGINE_TRAVEL.md slices 1-2).
// Qt Core only. No movement execution, Lua exposure, or map loading; the
// real-map pack converter and runtime service are later slices, and exact
// names/bounds remain provisional until that review.

struct TravelRoom {
    qint64 roomId = -1;
    QString title;
    QStringList extraTitles;   // additional community title variants
    QStringList descriptions;  // stored description variants (search
                               // fallback; never authoritative game text)
    QStringList tags;
};

// One requirement a character must satisfy before an edge is usable.
// Keys and values are DATA (travel-conditions-model.md, group B/D):
// the engine only compares; game meaning lives in the pack and the
// character's configured traveler facts.
enum class TravelConditionKind {
    FactEquals,   // profile[key] equals value (case-insensitive)
    FactAtLeast   // profile[key] and value parse as integers, >= holds
};

struct TravelCondition {
    TravelConditionKind kind = TravelConditionKind::FactEquals;
    QString key;
    QString value;
};

struct TravelEdge {
    qint64 fromRoomId = -1;
    qint64 toRoomId = -1;
    TravelAction action;
    TravelEdgeCost cost;
    // Empty = usable by everyone. Non-empty = usable only when EVERY
    // condition is satisfied by the traveler facts supplied to the
    // planners (fail-closed: no facts means conditioned edges are
    // skipped, exactly like quarantined actions).
    QList<TravelCondition> conditions;
};

enum class TravelGraphReason {
    Accepted,
    InvalidRoom,
    DuplicateRoom,
    RoomCapacity,
    InvalidEdge,
    UnknownSourceRoom,
    UnknownDestinationRoom,
    DuplicateEdge,
    OutDegreeCapacity,
    EdgeCapacity
};

struct TravelMutationResult {
    bool accepted = false;
    TravelGraphReason reason = TravelGraphReason::InvalidRoom;
    qint64 generation = 0;
};

enum class TravelDestinationReason {
    Resolved,
    UnknownRoom,
    UnknownTag,
    AmbiguousTag,
    InvalidRequest
};

struct TravelDestinationResult {
    bool resolved = false;
    TravelDestinationReason reason = TravelDestinationReason::InvalidRequest;
    qint64 roomId = -1;
    QList<qint64> candidateRoomIds;
    int totalCandidateCount = 0;
    qint64 generation = 0;
};

enum class TravelRouteReason {
    RouteFound,
    AlreadyAtDestination,
    UnknownStartRoom,
    UnknownDestinationRoom,
    Unreachable,
    RouteTooLong,
    Cancelled,
    InvalidRequest
};

struct TravelRouteStep {
    qint64 fromRoomId = -1;
    qint64 toRoomId = -1;
    TravelAction action;
    TravelEdgeCost cost;
};

struct TravelRouteResult {
    bool ok = false;
    TravelRouteReason reason = TravelRouteReason::InvalidRequest;
    qint64 generation = 0;
    qint64 totalCostMs = 0;
    QList<TravelRouteStep> steps;
};

enum class TravelSearchReason {
    Matched,
    NoMatches,
    UnknownStartRoom,
    Cancelled,
    InvalidRequest
};

enum class TravelSearchMatchKind {
    Tag,
    Title,
    Description
};

struct TravelSearchCandidate {
    qint64 roomId = -1;
    QString title;
    TravelSearchMatchKind matchKind = TravelSearchMatchKind::Title;
    QString matchedTag;      // set only for tag matches
    bool reachable = false;
    qint64 totalCostMs = -1; // -1 when unreachable
    int stepCount = -1;      // -1 when unreachable
};

struct TravelSearchResult {
    bool ok = false;
    TravelSearchReason reason = TravelSearchReason::InvalidRequest;
    qint64 generation = 0;
    int totalMatchCount = 0; // matches before the result limit was applied
    QList<TravelSearchCandidate> candidates;
};

class TravelGraph {
public:
    static int maximumRoomCount() { return 65536; }
    static int maximumEdgeCount() { return 131072; }
    static int maximumEdgesPerRoom() { return 64; }
    static int maximumTagsPerRoom() { return 128; }
    static int maximumTagUtf8Bytes() { return 256; }
    static int maximumTitleUtf8Bytes() { return 256; }
    static qint64 maximumEdgeCostMs() { return 3600000; }
    static int maximumRouteSteps() { return 4096; }
    static int maximumDestinationCandidates() { return 32; }
    static int maximumSearchResults() { return 32; }
    static int maximumSearchTextUtf8Bytes() { return 256; }
    static int maximumTitleVariantsPerRoom() { return 8; }
    static int maximumDescriptionsPerRoom() { return 16; }
    static int maximumDescriptionUtf8Bytes() { return 2048; }

    TravelMutationResult addRoom(const TravelRoom& room);
    TravelMutationResult addEdge(const TravelEdge& edge);

    qint64 generation() const { return generation_; }
    int roomCount() const { return rooms_.size(); }
    int edgeCount() const { return edgeCount_; }
    bool containsRoom(qint64 roomId) const;
    TravelRoom room(qint64 roomId) const;
    QList<qint64> roomIds() const { return rooms_.keys(); } // ascending
    QList<TravelEdge> edgesFrom(qint64 roomId) const;

    TravelDestinationResult resolveRoom(qint64 roomId) const;
    TravelDestinationResult resolveTag(const QString& tag) const;

    // Deterministic lowest-cost route. Equal-cost ties prefer the smaller
    // room ID, independent of edge insertion order. The optional cancellation
    // predicate is consulted once per node expansion.
    // travelerFacts: the character's configured facts (key -> value);
    // nullptr or empty skips every conditioned edge (fail-closed).
    // excludedEdges: session-local (from,to) pairs to route around —
    // crossings that just refused this character (typed version of
    // go2's edge poisoning).
    TravelRouteResult planRoute(
        qint64 fromRoomId, qint64 toRoomId,
        const std::function<bool()>& shouldCancel = {},
        const QHash<QString, QString>* travelerFacts = nullptr,
        const QSet<QPair<qint64, qint64>>* excludedEdges = nullptr) const;

    static bool conditionsSatisfied(
        const QList<TravelCondition>& conditions,
        const QHash<QString, QString>* travelerFacts);
    static int maximumConditionsPerEdge() { return 4; }
    static int maximumConditionTextUtf8Bytes() { return 64; }

    // Distance-ranked destination search over tags, titles, and stored
    // description variants. Exact case-insensitive tag matches,
    // case-insensitive title-substring matches (all title variants), and
    // case-insensitive description-substring matches are priced by ONE
    // full lowest-cost sweep from the start room, then ordered:
    // reachable before unreachable, tag before title before description
    // (descriptions are the lower-confidence fallback per
    // destination-search-evidence.md), cheaper before dearer, smaller
    // room ID on ties. The candidate list is truncated to `limit`
    // (1..maximumSearchResults); totalMatchCount reports the untruncated
    // count so a capped result is never mistaken for a complete one.
    TravelSearchResult searchDestinations(
        const QString& text, qint64 fromRoomId, int limit,
        const std::function<bool()>& shouldCancel = {},
        const QHash<QString, QString>* travelerFacts = nullptr,
        const QSet<QPair<qint64, qint64>>* excludedEdges = nullptr) const;

private:
    TravelMutationResult accept();
    TravelMutationResult reject(TravelGraphReason reason) const;

    QMap<qint64, TravelRoom> rooms_;
    QMap<qint64, QMap<qint64, TravelEdge>> edgesByRoom_;
    QMap<QString, QList<qint64>> roomsByTag_;
    int edgeCount_ = 0;
    qint64 generation_ = 0;
};

// Event rooms the game sends with no number (data/event-rooms.json, Brachius
// 2026-11-01): a letter per event plus a running number, "h12" = Hollow
// Eve. The key comes from the name alone (synthetic range bit 52, bit 51
// marks an event room), so a name always means the same room key.
qint64 eventRoomKey(QChar letter, int number);
// "h12" for an event-room key; false for every other key.
bool eventRoomName(qint64 key, QString *name);
// "h12" (case-free) back to its key; false when the text is not a name.
bool eventRoomKeyFromName(const QString &name, qint64 *key);
// A room key as people see it: "h12" for an event room, else the number.
QString roomLabel(qint64 key);
// Title + description in the one form both the map builder and the live
// room compare: title brackets and a trailing "(**)" dropped, spaces folded,
// only the description's first sentence.
QString eventRoomIdentity(const QString &title, const QString &description);

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRAVELGRAPH_H
