# Engine Lab shared game-data contract

## Purpose and boundary

Shared spells, creatures, recipes, towns, forage records, and similar shipped
facts are a different workload from user-owned settings. They belong behind one
process-shared, read-only native service and must never be materialized as a
complete table in every character's Lua state.

The first contract slice is implemented in Qt Core only as
`GameDataService`, `GameDataQueryPolicy`, and typed spell query/result records.
The public header contains no GUI, JSON, generic variant, storage statement,
or storage-path type. It is included by `engine/core.pri`, so the existing
Core-only boundary compiles it without Qt SQL, Gui, or Widgets.

The independent development-side `SpellPackBuilder` now converts spell source
YAML into a deterministic SQLite artifact. It remains outside `engine/core.pri`
and the public service boundary. `SqliteGameDataService` now consumes that
validated artifact through the existing contract without exposing the builder,
source paths, SQL, Qt SQL, or storage objects to engine consumers. Runtime
construction now gives every `CharacterRuntime` the same process-owned
service, and the provisional Lua adapter described below exposes only bounded
typed operations.

## Evidence-led first record family

The current audited `base-spells.yaml` source is 86,898 bytes and has 379
`spell_data` records. The first `SpellRecord` deliberately models only stable,
commonly present typed facts: canonical name, abbreviation, skill, mana type,
preparation verb, guild, base/minimum/maximum mana, minimum/maximum rank, and
harmless/ritual/cyclic flags. Missing optional integers use `-1` internally.

This subset is provisional. The remaining source fields are not discarded by
design; the pack converter must either preserve them in an explicitly typed
schema or fail before package publication. Public fields are added from real
consumer and fixture evidence, not by exposing a generic source mapping.

## Query semantics and bounds

Two operations are currently defined:

- `lookupSpell` performs one exact canonical-name or abbreviation lookup.
  A missing spell is a successful result with `found=false`; unavailable,
  incompatible, corrupt, invalid, and oversized states are distinct errors.
- `findSpells` returns canonical-name-ordered pages with optional name-prefix,
  skill, guild, and mana-type filters. It uses an opaque continuation token,
  not an integer offset, so later pages can use indexed keyset access instead
  of increasingly expensive scans.

Provisional hard defaults are 128 UTF-8 bytes per lookup/filter, 256 bytes per
continuation token, 4 KiB for one lookup result, 25 rows by default, 100 rows
maximum, and 256 KiB for one page. The policy rejects control characters,
untrimmed input, invalid optional integers/ranges, overlong record fields,
partial records attached to failures, duplicate/out-of-order names,
inconsistent continuation state, and oversized row/byte results.

The page and lookup objects retain only their bounded result. The interface
and concrete adapter create no per-character cache, history, watcher, worker,
or registry. One adapter owns one immutable SQLite connection and is confined
to its construction thread; future process wiring must share it at that
execution-thread boundary rather than construct it per character. The shared
cache described below retains exact results once per execution context, never
once per character.

## Deterministic spell-pack builder

`EngineGameDataPackBuilder.exe` is a permanent headless development tool with
structured JSON output. It builds from an explicit source/output pair or
validates one existing pack through a read-only SQLite URI with
`immutable=1`. Source and output paths must differ. The builder creates the
database in a sibling temporary file, validates it, then publishes through
`QSaveFile`, so schema/type failures cannot replace an existing destination.
No build timestamp or source pathname enters the pack.

Schema version 2 stores every field currently observed in the 379-record spell
corpus as typed scalar columns or ordered child records. This includes
before/after actions and matches, stats, nullable values, explicit false flags,
the real `recast: -1` sentinel, and the one legacy `Skill` spelling. Unknown
record/action fields, invalid types, duplicate case-folded names or
abbreviations, and out-of-bound values fail closed. The SQLite schema has a
fixed application ID/user version, source SHA-256-derived generation, record
count, contiguous canonical-name sort ordinals, named exact-name/abbreviation/
page/filter indexes, foreign keys, and integrity checks. The ordinal is pack
construction state, not a public row offset; opaque continuation tokens bind
the pack generation, last ordinal, and query filters.

The current `base-spells.yaml` produces a 135,168-byte pack with source SHA-256
`65707a894ecd9211f4dcf06985ac0c3b8e763a4405c74a47ece5bc5a23baa6c7`
and pack SHA-256
`c30d7ec088f146405546dd2e217654c9e5587bbff86a463438d572173056c56d`.
Those hashes identify this source/artifact pair and are expected to change
when the audited source or schema changes.

## Read-only runtime adapter

`SqliteGameDataService` is a private Qt Core/Qt SQL implementation of the
storage-neutral `GameDataService` contract. It opens a URI with
`QSQLITE_OPEN_READONLY`, `QSQLITE_OPEN_URI`, and `immutable=1`, enables
`query_only`, and validates integrity, application/schema identity, required
tables and named indexes, source digest/generation, record count, contiguous
sort ordinals, and foreign keys before publishing pack availability.

Exact canonical-name and abbreviation lookups use case-folded indexed keys.
Pages use `sort_ordinal > cursor`, deterministic ordinal order, bounded
`LIMIT + 1`, and optional prefix/skill/guild/mana-type predicates. The fixed
48-byte URL-safe continuation token contains no SQL or path and cannot be
reused with another query or pack generation. Bad input, unavailable files,
incompatible schemas, corrupt packs, and wrong-thread calls remain distinct
bounded failures. Destruction closes and removes the private named connection.

## Shared bounded cache

`CachingGameDataService` is a storage-neutral wrapper over one
`GameDataService`. It retains successful exact lookups, including normal
`found=false` misses, under a least-recently-used count and accounted-byte cap.
Defaults are 256 entries and 512 KiB; immutable hard ceilings are 4,096 entries
and 4 MiB. Invalid or over-ceiling limits disable caching and safely pass
through. Individual entries larger than the byte cap are never retained.

Case-folded lookup keys deduplicate canonical-name and abbreviation requests.
Failures are not cached. A pack-generation change clears all entries before
the next lookup. Pages always pass directly to the source so browse traffic
cannot duplicate large page results in memory. There is no character/script
identifier, watcher, timer, worker, history, or session-length collection in
the cache. Lifetime counters saturate at their fixed integer maximum and do
not retain events.

## Provisional bounded Lua API

`LuaGameDataModule` is a storage-neutral adapter installed as
`dr.game_data`. It is deliberately separate from the already large
`LuaEngine` implementation and retains only one non-owning pointer to the
process-shared `GameDataService`.

- `dr.game_data.spell(term)` performs exact canonical-name or abbreviation
  lookup. It returns one typed spell table, ordinary missing as `nil`, or
  `nil, stable_error_code` for service failures.
- `dr.game_data.find_spells(options)` accepts only `name_prefix`, `skill`,
  `guild`, `mana_type`, opaque `continuation`, and integer `limit`. It returns
  `{spells, has_more, continuation}` or `nil, stable_error_code`.

Both endpoints reject unknown options, implicit number/string coercion,
invalid UTF-8, oversized inputs, and malformed or oversized service results
before Lua materialization. Page size remains capped at 100 and engine-side
result bytes remain capped at 256 KiB; Lua's existing 32 MiB allocator limit is
an independent final ceiling. Scripts cannot request SQL, a path, a storage
handle, a generic record mapping, or a full-pack dump. Native diagnostics are
not copied into script-visible failures.

The API is provisional rather than frozen. Additional record families and
fields still require consumer and fixture evidence. The module owns no cache,
page history, watcher, mailbox, or session-length collection; query tables are
temporary Lua values and exact results use the one shared bounded native cache.

## Harness evidence

The standalone `engine-game-data-contract` harness was written first and
initially failed because the production contract source did not exist. It now
passes 9/9. It covers explicit limits, exact-query rejection, bounded lookup
responses, keyset-page requests, result count/byte/order/continuation rules,
missing-versus-failure behavior, and public-header neutrality.

The exact `game-data-contract-final-gate` run built 19/19 affected targets in
515,194 ms and passed 141/141 tests across 18 executables. Tooling passed 85
runs/307 assertions, the Core-only boundary passed, and GUI smoke passed. PID
8328 was absent after cleanup.

The pack harness was red first on the missing builder and now passes 8/8. It
proves byte-identical repeated builds, complete typed scalar/action/stat
storage, duplicate and schema-drift rejection, preservation of an existing
destination on failure, source digest/generation consistency, named indexes
and indexed query plans, corruption/incompatible-pack diagnostics, and
immutable read-only queries with rejected writes. Dependency-aware validation
selects exactly the harness plus builder app and then runs the real-corpus
smoke.

The exact `game-data-pack-final-gate-20260812` run built 64/64 targets in
748,450 ms and passed 500/500 tests across 60 Qt test executables. Tooling
passed 88 runs/315 assertions; corpus audits were clean; all 18 fixture replays
passed 114 assertions; capture, six-state memory, 100,000 native matches, 25
fresh load children, every application link, and GUI smoke passed. GUI PID
3624 was terminated and absent after cleanup.

The adapter harness was also red first on the missing implementation and now
passes 10/10. It covers validated pack metadata and connection cleanup, exact
name/abbreviation lookup, deterministic filtered keyset pages, fixed bounded
query-bound tokens, contiguous sort ordinals, named exact/page/filter index
plans, unavailable/corrupt/incompatible distinctions, owner-thread
confinement, and public-header neutrality. Its optional real-pack case traverses
all 379 records in bounded 37-row pages and verifies a real exact lookup.

The exact `game-data-sqlite-final-gate-20260812` run built 65/65 targets in
753,988 ms and passed 510/510 tests across 61 Qt test executables. Tooling
passed 89 runs/317 assertions; both corpus audits were clean; the real-pack
smoke proved deterministic construction, immutable validation, and runtime
adapter traversal; all 18 fixture replays passed 114 assertions; capture,
six-state memory, 100,000 native matches, 25 fresh load children, every
application link, and GUI smoke passed. GUI PID 9900 was absent after cleanup.

The cache harness was red first on its missing implementation and now passes
10/10. It covers shared exact and negative lookups, count-LRU and byte
eviction, oversized-entry refusal, failed-result bypass, pack-generation
reset, uncached page pass-through, null/invalid-limit safety, header neutrality,
and 64 consumers sharing one 16-entry cache. Changed-file automation expands a
cache or adapter edit to both runtime harnesses, the builder, and the complete
real-pack smoke.

The exact `game-data-cache-final-gate-20260812` run built 66/66 targets in
752,101 ms and passed 520/520 tests across 62 Qt test executables. Tooling
passed 91 runs/326 assertions. Against the real pack, 64 simulated character
consumers performed 1,024 exact lookups over 16 terms while retaining 16
entries accounting for 5,976 bytes. The cache phase added 4,096 process-private
bytes; warm hits averaged 312 ns versus 67,777 ns for the same uncached SQLite
workload. Both corpus audits, all 18 fixture replays/114 assertions, capture,
six-state memory, 100,000 native matches, 25 fresh load children, every
application link, and GUI smoke passed. GUI PID 9428 was absent after cleanup.

The packaged-composition harness was red first on the missing implementation
and now passes 7/7. `PackagedGameDataRuntime` privately resolves only
`game-data/spells.sqlite3`, owns one adapter/cache pair, rejects unavailable or
misplaced packs, tears its Qt SQL connection down cleanly, and exposes only the
storage-neutral service contract. The runtime harness passes 5/5 and proves 64
real `CharacterRuntime` instances receive that exact service pointer. Packaging
copies the already validated pack plus `Qt5Sql.dll` and
`plugins/sqldrivers/qsqlite.dll`, then verifies all files through the package
manifest.

The exact `game-data-runtime-final-gate-20260812` run built 67/67 targets in
833,594 ms and passed 528/528 tests across 63 Qt test executables. Tooling
passed 94 runs/335 assertions. The real-pack smoke now includes packaged
composition; its 64-consumer probe retained 5,976 accounted bytes/4,096 private
bytes and measured 312 ns warm hits versus 68,392 ns uncached. All other
corpus, replay, capture, memory, matcher, load, link, and GUI gates passed.

The Lua harness was red first on the missing `LuaEngine` service boundary and
now passes 9/9. It covers typed exact/missing results, stable sanitized service
failures, strict filtered pages and opaque continuations, unknown options,
integer/string/UTF-8 bounds, malformed service-result rejection, shared-cache
behavior across 64 real Lua states, repeated-page retention, and optional
real-pack queries. `engine-runtime` also proves that a Lua state owned by each
`CharacterRuntime` receives the coordinator's shared service.

The exact `game-data-lua-changed-20260812` affected gate built 32/32 targets in
793,161 ms and passed 234/234 tests across 28 selected executables. Tooling
passed 96 runs/352 assertions. Against the real 379-spell pack, 64 Lua states
shared one exact result and one source lookup; total Lua allocator use was
2,189,568 bytes, or 34,212 bytes/state. Five hundred page calls followed by a
full Lua collection moved the measured state from 31,546 to 32,068 bytes, a
522-byte delta, with a 65,646-byte peak. All 18 replays/114 assertions,
capture, six-state memory, 100,000 native matches, 25-child load, every
application link, and GUI smoke also passed.

This does not claim other record families, sparse user overrides, or frozen
Lua semantics exist. Those remain later evidence-led slices.

The exact complete `game-data-lua-final-gate-20260812` run built 68/68 targets
in 783,543 ms and passed 537/537 tests across all 64 registered Qt test
executables. Tooling passed 96 runs/352 assertions. The real-pack repeat used
2,191,296 Lua allocator bytes across 64 states (34,239/state), shared one cache
entry/source lookup, and again left a 522-byte delta after 500 collected page
queries. Both corpus audits, all 18 replays/114 assertions, capture, six-state
memory, 100,000 native matches, 25-child load, every application link, and GUI
smoke passed.

The committed build was promoted only as side-by-side preview package
`engine-lab-0.1.79-game-data-lua-preview-20260812`. Its packaged EngineHost /
EngineCtl smoke passed, and its 104-file SHA-256 manifest verified the fixed
game-data pack, Qt SQL runtime, all files, and excluded-directory policy before
atomic promotion. Stable runtime remains unchanged.
