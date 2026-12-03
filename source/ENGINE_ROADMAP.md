# GrayDR Engine Lab evolutionary roadmap

This roadmap records the architectural course correction agreed on before
frontend integration grows deeper. It is intentionally evolutionary: preserve
the working engine and strengthen its foundations instead of starting over.

## Current pickup state and honest remaining work (2026-08-13)

Travel implementation slices 1 through 4 are complete: the Qt Core-only
synthetic `TravelGraph` contract, the deterministic real-map pack
converter/value-free action inventory, the process-shared runtime graph
with measured 1/6/64-consumer memory/latency and the settled storage-format
decision (SQLite artifact, one-time in-memory projection), and the
fixture-driven `TravelExecutor` movement state machine with distinct typed
outcomes and no embedded retry/recovery policy. The full offline suite now
passes 617/617 tests across 72 test targets. No Lua exposure, EngineHost
wiring, or live movement exists yet; see `ENGINE_HANDOFF.md`'s travel
checkpoints for full evidence. The latest full
build/package evidence remains side-by-side 0.1.84 (72 builds, 569 Qt tests;
the travel slices are source-only validation, not a new package), while the
stable live/runtime remains 0.1.54. There is no half-written feature or
current mid-edit file.

The engine has strong foundations but is not yet ready to replace Lich for the
user's complete master-train, hunting-buddy/combat-trainer, crafting, travel,
and account-management workload. The main remaining work is:

1. **Travel runtime:** implement the six harness-first slices in
   `ENGINE_TRAVEL.md`. Slices 1-5 are complete: Core synthetic graph;
   real-map pack converter/action inventory; shared measured runtime graph
   with the storage-format decision; fixture-driven movement executor; and
   the full bounded `dr.travel` surface
   (resolve/route/start/status/cancel, typed native shape only per
   explicit user decision) wired per character with EngineHost pack
   loading. Only slice 6 remains: authorized live noncombat validation
   behind a separately user-approved destination/safety plan. Packaging
   the travel pack into validated releases is a prerequisite for that
   gate. Per the user, travel is the project's highest-priority subsystem
   and deserves disproportionate robustness investment.
2. **Configuration Studio and user schema breadth:** the GUI-first YAML
   load/edit/save/reload vertical slice works, but the schema currently covers
   only a minimal proof. Add real global/character/workflow settings as complete
   GUI-visible vertical slices, preserve safe handwritten-YAML errors, and keep
   auto-detection/inventory-assisted selectors as planned UI work. Storage
   without the corresponding usable Studio page is not a shipped milestone.
3. **Typed state and item identity:** room, vitals/statuses, display-shaped
   inventory/container state, and base skills exist. Stable item identity,
   noun/adjective, quantity, parent/worn/held completeness, richer container
   semantics, and other captured domain fields still require fixture-led
   parser/state work. Do not infer those facts from display text.
4. **Native API breadth:** the current base skill catalog does not yet include
   modified rank, skillsets/aliases, gained tracking, or typed skill waits.
   Shared spell records are queryable, but broader magic/action APIs and many
   corpus families (objects, hooks, settings/store breadth, specialized DRC
   outcomes, and remaining waits) are unfinished. Continue census-driven
   direct-port versus cohesive-native reviews before freezing each family.
5. **Frontend product integration:** the engine core remains correctly
   frontend-neutral, but the Engine Sessions dock is a developer interface and
   not an acceptable final gameplay layout. The eventual GrayDR product needs
   first-class full-size per-character views and a complete Configuration
   Studio while preserving one EngineSession path and no GUI-owned engine
   state. This must not be deferred indefinitely behind storage/backend work.
6. **Release and live evidence:** most recent capabilities remain in isolated
   validation packages rather than the stable runtime. Each provisional API
   needs its relevant offline/package gate and explicitly authorized safe live
   evidence before freeze or promotion. Travel live tests require an agreed
   destination/safety plan; combat still requires prior user coordination.
7. **Script/workflow realization:** writing or redesigning production scripts
   is outside the engine-completion count, but it is the real usability proof.
   Before locking APIs, compare direct ports with coherent native workflows and
   preserve the option for one script to own work Lich split among several.
   Coordinator-authority flags/messages/one timeout remain legitimate; leases
   are optional where their complexity is not useful.

Lower-priority bounded backlog remains: unknown/new paired top-level XML tag
stream-boundary fixtures, the unobserved numeric legacy skill component form,
selective Qt portability work only when justified, and broader real-session
scale beyond the already proven four live/64 offline identities. These are not
current blockers for the three immediate travel checkpoints.

No new feature work should begin from the chronological history alone. Start
with the exact next-task block in `ENGINE_HANDOFF.md`, keep the harness red
first, and commit each slice independently.

## Governing decision

- Do not rewrite the Engine Lab or remove Qt Core merely to pursue a cleaner
  theoretical architecture.
- Keep Qt Gui and Qt Widgets outside the engine boundary. The permanent
  `engine-boundary` build must continue proving that the core builds without
  GUI libraries or GUI sources.
- Qt Core remains acceptable for the headless event loop, sockets, timers,
  value types, and integration already in place.
- Consider extracting selected domain records or algorithms to plain C++ only
  when portability, testing, profiling, or another concrete requirement makes
  the benefit exceed the migration cost. Rust is not planned.
- Prefer an event-loop/actor-style session model over making raw threads the
  public architecture.

## Standing native API gates

`ENGINE_NATIVE_API_PRINCIPLES.md` is mandatory for every new API family and
compatibility slice. Lich usage is evidence of required outcomes, not authority
over the native architecture. Each proposal must compare direct migration with
the best cohesive native design, show how one script can compose behavior that
Lich split across top-level scripts, and flag any shape conflict to the user
before public API freeze.

Efficiency is a design acceptance criterion. Every family must identify shared
primitives, retained ownership, count/byte/time limits, teardown, CPU
complexity, and expected memory cost per character. Material state and hot
paths require representative measurements, including long-session or churn
evidence where cost could grow. Prefer one bounded journal, registry, queue,
cache, or projection over a new per-feature mechanism.

## Preserve these foundations

- Lua states and coroutines as the scripting runtime.
- GrayDR's proven DragonRealms stream repair and parser behavior as the
  starting reference; improve it from captured evidence rather than rewriting
  it blindly.
- Persistent headless `EngineHost` plus localhost control.
- `EngineSession` as the frontend-neutral in-process boundary.
- The fixture manifest, replay assertions, memory/load measurements, capture
  tooling, package checks, and repeatable DevLab automation.
- Scoped Git checkpoints for source and tooling. Generated build trees and
  package drops remain outside source control.
- A clean native `dr.*` Lua API based on typed state and engine primitives.

## Immediate architecture priorities

### 1. One authoritative per-character event sequence

Make a single monotonically ordered sequence the authority for what each
character received, sent, parsed, and changed. Build it in two related layers:

1. A transport ledger records connection epochs, exact inbound and outbound
   bytes, timestamps, command identifiers, and actual dispatch order.
2. A domain journal records normalized text, prompts, parsed domain events,
   state changes, script outcomes, and other safe-to-consume engine events.

The live domain history may be bounded. Durable raw capture must remain
explicitly guarded and must never store authentication or session secrets
unredacted. State snapshots are projections of sequenced events, not a second
competing source of truth. Durable logs may later use periodic checkpoints so
recovery does not require replaying an entire session.

This work should consolidate the current response journal and the control
server's separate response-history/waiter behavior. A command-response wait
must bind atomically to the command's real dispatch sequence; it must not
register against a loosely timed text buffer.

Acceptance evidence:

- Fixture tests prove stable sequence ordering across fragmented input,
  prompts, outbound commands, reconnect epochs, and parsed state changes.
- Replay reproduces the same domain events and final state deterministically.
- Concurrent waits cannot steal or misattribute another command's response.
- Capture sanitization is covered by fixtures before real captures are
  promoted into the corpus.

### 2. One command-intent path

Route every command source through `EngineSession` and one per-character
dispatcher/sink:

`GUI / Lua / EngineCtl / coordinator -> CommandIntent -> EngineSession -> dispatcher -> TcpClient`

This routing boundary is now true. The ordinary GrayDR command line, macros,
legacy GrayDR scripts, Lua, EngineCtl, and coordinator all submit through
`EngineSession`; full dispatch provenance reaches the headless or GUI transport
adapter. A permanent source-boundary test rejects direct CommandLine-to-
`TcpClient` writes.

`CommandIntent` must preserve source-specific policy instead of flattening all
commands into one behavior. It should carry at least:

- source and owner/script identity;
- command class and priority;
- roundtime/prompt policy;
- transaction/response requirements; and
- cancellation or lease context when applicable.

Manual GUI typeahead and semicolon behavior may remain different from script
policy while sharing the same dispatch path and ordered ledger.

The current `CommandIntent` carries source, owner, roundtime and connection
policy, explicit empty-input permission, class, priority, immediate/prompt/
response completion, cancellation context, and lease token. Manual GUI input
can bypass roundtime and send blank lines without allowing a blocked scripted
head item to be reordered. Scripted classified work is lease-validated both at
submission and immediately before dispatch.

Acceptance evidence:

- GUI, Lua, EngineCtl, and coordinator fixture calls reach the same dispatcher.
- The core-only boundary still compiles without Qt Gui/Widgets or GUI sources.
- Existing matcher, replay, state, and DevLab behavior remains unchanged.

### 3. Versioned typed domain state

Define versioned typed records and immutable snapshots/events for `Room`,
`Item`, `Vital`, and `Status`. Records must tolerate unknown or absent fields
while carrying source sequence, provenance, and completeness where useful.

Inventory should evolve from display-shaped snapshots toward a typed tree with
stable observed identity, noun/name, quantity, parent container, worn/held
state, and known contents. Lua and JSON adapters should project the same engine
records so parser coverage can expand without repeatedly redesigning their
public APIs.

Acceptance evidence:

- Captured/replay fixtures assert typed records, provenance, and schema
  versioning.
- Lua and JSON return equivalent projections from the same snapshot.
- Unknown or partially observed data is represented explicitly, not guessed.

Current checkpoint: schema-v1 records now live in `SessionState`, and one
`DomainStateProjection` supplies Lua, EngineCtl, and DevLab JSON. The existing
parser's display-shaped item lines populate `display_name`. The recorded exact
worn-items heading now establishes `worn=true`; typed collections omit blank
and context lines while legacy text remains unchanged. Stable ID, noun,
quantity, parent, and held fields stay unknown until captured protocol evidence
justifies them. The recorded combat fixture now establishes finite numeric
health/stamina values and exact lowercase `y`/`n` active-status semantics;
other values remain unknown. Room, inventory, container, vital, and status
observations share the EngineSession sequence. The standalone domain-state
harness and array-aware replay manifest enforce this boundary. See
`ENGINE_TYPED_ITEM_EVIDENCE.md` and `ENGINE_TYPED_SCALAR_EVIDENCE.md`.

### 4. Script supervision and resource leases

Build orchestration mechanisms before broad Lich feature parity:

- script identity, lifecycle, cancellation, and priority;
- one ordered command lane per character;
- leases/capabilities for movement, combat, hands, inventory, and spell prep;
- structured handoffs and acknowledgements;
- cross-character messaging without cloning LNet;
- timeout and dead-owner recovery; and
- diagnostics explaining who owns or blocks a resource.

Prefer leases with ownership and expiry/recovery semantics over global busy
flags that can become stale. The C++ engine owns lifecycle, fairness,
cancellation, command ordering, and coordination mechanisms. Gameplay policy
such as training choices remains in Lua; do not transplant `master-train`
strategy into C++.

Acceptance evidence:

- Deterministic fake-character tests cover ordering, isolation, cancellation,
  contention, timeout recovery, and handoff acknowledgement.
- A stopped or failed script cannot retain a lease or dispatch later commands.
- Independent characters progress concurrently without sharing state.

Current local checkpoint: `EngineSession` owns a `ScriptSupervisor`, one
ordered completion lane, and a per-character `ResourceLeaseManager`. Lua runs
receive monotonic session-local identities, successful completion preserves
accepted general sends, failure/stop cancels owned work, all terminal states
release leases, and completed lifecycle history is count-bounded. Lua exposes
classified command options plus acquire/renew/release for the five local
command resources. Schema-v1 supervision state is available through the same
frontend-neutral adapter as other engine state.

The next coordinator work must not globalize those command resources. Movement,
combat, hands, inventory, and spell preparation belong to one character.
Cross-character coordination instead gets a separate named workflow registry
owned by `RuntimeCoordinator`, globally unambiguous owner IDs, expiring leases,
fencing tokens, structured blocker diagnostics, event-driven waits, and
acknowledged handoffs. Build these as independent harness-first slices:

1. coordinator registry contract and two-character contention/expiry/fencing;
2. runtime wiring and globally unique script ownership;
3. lifecycle cleanup plus bounded/cancellable wait events;
4. acknowledged handoff and stale-owner rejection;
5. Lua API fixtures across two character runtimes;
6. direct-port versus native-redesign review of real master-train/handoff
   intent before freezing that API;
7. simple exact-target coordinator mailbox with 3+ senders;
8. cooperative task interruption as a separate orchestration contract; and
9. frontend-neutral control projection, DevLab evidence, packaging, and a
   scoped checkpoint.

Slice 1 is complete as the source-only `workflow-leases-0.1.76` contract. Its
standalone harness proves structured owner uniqueness, two-character
contention, expiry with monotonically newer fencing, stale-owner rejection,
independent workflow names, validation, and bounded capacity. Runtime ownership
and session registration remain slice 2; no Lua surface was added early.

Slice 2 is also complete: `RuntimeCoordinator` owns the identity source and
registry, each `CharacterRuntime` receives one distinct session generation,
and a separate integration harness proves shared workflow contention without
globalizing local command-resource leases.

Slice 3 is complete under the separate `engine-workflow-lifecycle` harness.
Only running supervisor records can become workflow owners. Stop, normal
completion, and Lua failure release all owner leases and complete the dead
owner's pending waits; peers wake FIFO with a newer fence. Timeout,
cancellation, and owner termination are distinct structured results. Pending
waits are capped at 1,024, completed results at 256, and the coordinator's
50-ms timer drives expiry without polling from Lua. The three workflow harnesses
pass 28/28, including an event-loop timer test, and the impacted compatibility
matrix passes 41/41.

Slice 4 is complete under separate registry and runtime handoff harnesses.
The source retains authority until the exact live target acknowledges, then
the target receives a newer fence atomically. Request expiry, lease end, source
end, target end, and cancellation are distinct retained outcomes; wrong,
guessed, terminal, replacement, and stale owners are rejected. Pending requests
are target-discoverable and bounded at 512; retained results are bounded at 256
and can be read independently by both authorized parties. All five workflow
targets pass 48/48, the impacted compatibility matrix passes 41/41, and both
production control executables link. Slice 5 now owns provisional Lua fixtures
across two fake character runtimes; the API remains subject to the required
direct-port/native-redesign comparison before freeze.

CPU-bound pure-Lua preemption is now a separate completed execution-safety
checkpoint. A count hook force-yields after a 250 ms uninterrupted resume,
C++ converts that yield to an uncatchable terminal script failure, and normal
engine waits rearm a fresh slice. Standalone and integrated harnesses prove
nested-coroutine coverage, lifecycle cleanup, and bounded return to a second
character. Blocking native/C calls remain explicitly outside that guarantee;
see `ENGINE_LUA_EXECUTION_SAFETY.md`.

### 5. Explicit migration compatibility tier

Keep `dr.*` clean and native. Add an optional `lich_compat.*` tier only for
semantics justified by the script corpus census. Implement compatibility in
Lua over native primitives where practical.

Likely compatibility needs include ordered bput-style responses, bounded
history, common wait patterns, and script-local subscriptions. C++ remains
responsible for command boundaries, timing, PCRE2 matching, journals, typed
state, ownership, and coordination. Existing LNet-dependent workflows should
map to the native coordinator when that is clearer than emulating LNet.

Acceptance evidence:

- Every compatibility primitive cites corpus evidence and has fixture tests.
- Compatibility scripts cannot bypass the unified dispatcher or state model.
- Native scripts do not depend on `lich_compat.*`.

Completed compatibility slices: the census distinguishes 1,966 actual `bput` calls
from symbol references and proves 1,007 callers consume the matched-string
return. `require("lich_compat")` exposes one `bput` helper in Lua over the
existing `dr.command` transaction. It returns the legacy-style matched
substring plus the structured native result and deliberately omits automatic
gameplay retries and roundtime bypass. Standalone and real-EngineSession
harnesses enforce the single dispatcher.

The syntax-tree census also proves all 44 bounded-history calls consume their
return, with a maximum observed literal request of 400 lines. Native
`dr.history` and `lich_compat.reget` now project the existing bounded response
journal without a second queue. Retention and regex failure are explicit and
history regex results are atomic. See `ENGINE_LICH_COMPAT.md` and
`ENGINE_RESPONSE_HISTORY.md`.

The persistent-subscription slice is now fixture-led as well. The census finds
355 registrations, 590 reads, 367 resets, 304 deletes, 24 writes, and 53
capture reads; literal patterns peak at 170 bytes and registrations at 18
matchers. Native script-local `dr.watch` reuses the response journal and PCRE2
result shape, while optional `lich_compat.flags` supplies only the measured
latch/capture semantics. Neither surface adds callbacks, globals, a second
buffer, or shared character state. See `ENGINE_RESPONSE_WATCHES.md`.

## Required development method

- Build or extend a standalone fixture harness before integrating each new
  layer.
- State the component's test plan before implementing it.
- Add instrumentation and collect evidence before guessing at a fix.
- Keep capture, recorder/replay, memory measurement, and multi-connection load
  tools as permanent repository tooling.
- Mark protocol behavior as captured/confirmed, fixture-derived, or assumed.
- Flag foundation work that begins fighting the design rather than silently
  building more layers on it.
- Optimize early interfaces for deterministic tests and clear ownership before
  optimizing hot paths.
- Keep changes in reviewable, atomic Git checkpoints. Preserve the current
  engine behavior unless a checkpoint explicitly declares a behavior change.

## Historical foundation order

This order drove the completed foundation work. It is retained for rationale,
not as the current task queue; the current ordered work is above and in
`ENGINE_TRAVEL.md`.

1. Consolidate the shared event/sequence journal and atomic command-response
   transaction around actual dispatch.
2. Route all command sources through `EngineSession` with explicit
   source-specific command policy.
3. Expand typed domain events and versioned structured state from captured
   evidence.
4. Add script supervision, cancellation, resource leases, and handoffs.
5. Add only the `lich_compat.*` surface demonstrated necessary by the corpus.
6. Revisit selective Qt Core extraction only if concrete evidence warrants it.

Frontend integration may proceed incrementally, but it must use these same
interfaces and must not introduce GUI-owned engine state, parsing, scripting,
or a second command path.

## Current progress

- The domain response journal now sequences normalized/rendered text, prompts,
  room completion, disconnects, and dispatcher events per character.
- Commands receive monotonic IDs. `EngineSession` owns command-response
  transactions that activate at their command's dispatch sequence and report
  submission/dispatch/start/end provenance.
- The localhost JSON control bridge uses those transactions and the shared
  journal; its former private raw ring, sequence counters, timer, and ad-hoc
  waiters have been removed.
- Split-buffer text, ordered cursors, stale pre-dispatch exclusion,
  prompt/room/disconnect/timeout, per-character isolation, and cancellation of
  never-dispatched commands are fixture-tested.
- Cursor overruns terminate as explicit `data_loss`; dispatch provenance uses
  manual/script/control sources; unconsumed completed results are bounded by a
  five-minute TTL and 256-result cap.
- `dr.command` now uses a frontend-neutral command-response owner implemented
  by `EngineSession`. Its plain prompt wait and optional ordered native patterns
  activate at real dispatch, return structured captures/provenance, and cancel
  queued undispatched work when a script stops. Lua retains no second command
  transaction or response buffer.
- `EventSequence` now gives each character one order across domain and
  transport records. Both headless and GrayDR `TcpClient` adapters record
  connection epochs, exact binary socket reads/writes, timestamps, and command
  ID/source/owner metadata before parser or transport handoff. Authentication-
  bearing writes are secret-labelled; all records are private and excluded
  from control JSON.
- Transport retention is bounded by event and payload-byte caps and reports
  discarded events, bytes, and the last discarded sequence explicitly. Domain
  transactions use actual eviction metadata, so legitimate transport-only
  sequence gaps do not create false `data_loss` failures.
- The ordinary GrayDR command line no longer writes directly to `TcpClient`.
  Manual, legacy-script, Lua, control, and coordinator intents share one
  EngineSession dispatcher. Manual blank-line/roundtime behavior is explicit,
  socket connection and game-ready prompt are separate states, and owner
  identity survives into response and transport provenance.
- Durable transport persistence/export and reviewed sanitization/promotion are
  now implemented as explicit, non-default tooling. The recorder flushes each
  observed byte event, snapshot export refuses bounded-history gaps, and raw or
  sanitized staging paths cannot bypass the fixture boundary. Reviewed plans
  use same-length cross-event redactions, automatic authentication-secret
  neutralization, required-absent checks, and source/plan hashes. Promotion is
  separately acknowledged and atomically updates a sanitized capture fixture
  plus its manifest entry. The permanent DevLab smoke executes the complete
  synthetic sanitize/promote/validate chain before memory/load benchmarks.
- The first versioned typed event/state projection and local script-supervision
  checkpoint are complete. `CommandIntent` policy, completion lanes,
  cancellation, local command-resource leases, Lua enforcement, lifecycle
  diagnostics, and bounded history are fixture-tested. Priority now moves to
  the separate coordinator-scoped workflow registry described above. Typed
  parser enrichment continues incrementally from captured evidence.
- The coordinator-scoped workflow registry, live-supervisor ownership,
  lifecycle cleanup, FIFO waits, fencing, and exact-target acknowledged
  handoff are now exposed through the provisional nested `dr.workflow` API.
  The frontend-neutral core receives an injected `WorkflowClient`; only the
  runtime adapter resolves active character/script identities.
- Fake-runtime coverage includes four-character contention for one resource:
  one owner plus three queued waiters acquire in request order with increasing
  fences and lifecycle-driven progress. Point-to-point handoff remains exact
  target by design; no broadcast or any-worker primitive is planned.
- `ENGINE_MASTER_TRAIN_DESIGN.md` compares a direct port with a native task-
  state-machine redesign. The direct and recommended simple versions use one
  named coordinator as the sole authority; participants send facts and do not
  replicate workflow state. The round-trip baton remains optional advanced
  coverage. Cooperative task interruption is now implemented through explicit
  safe checkpoints, and pure-Lua runaway execution has its own bounded
  instruction-hook guard. Neither mechanism changes the simple coordinator
  authority model.
- The simple mailbox is now implemented as `dr.workflow.send`, `receive`, and
  `drain`. Accepted messages survive sender exit; target exit deletes the exact
  mailbox; storage, text, and TTL are bounded. Three senders reach one Jang
  authority in FIFO order, and Lua retains one explicit timeout/continue path
  without implicit acknowledgement or retry.
- Coordinator workflow state now has one schema-v1 diagnostic projection at
  the runtime boundary. EngineCtl can inspect active leases, pending waits,
  exact-target handoffs, and mailbox messages without copying global state into
  every character snapshot or consuming workflow results.
- Concurrent parser load now has an evidence-backed Qt 5.12 runtime policy.
  Release-only regex-JIT crashes were reproduced, stack-localized, and removed
  without serializing parser workers or disabling the native PCRE2 matcher.
  The permanent gate launches 25 separate six-connection burst processes.
- The bounded Lua native-call policy is complete. Scripts cannot
  terminate the host, run shell commands or subprocess pipes, wait on standard
  input, or load arbitrary native DLLs. Pure-Lua modules and fixed-local-drive
  file APIs remain. A disposable-child fixture proved that Windows named pipes
  could block `io.open`, `loadfile`, and `dofile`; all retained pathname entry
  points now share a local-regular-file boundary and recover visibly rather
  than entering those uninterruptible calls.
- The engine-owned native-call inventory is complete. Ordinary waits yield and
  coordinator/task calls remain in-memory. Native script regex now uses direct
  PCRE2 10.47 16-bit matching with caller-owned match/depth/heap limits, no
  JIT, a tested 256-entry LRU, and structured execution-failure results. Lua
  output now has a tested 64-argument/64 KiB call limit, and each EngineCtl
  client has a one-mebibyte queue with slow-client disconnect. Every Lua state
  also has a tested 32 MiB allocator budget; 8 MiB string/table baselines retain
  normal semantics, while 64 MiB pressure expansions fail visibly and recover.
  Large state projections are now measured through adversarial typed, flat,
  search, and control cases without truncating observed state. Oversized
  requested EngineCtl responses return `response_too_large` while preserving
  the connection. Retained local file I/O is now measured and bounded against
  network/device/reparse paths while preserving ordinary module/config files.
- Low-allocation native Lua CPU paths are now measured as well. Lua pattern
  metacharacters route to bounded `dr.*` PCRE2 APIs, literal string matching is
  capped at 8 MiB input/256-byte patterns, and `table.sort` is capped at
  100,000 items. This is a measured boundary, not a universal C-call deadline.
- The first broad-census-driven script-readiness addition is a provisional
  cooperative duration wait. `dr.wait_ms` accepts 0 through 3,600,000 integer
  milliseconds, yields through the Qt event loop, and reuses the existing
  per-engine workflow timeout object rather than adding a timer, polling
  worker, queue, or history. A dedicated red-first harness covers cleanup,
  event isolation, sequential reuse, and independent character timers. See
  `ENGINE_LUA_TIMER.md`. The exact full gate passes 55/55 builds and 52
  targets/414 tests; the 64-character scale gate measures 46,272 private bytes
  per Lua state and passes five repeated 64-connection loads.
- Configuration/persistence evidence is now split by actual lifetime rather
  than treated as one Lich-shaped API. The repeatable census finds 237 merged
  profile loads, 223 shared base-data loads, and 1,076 classified references
  across six mutable-store compatibility surfaces. The first construction
  slice now provides a frontend-neutral shared-document boundary and bounded
  sparse character/workflow overlay. The canonical production direction is one
  standard YAML file behind a typed frontend-neutral service for user-owned
  settings, with Configuration Studio as the primary interface and direct hand
  editing fully supported. The lifecycle is read once at startup or explicit
  Reload and atomically rewrite the whole user file on Save; no TOML, watcher,
  or live-sync layer is planned. Shared game data remains a separate versioned
  read-only SQLite pack exposed through bounded native queries and a shared
  bounded cache, never full per-Lua-state materialization. The first
  provisional user-setting Lua name is now `dr.settings.get(field_id)`: it
  performs one typed direct lookup against the shared validated document and
  exposes no bulk snapshot or write path. Explicit session state and broader
  durable schemas remain later provisional slices. See
  `ENGINE_CONFIGURATION_FOUNDATION.md` and
  `ENGINE_CONFIGURATION_STORAGE.md`.
- The next configuration prerequisite is now permanent tooling rather than an
  ad hoc profile inspection. A value-free Psych AST audit measures 10 profile
  files/252,019 bytes and 30 data files/1,496,443 bytes; the largest data file
  is 605,595 bytes/101,331 nodes. It runs after the script census and before
  compilation, fails closed, is selected independently by changed-file
  planning, and is retained in packages. Its 4-run/43-assertion harness is
  green. Its first real run identified malformed and duplicate authoritative
  profile input; after an explicitly authorized correction, the 40-file rerun
  is clean with zero issues or truncation. Profile measurements support the
  production C++ user-YAML adapter and consolidation harnesses; data
  measurements support deterministic read-only SQLite pack generation and
  query bounds. Configuration work proceeds as GUI-first vertical slices. The
  fail-safe YAML adapter, explicit store, typed global/character service, and
  first complete Studio/service/YAML/restart/package-seed path are now
  implemented with standalone and combined harnesses. Next expand scopes and
  schemas through the same GUI-visible path. The independent game-data track's
  Core-only typed query/result contract passes its red-first 9/9 harness. Its
  separate 8/8 pack harness and permanent CLI now prove complete typed spell
  conversion, byte-deterministic indexed SQLite output, source provenance,
  schema drift/duplicate rejection, corruption diagnostics, atomic publication,
  and immutable opening against the real 379-record corpus. The red-first
  10/10 runtime-adapter harness now proves exact and filtered indexed keyset
  queries, generation/query-bound opaque continuations, named query plans,
  failure mapping, teardown, and thread confinement. Full automation traverses
  all 379 real records through that adapter. The 10/10 shared-cache harness now
  proves LRU count/byte bounds, immutable hard ceilings, generation reset,
  failure/page bypass, and one cache shared by 64 consumers. The clean real-pack
  probe retained 5,976 accounted bytes/4,096 private bytes and measured 312 ns
  warm hits versus 67,777 ns uncached. Immutable package deployment and the
  shared runtime construction path are now complete: EngineHost owns one
  adapter/cache, all character runtimes receive the same storage-neutral
  service, and package verification requires the pack plus Qt SQL runtime.
  Provisional bounded Lua exposure is now complete for both shared spell data
  and one effective user setting at a time. A parser-,
  service-, or pack-only checkpoint is not a shippable configuration milestone.
- The base typed skill-state path is now current-protocol validated. Experience
  components remain an incremental activity projection; exact `exp all 0`
  responses atomically publish the complete catalog. Package 0.1.84 passed
  native and Lua probes on Luxur, croflux, Matza, and Dehaka with 6/52/52/49
  bounded records and guaranteed cleanup. The legacy `<d>` brief form was not
  observed and remains a narrow provisional parser-coverage gap. Modified
  ranks, skillsets/aliases, gained tracking, and typed waits remain independent
  slices; do not expand or freeze the whole family by implication.
- Doctor now audits the eight `.pro` files that manually enumerate engine
  sources, preventing workflow, cooperative-task, or Lua execution-guard
  dependencies from being added to only some build targets. The last complete
  cooperative-task gate passes 37 targets/288 tests and 17 tooling runs/49
  assertions. The newer full preemption gate passes 39 targets/303 tests and
  18 tooling runs/56 assertions, including the 15 focused guard checks.
- Independent qmake/make targets now use a bounded two-worker outer pool after
  doctor and dependency checks. The first failure stops new dequeueing, and the
  implicit build-tree name remains stable for the invocation. A clean six-
  target A/B was 25.3% faster. The subsequent native-CPU full gate passes 48
  targets/345 tests plus all replay/load/link/GUI checks.
- Focused validation no longer depends on hand-maintained target lists.
  `plan-changed` recursively resolves Git changes through qmake projects, and
  `check-changed` runs the resulting doctor/tooling/census/build/test/DevLab/GUI
  stages fail-fast. Unmapped compilable source is an error; `all` remains the
  checkpoint gate.
- The first optional compatibility primitive is now fixture-led rather than a
  broad emulation layer. The Ripper census reports used-versus-ignored `bput`
  returns, and `lich_compat.bput` is Lua policy over the same native command
  transaction. No recovery strategy or Lich global was added.
- Script-local persistent response watches are now the third corpus-driven
  compatibility slice. The standalone registry preserves the newest match,
  reports cursor overrun explicitly, enforces per-owner/name/pattern bounds,
  and tears down with the script. Native Lua and the optional local Flags
  facade share that one registry; same-named watches remain isolated across
  characters.
- The clean `watch-gate-20260811` passes 51 targets/400 tests and the complete
  replay/capture/memory/matcher/load/link/GUI laboratory. Its 8×4 compile took
  623,615 ms, demonstrating that 32 compiler jobs oversubscribe this
  duplicate-source Qt matrix even on a dedicated RYZEN host.
- The exact post-review source adds a 512-pattern aggregate native-allocation
  bound and passes 51 targets/401 tests. Its 6×4 rebuild took 189,909 ms, about
  70% faster than 8×4, and repeated the complete laboratory matrix.

The explicitly authorized workflow/task v1 freeze gate is complete. Luxur,
croflux, Matza, and Dehaka reached real prompts; three exact senders reached
one Luxur authority; the same three participants acquired one resource FIFO
with fences 6, 7, and 8; and Luxur/croflux exercised cooperative `resume` and
`finish_current`. No gameplay command was sent. The exact final source then
passed 54/54 builds, 51 targets/403 tests, 18 replays/114 assertions, and every
remaining laboratory/application stage.

`dr.workflow` and `dr.task` v1 are frozen independently. Four is the current
real-session evidence level, not an architectural ceiling; the session manager
is dynamic and the bounded live harness accepts 2-8 per invocation. A permanent
offline scale gate now proves 64 distinct real runtime/Lua identities, 63
ordered coordinator messages, 64 simultaneously active character-specific
scripts across heterogeneous workloads, 64 Lua-state memory, and repeated
64-connection parser/socket loads. Larger real-session counts remain a separate
measured checkpoint rather than a reason to redesign the API. Continue parser/state
enrichment from captured evidence and use the direct-port or coordinator-
authority model according to the workflow, with advanced leases optional
rather than mandatory.

The exact scale checkpoint passes 54/54 build targets, 51 targets/405 tests,
70 tooling runs/268 assertions, 18 replays/114 assertions, the complete DevLab
matrix, every application link, and GUI smoke. The scale work changes tests,
developer automation, evidence, and documentation only; runtime behavior and
the frozen v1 APIs are unchanged.

## External comparison inputs

Warlock already embeds Lua and supports running from source without installing
a package. Its official source was inspected at commit `e7b56a4`. The useful
comparisons are its frontend-neutral script interfaces, Lua bootstrap over host
bindings, fake-client Lua tests, direct source run, and replay input. The Engine
Lab should not copy its blocking host bridge, unscoped event-flow match waits,
platform regex, or command-handler bypass. See
`ENGINE_WARLOCK_LUA_COMPARISON.md`. Warlock remains comparison material, not a
runtime dependency; installed/running Warlock sessions were untouched.

The current build target is explicitly Qt 5.12.12. The existing
`QString::KeepEmptyParts`/`SkipEmptyParts` calls are valid there; update those
split flags as part of any deliberate Qt 6 migration rather than mixing a
portability rewrite into current engine work.

## Bounded parser-compatibility backlog

GrayDR's DOM-based parser already ignores unfamiliar attributes on known
elements and preserves visible text through most unfamiliar nested elements.
This should tolerate newly added creature-ID attributes without threatening
current state parsing, although IDs remain unavailable until captured evidence
defines their typed meaning.

One bounded future-proofing gap is known: stream completeness currently has a
paired-tag whitelist, so a brand-new multiline top-level paired element may be
processed before its closing tag. It should fail as lost or literal structured
content rather than core corruption, but this behavior is not yet covered by a
regression fixture. Keep synthetic/captured unknown-attribute, nested-tag, and
fragmented-top-level cases on the low-priority parser-hardening backlog. Close
the gap when real protocol output triggers it or after higher-impact settings,
skills/spells, item identity, and travel foundations are further along. Do not
rewrite the parser speculatively.

## Explicit non-goals

- No clean-sheet rewrite.
- No removal of Qt Core for architectural purity.
- No feature-for-feature recreation of Lich or LNet without demonstrated need.
- No gameplay strategy embedded in the C++ orchestration core.
- No parser rewrite based only on guesses about DragonRealms protocol behavior.
- No live-session interruption to validate work that can be proven by fixtures.

## Travel foundation

The focused travel census and permanent map-corpus audit are complete. The
current evidence is 397 execution calls/118 files, overwhelmingly
`DRCT.walk_to`, against a 14,140,603-byte graph containing 18,523 rooms and
41,874 edges. The audit is value-free, harnessed, fail-fast before builds,
changed-plan aware, and retained in packages. It records real schema and graph
anomalies rather than assuming every map entry is directly executable.

Proceed in the standalone-harness order defined by `ENGINE_TRAVEL.md`: Core
typed synthetic graph contract, deterministic runtime pack/action inventory,
one process-shared measured graph, frontend-neutral movement executor, then
provisional bounded Lua. Do not copy the map into Lua states, execute arbitrary
legacy Ruby movement strings, bundle three-retry gameplay recovery into native
C++, or begin live movement before a separate approved safety plan.

The Core-only synthetic route harness is complete. `TravelGraph`
(`engine/travelgraph.h`/`.cpp`) provides bounded typed rooms/edges, atomic
malformed-input rejection, room/tag destination resolution with bounded
ordered ambiguous candidates, a deterministic lowest-cost route search with
room-ID tie-breaks, distinct unreachable/unknown/invalid/too-long/cancelled
outcomes, and a generation counter advanced on every accepted mutation. It has
no movement execution, Lua exposure, or GUI dependency. Exact API names and
route bounds remain provisional.

The deterministic real-map pack converter and value-free action-form
inventory (slice 2) are also complete. `engine/travelaction.h` adds a typed
`TravelAction`/`TravelEdgeCost` that `TravelGraph` now stores in place of a
flat action string and cost; `dev/map_action_inventory.rb` classifies every
legacy `wayto`/`timeto` value by structural shape only; `travelpack/`
(`EngineMapPackBuilder`) converts a `map-*.json` source offline and one time
into an immutable, deterministic SQLite pack, keyed on `uid` (with a
deterministic synthetic key for the ~18% of rooms with none) rather than
Lich's internal `id`, with unsupported legacy action forms quarantined behind
a bounded opaque diagnostic tag instead of being executed. The standalone
`engine-travel-graph` harness passes 19/19 and `engine-travel-pack` passes
10/10; the full offline suite passes 598/598 tests across 70 test targets.
The process-shared measured runtime graph (slice 3) is complete as well:
`TravelPackRuntime` loads the pack once per process (259 ms, 21.8 MB shared,
zero idle per-consumer bytes at 1/6/64 consumers, ~11 ms mean route
latency), and the storage-format question is settled by measurement — SQLite
stays the artifact, planning happens on the in-memory projection. The next
checkpoint is item 4, the fixture-driven movement executor. See
`ENGINE_HANDOFF.md` for full evidence.
