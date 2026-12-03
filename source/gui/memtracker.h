#ifndef MEMTRACKER_H
#define MEMTRACKER_H

#include <QString>
#include <QStringList>

// In-process allocation attribution (memory-leak endgame, 2026-08-28).
//
// Hooks the C heap entry points (malloc/free/realloc/calloc) in the
// import tables of every loaded module, so allocations made by our code
// AND by the Qt DLLs are recorded with a short call stack. A ledger maps
// each live allocation to its call site; whatever is never freed
// accumulates under its site, and report() names the top sites as
// "module+offset" chains resolvable offline against the build.
//
// Off until install() is called (armed with the memory diagnostics
// report). External profilers (UMDH) could not handle this process's
// unique-stack volume; this tracker keys sites on a 6-frame hash and is
// cheap enough for normal play.
namespace MemTracker {

// Idempotent. Patches import tables of all currently loaded modules and
// starts recording. Call rescanModules() periodically to cover DLLs
// loaded later.
void install();
bool installed();
void rescanModules();

struct Totals {
    long long liveBytes = 0;
    long long liveCount = 0;
    long long siteCount = 0;
    long long untrackedFrees = 0;
};

// Top call sites by live (unfreed) bytes, formatted one per line:
//   live_kb=<n> count=<n> stack=<module+0xoff>;<module+0xoff>;...
QStringList reportTop(int maximumSites, Totals* totals = nullptr);

} // namespace MemTracker

#endif // MEMTRACKER_H
