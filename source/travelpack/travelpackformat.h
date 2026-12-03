#ifndef GRAYENGINE_TRAVELPACKFORMAT_H
#define GRAYENGINE_TRAVELPACKFORMAT_H

namespace GrayEngine {
namespace TravelPackFormat {

// v2 (2026-08-13): room_titles (extra title variants) and
// room_descriptions tables for destination text search; map-page
// metadata tags (meta:*) retained in room_tags as script-readable room data.
// v3 (2026-08-13): edges.conditions column — per-edge traveler
// requirements as a JSON array of {"kind":"equals"|"at_least",
// "key":...,"value":...}; empty string = unconditional
// (travel-conditions-model.md).
// v4 (2026-09-14): room_map_positions table — which community map picture
// each room is drawn on and its pixel box on it, for the map window. Every
// v3 table is unchanged; this is purely additive.
static const int SchemaVersion = 4;
static const int ApplicationId = 0x47525450; // "GRTP"

} // namespace TravelPackFormat
} // namespace GrayEngine

#endif // GRAYENGINE_TRAVELPACKFORMAT_H
