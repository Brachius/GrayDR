# EngineLab baseline architecture notes

## Current GrayDR flow

```text
TcpClient -> Session -> XmlParserThread -> GameDataContainer
                                      └── Qt UI signals -> GrayDR windows
```

`TcpClient` receives the local Lich/StormFront-compatible stream and emits
`addToQueue(QByteArray)`. `Session` wires that queue into
`XmlParserThread`, which parses XML/text and emits UI-oriented signals.

## Important extraction boundaries

### Transport/session

`TcpClient` is the natural transport boundary. The future engine should own a
small session object containing the socket, connection state, command queue,
and parser. GrayDR should consume session events rather than being responsible
for deciding game outcomes.

### Parser

`XmlParserThread` already contains valuable DragonRealms stream handling:

- incomplete and malformed XML repair;
- stream aggregation;
- plain-text and data-tag processing;
- prompt, roundtime, spell preparation, room, vitals, and combat signals.

We should preserve this behavior as a reference, but introduce a domain-event
layer instead of exposing only widget-specific Qt signals.

### Character state

`GameDataContainer` currently uses a process-wide singleton. That is acceptable
for the existing one-character-per-process model but cannot remain the engine's
state model if one process owns six characters. The engine must replace it with
one state object per session and share only immutable data such as maps and
response definitions.

### UI coupling

`Session::bindWindowFacade()` and `Session::bindWindows()` directly connect
parser signals to GrayDR windows. The first engine slice should leave those
connections intact in the copied GrayDR build and add a parallel event sink.
This lets us prove the engine without risking a display rewrite.

## First implementation slice

The first code slice should be offline and single-session:

1. Add a per-session state/event interface in the EngineLab copy.
2. Feed recorded XML/text fixtures through the existing parser path.
3. Assert prompt, room, vitals, and roundtime events.
4. Add a command-intent/result interface without sending live commands.
5. Keep GrayDR UI signals and current display behavior unchanged.

Only after those tests pass should the engine take ownership of a live
connection or script execution.

## Headless host direction

The engine now has a separate `EngineHost` target. It uses the same
`RuntimeCoordinator`, `HeadlessConnection`, parser, per-character state, and
Lua runtime as the Engine Lab dock, but does not construct Qt Widgets. It loads
the saved DPAPI-protected session profiles from the selected GrayDR profile,
authenticates all saved characters, and accepts local commands on stdin.

The GUI remains an optional diagnostic frontend. The intended production path is
to run the host once for all characters and use commands such as `use <id>`,
`;<script>`, `all ;<script>`, `runall <script>`, and ordinary game commands.
Future frontends can attach to the engine's event/control interface without
owning another parser or connection per character.

## Persistent local control bridge

The headless host exposes a localhost-only JSON-lines control service on
`127.0.0.1:17890`. It is deliberately separate from the game socket: the
host owns the DragonRealms connections and parser, while tools and frontends
send intent and receive bounded results through this local interface.

The `EngineCtl.exe` companion is the small command-line client. If the host is
not already running, it starts the isolated `EngineHost.exe` automatically
with the saved `default` profile, then reuses the same host for subsequent
commands. This removes the repeated manual host-launch and GUI-script steps
from normal testing.

Supported operations are:

- `list` and `state` for character/session discovery;
- `subscribe` for selected raw, room, prompt, combat, vital, inventory, and
  container events;
- `command` for one character, with bounded `prompt`, `room`, or text-match
  completion;
- `run` and `stop` for Lua scripts on one character or all characters.

The bridge returns bounded events through the engine-owned `ResponseJournal`.
The control server no longer owns a second raw-history sequence or a separate
waiter implementation. Every command receives a monotonic command ID; dispatch
is recorded in the journal before the transport sink is invoked, and the
response cursor plus response timeout start at that dispatch event. Text waits
use the same native matcher and bounded buffer as Lua waits. Prompt, room,
disconnect, journal data loss, response timeout, and pre-dispatch timeout are
explicit outcomes. A cursor overrun fails as `data_loss`; it cannot silently
continue toward a misleading timeout. A command that times out or is cancelled
before dispatch is removed from the queue.

Lua scripts use the same runtime and parser directly. `dr.send(text)` queues a
command without waiting. `dr.command(text, patterns, options)` submits through
a small frontend-neutral `CommandResponseOwner` interface implemented by
`EngineSession`; it yields for the engine-owned transaction and defaults to
prompt completion. Ordered native patterns, captures, explicit completion
reasons, and submission/dispatch provenance use the same journal and matcher as
EngineCtl. Lua does not own a duplicate command-response buffer or gain access
to the concrete session, parser, socket, or GUI. Existing passive structured
waits remain available for room, inventory, container, combat, vital,
roundtime, and text-match events.

This is the intended integration boundary for GrayDR and future frontends:

```text
DragonRealms stream
        |
  one host/parser per process
        |
  per-character state + event bus
      /       |        \
   Lua    EngineCtl   GrayDR/future UI
```

No second XML parser is created for the control client, and the GUI is no
longer required for routine engine testing.

## Enforced current core boundary

The engine core is now the source set declared by `engine/core.pri`. It links
Qt Core and Lua, but not Qt Gui or Qt Widgets, and it contains no source from
the `gui` directory.

`GrayEngine::EngineSession` is the frontend-neutral contract for one
character. It owns that character's `SessionState`, `ResponseJournal`,
private `TransportLedger`, `CommandRouter`, `CommandDispatcher`, and
`LuaEngine`. A frontend may:

- submit commands and start or stop scripts through `EngineSession` methods;
- feed connection, text, prompt, roundtime, room, inventory, combat, and vital
  events through its slots;
- consume commands, script output, and script completion through its signals;
- read structured state, normalized response history, and private transport
  diagnostics without exposing a widget, parser, socket, or Qt Network object
  to the core.

`EngineSession` also owns asynchronous command-response transactions. Their
submission, command, dispatch, start, and end sequence identifiers provide one
provenance chain for Lua/control/frontend adapters. `EventSequence` is shared
by the domain journal and transport ledger, so exact socket operations and
normalized events have one per-character order. Response-journal loss is
tracked from actual evictions rather than inferred from sequence gaps, because
transport events legitimately occupy positions between domain events.

`EngineSession` also owns local script supervision. `ScriptSupervisor` assigns
monotonic per-session script identities, records lifecycle and priority, and
binds commands to cancellation contexts. `ResourceLeaseManager` protects this
character's movement, combat, hands, inventory, and spell-preparation command
classes with expiring tokens. The router validates scripted/control leases at
submission and again before dispatch; manual commands remain an explicit
operator override. A prompt or response command holds the one per-character
completion lane, while immediate commands do not. Lifecycle and lane state are
serialized once by `SupervisionStateProjection` for runtime/control adapters.

These are intentionally not cross-character workflow locks. The manager and
`script:N` identity namespace are local to one `EngineSession`. Named workflow
leases and globally unambiguous owners belong at `RuntimeCoordinator` scope and
must use a separate frontend-neutral interface so one character's movement
lease can never block another character.

That coordinator boundary now exists for the first two workflow slices.
`RuntimeCoordinator` owns one `WorkflowIdentitySource` and one
`WorkflowLeaseRegistry`; each `CharacterRuntime` receives a distinct session
generation, and owner identity combines character, generation, and script ID.
The workflow registry is not yet reachable from Lua/control and is not yet
bound to active supervisor lifecycle. Those are later adapters over this
coordinator-owned mechanism, not additions to `EngineSession`'s local resource
manager.

`SessionState` owns schema-versioned domain records for room, inventory,
container, vitals, and statuses. `DomainStateProjection` serializes those same
records for Lua and JSON; adapters do not rebuild typed state independently.
Every record carries source sequence, provenance, and completeness. Fields the
current parser has not observed are null/unknown rather than inferred from
display text. Direct parser-only replay can legitimately report sequence zero;
an EngineSession assigns the shared journal sequence during integrated use.

Legacy inventory/container lines are stored separately from typed item arrays.
The recorded worn-items fixture proves that its exact heading establishes
`worn=true` for following items; blank and context lines are not `ItemRecord`s.
Container prose does not establish a stable parent ID. All other item fields
remain unknown until capture evidence supplies them. See
`ENGINE_TYPED_ITEM_EVIDENCE.md`.

The recorded combat fixture also supplies exact numeric health/stamina values
and lowercase `y`/`n` indicator visibility. Finite numeric vital strings project
as `numeric_value`; exact `y` and `n` project as `active=true` and
`active=false`. Other values remain unknown, and a later unknown observation
clears any prior normalized value. See `ENGINE_TYPED_SCALAR_EVIDENCE.md`.

`TransportLedger` records connection epochs, exact binary inbound/outbound
payloads, timestamps, and command ID/source/owner metadata. It is Qt Core-only
and contains no socket. Both the headless adapter and GrayDR `TcpClient` wiring
record every accepted game-socket write and each read before parser submission.
Records are private, authentication-bearing startup writes are additionally
secret-labelled, and retention is bounded by event and payload-byte caps with
explicit discarded event/byte/sequence counters. Persistence remains opt-in:
`TransportLedgerCapture` attaches one guarded observer and durably flushes each
future byte event to a private capture, while `CaptureWorkflow` can export a
complete retained snapshot only when no eviction gap exists. Neither path is
enabled automatically or exposed through EngineCtl.

Private captures use the replayable JSON-lines format with optional sequence,
connection epoch, command ID/source/owner, purpose, and authentication-secret
metadata. Sanitization consumes an explicitly reviewed private plan, applies
same-length replacements across socket-event boundaries, automatically
neutralizes secret-labelled writes, proves reviewed sensitive values absent,
and records source/plan SHA-256 provenance. A separate acknowledged promotion
operation atomically adds only a reviewed sanitized capture to the fixture
manifest. Manifest replay ignores outbound events and feeds exact inbound
bytes through the production parser.

Dispatch provenance includes `Manual`, `Script`, or `Control` command source
plus an owner identity such as `graydr-command-line`, supervised `script:N`,
raw low-level `lua`, or `control`.
Completed transaction results have five-minute/256-result bounded retention;
adapters consume them on the completion signal rather than treating the result
store as permanent history.

Configuration construction now has a separate Qt Core-only boundary.
`ConfigurationProvider` returns shared immutable documents using logical
character/suffix and data-type identities; scripts never supply filesystem
paths. `ConfigurationOverlay` retains only character/workflow-local top-level
changes and creates a merged object only on explicit snapshot. Reads do not
populate a cache or registry. `UserYamlAdapter` contains the pinned Rapid YAML
implementation behind a Qt/JSON public boundary and enforces source, parser
allocation, depth, node, key, scalar, alias, document-shape, tag, and numeric
bounds before a candidate can publish. `UserConfigurationStore` owns explicit
bounded load/Reload and atomic whole-file Save through `QSaveFile`; failed
loads keep the last known-good revision and no watcher or poller exists.
`UserConfigurationService` is the real typed Core-only adapter over that store.
It publishes one validated global/character revision, computes inheritance on
demand, rejects stale edits, preserves unregistered branches during whole-file
Save, and retains no per-character scope registry.
`builtInUserConfigurationSchema()` is the current schema entry point; ordinary
supported fields remain data, not GUI source changes. These types are in
`engine/core.pri` and are shared by one GUI-layer
`ConfigurationStudioManager`; they are not yet exposed through `EngineSession`
or Lua. Additional scope kinds, legacy consolidation, Lua access, and durable
session stores remain later adapters.
`engine-configuration` enforces its bounds and proves 64 character overlays can
share one canonical tree.

The shared game-data public boundary now also exists in Qt Core only.
`GameDataService` exposes typed exact spell lookup and bounded keyset pages;
`GameDataQueryPolicy` rejects invalid requests and oversized, unordered, or
partial results. No SQL, path, GUI, JSON, generic variant, cache, or complete-
table operation crosses this boundary. A separate Qt Core+Sql development tool
now converts the complete observed spell schema into byte-deterministic,
source-digested SQLite packs and validates them through immutable read-only
opens; it is not included by `engine/core.pri`.

The private Qt Core+Sql `SqliteGameDataService` adapter now implements that
same contract over one immutable, query-only, thread-confined connection. It
validates pack identity/provenance/integrity before use and serves bound exact
lookups plus deterministic keyset pages. Pack schema v2 stores a contiguous
canonical-name sort ordinal; fixed opaque continuations bind generation,
ordinal, and filter identity. SQL, paths, SQLite handles, and ordinals remain
behind the adapter.

`CachingGameDataService` wraps that logical boundary with one execution-
context-shared exact-lookup LRU. Count and accounted bytes are independently
bounded with non-configurable hard ceilings; generation changes clear entries;
errors, oversized records, and all pages bypass retention. It has no character
or script dimension. The EngineHost/RuntimeCoordinator construction path,
other record families, package asset, and Lua projection remain separate
future layers. See `ENGINE_GAME_DATA.md`.

Legacy migration source limits are evidence-led rather than copied from the
overlay. The permanent syntax-tree corpus audit observes a 605,595-byte/
101,331-node largest data file and depth 10 across the current local corpus,
while retaining no scalar values in its report. It also fails closed on
malformed YAML, duplicates, invalid keys, unresolved aliases, and include
topology faults. `all` runs this audit before compilation; packages retain its
report. Its first real run exposed malformed and duplicate profile input; after
an authorized source-profile correction, the exact 40-file audit passes with
zero issues and zero truncated diagnostics. No production parser is credited as
validated merely because the current corpus itself is now clean. Production
uses one standard YAML file behind a typed configuration service for user-owned
settings only. It is parsed at startup or explicit Reload and completely
rewritten on Save; malformed input is rejected before active state changes.
Shared game data is independently stored in a versioned read-only SQLite pack
and exposed through bounded typed queries so no Lua state materializes the
whole data set. Configuration Studio is the primary user-setting interface and
is developed in the same vertical slices as parser/service capabilities, while
direct hand editing remains supported. "Single source of truth" never sweeps
shared/large/read-heavy data into the user file by default. See
`ENGINE_CONFIGURATION_STORAGE.md`.

GrayDR's `Session` is construction and wiring code. It owns the GUI/parser/TCP
objects, injects engine-owned state into `ParserSignalBridge`, forwards parsed
events to `EngineSession`, and sends the full
`EngineSession::commandDispatched` provenance to `TcpClient`. The ordinary
command line, macros, and legacy GrayDR script output submit command intents to
`EngineSession`; none writes directly to `TcpClient`, `LuaEngine`,
`CommandRouter`, or `CommandDispatcher`. Manual intents retain blank-line and
roundtime-bypass behavior while scripted intents respect roundtime. A socket
connection starts the private transport epoch, but queued command dispatch is
not enabled until the parser observes the first game prompt.

The headless runtime uses the same contract. GrayDR `TcpClient` reports exact
accepted reads/writes and connection lifecycle through the same
`EngineSession` methods, including secret-labelled startup and classified
settings/disconnect writes. `RuntimeAdapter` provides the character-scoped
multi-session facade consumed by `EngineControlServer` and the dev-lab GUI.
JSON control is therefore another adapter over the same engine behavior, not a
second implementation.

`ParserSignalBridge`, `HeadlessConnection`, authentication, transport, and
multi-character coordination are integration layers and are deliberately
excluded from `engine/core.pri`.

### Build enforcement

`tests/engine-boundary.pro` sets `QT = core testlib`, includes only
`engine/core.pri`, rejects Qt Gui/Widgets and any `gui` source/header, and
builds/runs as the permanent `engine-boundary` target. It is included in
ordinary `build-tests`, `test`, and `all` automation. A future core GUI
dependency must therefore fail the normal validation path.

`engine-command-intent` enforces source-aware queue policy and FIFO ordering.
`engine-domain-state` enforces schema versioning, explicit unknown fields,
shared Lua/JSON projection behavior, and typed observation ordering in the
domain journal.
`engine-configuration` enforces shared immutable canonical documents, sparse
local overlays, read-time non-growth, 64-character isolation/sharing, atomic
write rejection, and Core-only construction.
`engine-user-yaml` enforces the parser boundary, hostile-input limits,
exception containment, deterministic serialization, and round-trip behavior.
`engine-user-configuration-store` enforces complete-candidate publication,
last-known-good Reload behavior, deterministic atomic Save, bounded reads, and
the absence of automatic file synchronization.
`engine-user-configuration-service` enforces global/character inheritance,
typed validation, stale-revision conflicts, last-known-good reload, canonical
restart persistence, unknown-branch preservation, and non-retaining
64-character access. The Configuration Studio harness separately proves
supported schema fields can be added, retargeted to a different baseline
editor type, and removed without changing GUI code. The combined real-service
Studio harness proves Save/restart, hand-edit/Reload, safe malformed reload,
failed-write retention, shared-manager behavior, startup diagnostics, and
packaged-seed loading.
`engine-game-data-contract` enforces typed spell records, exact lookup bounds,
keyset page bounds, deterministic unique ordering, result byte caps, explicit
missing-versus-failure semantics, and a Core-only storage-neutral public API.
`engine-game-data-pack` independently enforces deterministic SQLite
construction, complete typed source conversion, source-digest-derived
generation, duplicate/schema-drift rejection, atomic destination preservation,
named indexes, corruption/version checks, and immutable read-only access.
`engine-game-data-sqlite` enforces immutable runtime opening, exact and
filtered keyset lookups, bounded generation/query-bound continuations, named
index plans, explicit failure mapping, connection teardown, thread confinement,
and storage-neutral public headers. The real-corpus pack smoke also traverses
all 379 records through this adapter.
`engine-game-data-cache` enforces shared exact/negative lookup deduplication,
LRU count and byte caps, immutable hard ceilings, generation invalidation,
error/oversized bypass, page non-retention, null-source safety, header
neutrality, and 64-consumer sharing. Its real-pack mode records accounted and
process-private bytes plus cold/warm/uncached timing; changed-file routing makes
the complete runtime data smoke mandatory for adapter or cache edits.
The standalone configuration-corpus harness enforces bounded migration evidence
output, syntax/shape diagnostics, deterministic include topology, and strict
CLI failure independently of production storage.
`engine-supervision` enforces priority/FIFO ordering, completion-lane gates,
cancellation boundaries, local lease contention/expiry/handoff, lifecycle
cleanup, bounded completed history, and Lua lease enforcement.
`engine-capture-workflow` enforces private export guards, durable event writes,
retention-loss refusal, cross-event sanitization, provenance hashes, traversal
rejection, and atomic reviewed promotion.
`engine-gui-boundary` rejects a restored CommandLine-to-TcpClient shortcut,
and `engine-gui-transport` drives the real `TcpClient` against fake localhost
sockets to verify exact framing, startup ordering, secret/owner provenance,
inbound capture, and non-duplicated disconnect events.
