#ifndef GRAYDR_ENGINE_TRAVELACTION_H
#define GRAYDR_ENGINE_TRAVELACTION_H

#include <QList>
#include <QString>
#include <QtGlobal>

namespace GrayEngine {

// Typed travel action descriptor (ENGINE_TRAVEL.md slice 2). The real-map
// pack converter classifies legacy wayto strings offline into one of these
// kinds; the engine never interprets map-provided text as executable code.
// Exact bounds remain provisional, matching the rest of the travel contract.
enum class TravelActionKind {
    Unspecified, // default/uninitialized; always rejected by TravelGraph
    Direction,
    Go,
    Climb,
    Wait,
    Say,
    Interact,
    Compound,
    Procedure,   // multi-step crossing performed from data
                 // (data/travel-crossings.yaml); text names the procedure
    Unsupported // classified but not executable; text carries an opaque
                // diagnostic tag only, never the raw legacy source
};

enum class TravelDirection {
    North, South, East, West,
    Northeast, Northwest, Southeast, Southwest,
    Up, Down, Out,
    Aft, Forward, Port, Starboard
};

struct TravelAction {
    static int maximumTextUtf8Bytes() { return 1024; }
    static int maximumCompoundSteps() { return 96; }
    static qint64 maximumWaitMs() { return 3600000; }

    TravelActionKind kind = TravelActionKind::Unspecified;
    TravelDirection direction = TravelDirection::North; // meaningful iff kind == Direction
    QString text; // bounded object/message/diagnostic-tag text
    qint64 waitMs = 0; // meaningful iff kind == Wait
    QList<TravelAction> steps; // meaningful iff kind == Compound; never nested
};

enum class TravelCostProvenance {
    Unknown,
    Estimated,
    Measured
};

struct TravelEdgeCost {
    qint64 ms = 0;
    TravelCostProvenance provenance = TravelCostProvenance::Unknown;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_TRAVELACTION_H
