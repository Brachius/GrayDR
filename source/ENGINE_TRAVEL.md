# Engine Lab travel foundation

This document records the evidence and provisional architecture for native
travel. It is not an API freeze and it does not claim that a character has
been moved by the Engine Lab.

## Corpus evidence

The focused syntax-tree census scans 276 native/custom Ruby files and separates
real travel behavior from unrelated methods that merely share the `DRCT` or
`Map` receiver.

- Travel execution appears 397 times in 118 files. `DRCT.walk_to` accounts for
  396 calls in 117 files.
- Of those calls, 394 pass one argument and two pass a second literal `false`
  restart flag.
- Destinations are dynamic in 322 calls, integer literals in 73, and a string
  literal in one. Dynamic destinations are the normal case, not an edge case.
- Literal room IDs reach 51,158; the one literal tag is six UTF-8 bytes.
- Lower-level route planning appears only 14 times in five files, destination
  resolution 11 times in seven, current-location reads 10 times in six, graph
  reads 18 times in eight, and route estimation three times in one.
- The old broad map/travel family included 123 unrelated calls such as item
  purchase, disposal, and lockpick refill. The focused census reports these as
  excluded overlap rather than using them to inflate travel priority.

The direct Lich helper accepts a room ID or tag, coerces the result to an
integer, launches `go2`, installs two process-style flags, polls script state,
and may restart the entire operation up to three times. That behavior is
migration evidence, not the preferred native contract.

## Current map measurements

`dev/map_corpus.rb` is the permanent value-free analyzer. Its standalone
harness runs before the real audit. It accepts the observed room-zero sentinel,
numeric UID arrays, and four null path placeholders while rejecting unknown
fields, malformed root/room/edge shapes, duplicates, oversized input, and
schema drift.

The latest source is `map-1786378587.json`, SHA-256
`749735691565f75de1f0a1f3f6aabc8c709dd85eea287b62605221cf2054163d`:

- 14,140,603 source bytes; 18,523 rooms with IDs 0 through 52,015;
- 41,874 movement edges and 42,517 timing entries;
- maximum out-degree 19;
- 10 edges whose destination room is absent, five nonnumeric destination
  keys, 15 movement entries without timing, and 658 timing entries without a
  movement entry;
- 41,817 string and 57 null movement values; maximum serialized movement value
  946 bytes;
- 42,417 numeric, 98 string, and two null timing values; maximum serialized
  timing value 127 bytes;
- maximum per-room title/description/path/tag/UID counts of 2/8/254/87/2;
  maximum individual serialized sizes of 67/979/94/121/7 bytes.

These graph inconsistencies are measured source facts, not silently accepted
runtime routes. A future pack builder must classify or omit unusable edges with
deterministic diagnostics and preserve the source digest.

## Direct port versus native design

A direct compatibility port would expose something equivalent to
`walk_to(destination, restart_on_fail=true) -> boolean`, accept room IDs and
tags in one loosely typed argument, own stand/retreat/closed-door recovery, and
retry the whole trip up to three times. This is useful as an optional migration
facade, but it hides why movement failed and embeds gameplay policy in the
engine.

The preferred native direction is a typed destination plus a structured travel
result. Room ID and tag resolution remain explicit; unknown location,
unresolved/ambiguous destination, no route, invalid edge, command failure,
timeout, interruption, disconnect, and arrival are distinct outcomes. One
travel attempt is the default. A workflow may choose whether to retry, repair
state, ask a coordinator, or log and continue. Per-step waits use the existing
dispatch-bound response transaction and typed room state rather than polling a
child script or creating travel-specific response buffers.

The candidate Lua shape is deliberately provisional:

```lua
local result = dr.travel.to({ room_id = destination })
if not result.ok then
  dr.log("travel stopped: " .. result.reason)
end
```

Tag resolution and route inspection may be separate functions rather than
overloaded coercions. Exact names, result fields, cancellation behavior, route
bounds, and compatibility-facade placement must be exercised by standalone Lua
fixtures and reviewed before freeze.

## Storage and execution boundary

The map is shared game data, not user-owned configuration. It does not belong
in `engine.yaml` and must never be materialized into every Lua state. The
development JSON is converted into one versioned, validated runtime artifact.
The final artifact format was not selected merely because spells use SQLite:
route planning needs dense adjacency access, so SQLite, a compact binary pack,
and a validated one-time process-shared projection had to be compared on
measured startup, retained memory, and route latency. That comparison is now
done (slice 3, `map-runtime-smoke`): SQLite remains the validated on-disk
artifact, and the runtime plans on a one-time process-shared in-memory
projection loaded from it (259 ms load, 21.8 MB shared, ~4x faster route
planning than direct SQLite adjacency queries with identical results). A
separate compact binary format earned no place in the measurements.

The intended ownership model is:

- one immutable graph per EngineHost process;
- one bounded/shared planner workspace or bounded pool, not one full
  `O(rooms)` scratch allocation retained per character;
- per character, only current typed room identity and an optional bounded
  active-route cursor/step list;
- no route history, watcher, worker, map copy, or Lua table of all rooms by
  default;
- bounded destination/result strings and bounded Lua result tables;
- graph generation changes invalidate routes deterministically.

Current retained-memory targets are architectural, not yet measured numbers.
Shared cost should be proportional to the 18,523 rooms, 41,874 usable edges,
and retained typed action data. Idle per-character travel cost should remain
constant. Active per-character cost should be proportional only to that
character's bounded route length. Nothing may grow with session length.

## Special edges and policy

The legacy map contains string movement/timing forms that may encode more than
a plain direction. Native code must not execute arbitrary Ruby or map-provided
source text. The pack-construction slice must first inventory those forms
without exposing values, then replace supported cases with audited typed action
descriptors. Unsupported dynamic behavior remains fail-closed or in an
explicit optional compatibility quarantine; it is not interpreted by C++.

Standing, retreat, doors, boats, skill checks, tolls, and similar recovery are
gameplay policy unless a fixture proves they are necessary protocol mechanics.
The route executor supplies typed failure evidence and safe primitives; Lua
workflow code decides how much recovery is appropriate.

## Harness-first implementation order

1. **Complete.** Qt Core-only synthetic graph contract/harness for typed
   rooms, edges, destination resolution, deterministic route ordering,
   unreachable nodes, malformed edges, bounds, cancellation, and graph
   generations. `engine/travelgraph.h`/`.cpp` and the standalone
   `engine-travel-graph` harness (19/19, updated by slice 2 below for the
   typed action/cost-provenance change) implement this; the dedicated
   `travel-graph-gate-20260812` full gate passed 73/73 builds and 587/587
   tests. It compiles without Qt Widgets or GUI sources and did not modify
   stable GrayDR, profiles, normal Lich scripts, the stable runtime package,
   or live sessions. See `ENGINE_STATUS.md`/`ENGINE_HANDOFF.md` for full
   evidence.
2. **Complete.** The deterministic real-map pack converter and a value-free
   action-form inventory. `dev/map_action_inventory.rb` classifies every
   `wayto`/`timeto` value by structural shape only (wired as
   `map-action-audit`); `engine/travelaction.h` adds a typed `TravelAction`
   descriptor (`Direction`/`Go`/`Climb`/`Wait`/`Say`/`Interact`/`Compound`/
   `Unsupported`) and `TravelEdgeCost` provenance
   (`Measured`/`Estimated`/`Unknown`) that `TravelGraph` now stores instead of
   a flat action string and cost; `travelpack/` (`EngineMapPackBuilder`) keys
   rooms on the first non-zero `uid` (`0` is an observed sentinel meaning "no
   real uid"), mints a deterministic synthetic key for rooms with none,
   classifies every edge into the typed taxonomy with unsupported forms
   quarantined behind a bounded opaque diagnostic tag, and writes an
   immutable, deterministic, versioned SQLite pack. Against the real corpus:
   18,523 rooms, 41,859 edges (41,874 minus 15 excluded nonnumeric/dangling
   destinations), 3,343 synthetic keys, 279 quarantined actions, identical
   pack hash across two independent builds. Schema drift and arbitrary
   executable source are rejected; the runtime does not yet read this pack.
   See `ENGINE_STATUS.md`/`ENGINE_HANDOFF.md` for full evidence.
3. **Complete.** One process-shared runtime graph plus measured route latency
   and retained memory at 1/6/64 character consumers.
   `travelpack/travelpackruntime.h`/`.cpp` (`TravelPackRuntime`) loads a
   validated pack once per process into an immutable typed `TravelGraph`,
   strictly fail-closed (immutable validation first; any row the typed
   contract rejects aborts the load). The `engine-travel-runtime` harness
   (6/6) proves round-trip fidelity for every action kind and provenance,
   tamper rejection, and — via 1/6/64-consumer child probes — the ownership
   model: idle per-character cost measured at zero bytes, one amortized
   planner workspace (~2.5 MB, constant across 1/6/64 consumers, never
   per-character), and per-character active cost bounded to the route
   cursor. Measured on the real corpus (`map-runtime-smoke`): 259 ms load,
   21.8 MB retained shared graph (~1.2 KB/room), ~11.2 ms mean / ~25 ms max
   route latency over 96 deterministic pairs (74 reachable). The storage
   comparison this document required is decided by measurement: the same 40
   deterministic routes planned through the in-memory projection and through
   direct SQLite adjacency queries agreed exactly, with the projection ~4x
   faster (11.2 ms vs 44.3 ms mean) and one-time load cost of 259 ms —
   SQLite stays the validated artifact format, and the runtime plans on the
   one-time process-shared in-memory projection. No compact binary third
   format is justified by the measurements. Evidence is retained as
   `travel-runtime-report.jsonl`.
4. **Complete.** The fixture-driven movement executor.
   `engine/travelexecutor.h`/`.cpp` (`TravelExecutor`) is a Qt Core-only
   deterministic pull-based state machine: the caller owns dispatch,
   room-state observation, and time, feeding them in as typed events; the
   executor owns no socket, parser, timer, or GUI object and sends nothing
   itself. One travel attempt is the whole contract — no retry and no
   stand/retreat/door recovery policy exists in it. Quarantined
   (`Unsupported`/`Unspecified`) actions are refused at `begin()` before any
   command is produced. Typed terminal outcomes are distinct: `Arrived`,
   `InvalidRoute`, `StartMismatch`, `UnsupportedEdge`, `CommandFailure`,
   `Timeout`, `WrongRoom`, `Interrupted`, `Disconnected`, `Cancelled`.
   Compound edges dispatch sub-commands in order; mid-step room observations
   are treated as ambiguous (legacy compound edges pass through unmodeled
   intermediate rooms) so off-route/`WrongRoom` and synthetic-arrival
   judgments wait until the step has fully dispatched. Wait actions elapse
   cumulatively against injected ticks and extend the step budget;
   synthetic-key destinations (no observable game identity) advance on a
   room change after full dispatch and are counted as unverified arrivals,
   never verified. The red-first `engine-travel-executor` harness (13/13)
   covers command formatting for every executable kind, multi-step verified
   arrival, all refusal/failure outcomes, terminal-state finality,
   explicit-rebegin (no hidden retry), and executing a route produced by the
   real planner.
5. Add provisional bounded Lua access and compare the direct compatibility port
   with the typed native shape before freezing either.
6. Only after offline/replay success, design an explicitly authorized live
   noncombat route matrix. Live movement requires a separate user-approved
   destination/safety plan and must not include combat.

Item 5 is in progress. The direct-port-versus-native comparison is resolved
by explicit user decision (2026-08-13): the typed native shape only. No
`walk_to`-style compatibility facade will be built now; one may be added
later as thin policy over the native primitives if migrating legacy scripts
ever demands it.

The first half of item 5 has landed: the provisional bounded `dr.travel`
Lua table (`engine/luatravelmodule.h`/`.cpp`, installed by `LuaEngine`
behind `setTravelGraph`). `dr.travel.resolve{room_id=|tag=}` returns typed
resolution results (resolved/reason/room_id, bounded ordered candidates
with the true total on ambiguity, generation). `dr.travel.route{from=,to=}`
returns typed route results (ok/reason/generation/total_cost_ms/step_count,
an `unsupported_steps` count so scripts can see route viability, and
bounded per-step detail — kind, direction/text/wait_ms/sub-step count,
cost, provenance — explicitly truncated past 256 steps with a
`steps_truncated` marker, never silently). No full map or room table is
ever materialized into a Lua state; the module retains one non-owning
pointer to the process-shared graph. The red-first `engine-travel-lua`
harness (6/6) covers typed reasons, ambiguity bounds, malformed-argument
rejection, cost/provenance/unsupported surfacing, and unavailable-without-
a-graph behavior. Names remain provisional until the pre-freeze review.

The movement call has now landed as well (still offline-only).
`engine/travelsession.h`/`.cpp` (`TravelSession`) is the session-side
conductor: it composes the shared graph, the deterministic executor, and
the existing dispatch-bound response transactions (one outstanding
room-bound transaction at a time, submitted with `completeOnRoom` and no
content patterns — failure evidence is room observation and timeout only,
so no game message text lives in engine code). The owning runtime feeds it
room identity (`onRoomNumber` from `SessionState::roomNumber` updates),
transaction settlement, elapsed ticks, and disconnects. Typed start
refusals (`Unavailable`/`Busy`/`UnknownLocation`/`Unresolved`/
`AmbiguousDestination`/`AlreadyThere`/`NoRoute`/`RouteNotExecutable`)
come before any command is sent; arrival-before-settlement ordering is
handled by releasing the stale step's transaction. The red-first
`engine-travel-session` harness (7/7) drives it through a scripted fake
command owner. `dr.travel.start{room_id=|tag=}` / `dr.travel.status()` /
`dr.travel.cancel()` expose it to Lua behind
`LuaEngine::setTravelSession`, deliberately asynchronous: one attempt per
start, typed progress polling, and blocking/retry policy left to the
script. The extended `engine-travel-lua` harness (7/7) proves the Lua
path end-to-end against the fake dispatcher.

The runtime wiring has landed as well, completing item 5.
`HeadlessConnection` owns one `TravelSession` per character, wired at
construction: command owner is its own `EngineSession`,
`responseTransactionFinished` feeds settlement, `roomUpdated` feeds
`onRoomNumber(state->roomNumber())`, socket disconnect feeds
`onDisconnected`, and a 250 ms tick timer runs only while an attempt is
active (idle characters pay nothing). `RuntimeCoordinator::setTravelGraph`
applies the one process-shared graph to existing and future characters,
and `EngineHost` loads the pack at startup from
`game-data/travel-map.sqlite3` beside the executable (or the
`GRAYDR_TRAVEL_PACK` override); a missing or rejected pack leaves
`dr.travel` typed-unavailable instead of failing the host. The
`engine-runtime` harness proves the whole chain offline per character:
resolve through the shared graph, typed refusal before a room identity is
known, then start/status/cancel through that character's own conductor.

Item 5 is complete. The next checkpoint is item 6 alone: an explicitly
authorized live noncombat route matrix, requiring a separate user-approved
destination/safety plan. It must not include combat, and no offline
command may trigger live movement.
