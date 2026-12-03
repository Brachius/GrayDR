#ifndef SHAREDTRAVELPACK_H
#define SHAREDTRAVELPACK_H

namespace GrayEngine { class TravelPackRuntime; }

// One travel pack per process (game-data/travel-map.sqlite3 beside the
// executable), shared by every session and by the Configuration Studio's
// Save check (in-game and standalone alike). Absence is not an error:
// `available` says whether the graph loaded. Defined in session.cpp.
GrayEngine::TravelPackRuntime& sharedTravelPack(bool* available);

#endif // SHAREDTRAVELPACK_H
