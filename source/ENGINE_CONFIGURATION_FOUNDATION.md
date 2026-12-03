# Engine Lab configuration foundation

## Why this is not one API

The production storage and user-experience decision separates ownership and
workload. One standard YAML file behind a typed frontend-neutral configuration
service owns user settings and is edited normally through GrayDR's
Configuration Studio or directly by power users. Large shared game data uses a
separate versioned read-only SQLite pack with bounded typed queries. TOML is not
part of either path. See `ENGINE_CONFIGURATION_STORAGE.md`.

The production corpus uses three different forms of configuration state:

1. merged profile and base-data snapshots loaded by `get_settings` and
   `get_data`;
2. ephemeral cross-component state represented by `SessionVars`;
3. durable mutable script state represented mainly by `UserVars`, with
   `CharSettings`, `GameSettings`, `Settings`, and `Vars` compatibility
   surfaces around it.

The native engine should not merge these into a single magic settings table.
They have different ownership, lifetime, persistence, and memory behavior.

## Repeatable corpus evidence

`dev/script_api_census.rb` emits a deterministic `configuration_usage`
section. Its fixture-driven harness covers call forms, returned-value access,
literal and dynamic keys, reads, writes, read-modify-writes, and named store
methods. The exact 276-file corpus has no parse failures.

### Profile snapshots

- 237 `get_settings` calls in 200 files: 223 default-profile calls, four
  literal-suffix calls, and ten dynamic-suffix calls.
- The four literal calls are two explicit empty suffix arrays and two
  `triggers` loads. Dynamic calls are primarily flexible script arguments and
  named hunting-profile selection.
- Returned snapshots have 2,530 reads and 16 writes across 739 statically
  visible top-level key candidates.
- Inspection of the writes shows per-run overrides such as parsed command-line
  options or a temporary hometown. They do not persist back to YAML.

The native implication is an immutable effective source plus a cheap local
overlay for values changed by the running workflow. It is not an immutable Lua
table, and it is not an unvalidated write-through settings database.

### Shared base data

- 223 `get_data` calls in 88 files.
- Every data type is a literal; 28 types are requested.
- Returned data has 356 top-level reads, 64 statically visible key candidates,
  and no top-level writes.

Base data therefore belongs in a versioned read-only SQLite pack behind a typed
`GameDataService`. Large town, spell, crafting, recipe, forage, and item trees
must not be eagerly parsed into the user YAML model or cloned for every script
or character merely to reproduce Ruby `OpenStruct`. Lua receives only bounded
requested records/results, backed by a process-wide count/byte-bounded cache.

### Mutable stores

All 1,076 references to the six measured mutable-store constants are
classified:

| Store | References | Visible key candidates | Observed operation mix |
| --- | ---: | ---: | --- |
| `UserVars` | 695 | 120 | 465 reads, 200 writes, 30 read-modify-writes |
| `CharSettings` | 204 | 51 | 120 reads, 82 writes, 2 read-modify-writes |
| `Settings` | 140 | 20 | 93 reads, 40 writes, 5 read-modify-writes, 2 saves |
| `Vars` | 14 | one dynamic bucket | 2 reads, 7 writes, 5 list calls |
| `GameSettings` | 13 | 2 | 10 reads, 2 writes, 1 read-modify-write |
| `SessionVars` | 10 | 1 | 9 reads, 1 write |

These are compatibility facts, not a requirement to expose six native stores.
The native design can provide one explicit session store and one explicit
durable store, then map only the compatibility names that real migrations need.

## Implemented construction boundary

The first implementation slice is a frontend-neutral `ConfigurationProvider`
plus `ConfigurationOverlay`, exercised entirely by the standalone
`engine-configuration` harness. Both are in `engine/core.pri` and know nothing
about Qt Widgets, GrayDR GUI objects, Lua, filesystems, or a storage engine. The
provider returns shared immutable `ConfigurationDocument` roots
by logical character/suffix or data type. The overlay retains only changed
top-level keys and materializes a merged object only on explicit `snapshot()`.

The future adapters still distinguish:

- the canonical user-setting document owned by `ConfigurationService`;
- the versioned read-only game-data pack owned by `GameDataService`;
- a character/workflow-scoped overlay containing only changed keys;
- session values that disappear with the runtime;
- durable values that require an explicit persistence adapter.

User-setting Lua exposure comes after the single-file YAML parser,
load/reload/save service, and lifetime adapters are proven. Game-data Lua
exposure separately follows the read-only SQLite query, bound, cache, and
memory harnesses.
Candidate names and table ergonomics remain provisional until representative
master-train and integrated hunting workflows can be written against them. The
hunting probe includes combat execution, travel, loot, and return through
reusable modules; it is not a standalone port of Lich's `hunting-buddy` process
boundary.

## Measured user-YAML and game-data source corpus

`dev/configuration_corpus.rb` is a second permanent, fixture-driven analyzer.
It walks Psych's syntax tree without materializing Ruby configuration objects
and emits only filenames, aggregate shape/size metrics, and bounded issue
metadata. It never writes configuration scalar values into its report. The
synthetic harness passes 4 runs/43 assertions and covers anchors, aliases,
merge keys, nested includes, malformed YAML, duplicate keys, missing includes,
cycles, non-scalar keys, CLI output, fail-closed exit status, and explicit
diagnostic truncation accounting.

The exact RYZEN corpus measurement on 2026-08-11 found:

| Corpus | Files | Bytes | Largest file | Max depth | Max nodes/file | Max map | Max sequence | Max scalar | Max key |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Profiles | 10 | 252,019 | 94,286 | 10 | 2,642 | 625 | 278 | 66 | 55 |
| Data | 30 | 1,496,443 | 605,595 | 7 | 101,331 | 379 | 3,506 | 572 | 40 |

Profiles contain 27 anchors, 73 aliases, and six merge keys; data contains 73
anchors, 103 aliases, and 48 merge keys. The current corpus has no explicit
top-level include edges, duplicate keys, non-scalar keys, unresolved aliases,
or multiple documents. Canonical source trees are therefore much larger than
an overlay value: the 4,096-node overlay bound must not be reused as a YAML-file
parse bound. The measured legacy inputs total 1,748,462 bytes and 191,344 syntax
nodes across both ownership classes. They must not be combined into one runtime
YAML limit. The 252,019-byte profile corpus informs a representative
multi-character `engine.yaml` consolidation fixture and its parser bounds. The
1,496,443-byte data corpus informs deterministic SQLite pack generation,
database/query bounds, and source-conversion tests; production Lua does not
parse those source files. Depth, mapping/sequence, scalar, key, emitted-byte,
row, and query-result limits remain adapter construction limits rather than
public Lua API limits.

The first strict real-corpus run exposed one genuine syntax failure in
`Matza-setup.yaml`; a user-supplied replacement corrected that structure. The
replacement then exposed two repeated mapping keys, which were removed with
explicit authorization after a dedicated backup. The exact rerun is clean:
40 files, zero issues, and zero truncated diagnostics.
`dev/evidence/configuration-corpus-20260811.json` now preserves that clean
bounded result. Profile evidence drives the production C++ user-YAML parser and
legacy profile consolidation harnesses. Data evidence drives the build-time
read-only SQLite pack converter. Malformed handwritten user input and malformed
pack source both fail closed in their own layers rather than crashing or
silently accepting last-key-wins behavior.

## Efficiency and bounds to enforce

- Parse the canonical user file once at startup or explicit Reload, not once
  per script or character.
- Share the user-setting tree across characters; retain only
  character-specific merged selections and touched overlay values per
  character.
- Do not create a watcher, timer, history, or worker per key.
- Bound user-file bytes, syntax nodes, depth, keys per overlay/store, value
  depth, aggregate serialized bytes, and retained revisions using measured
  profiles plus a representative consolidated user file before freezing
  limits.
- Reload only on startup or explicit UI/control request. Do not watch, poll, or
  reparse because file metadata changed.
- Keep the one filesystem path host-owned. Scripts request logical profile
  suffixes and data types, not arbitrary paths.
- Make persistence failures visible and atomic. A failed durable write must
  not masquerade as success in the running script.
- Query shared game data through indexed, keyed, paged, and byte/count-bounded
  read-only SQLite operations. Never expose full-pack materialization.
- Bound the process-wide game-data cache and measure cold/warm query CPU,
  temporary bytes, retained bytes, and 64-character access before API freeze.
- No collection may grow with session length merely because values were read.

The current overlay enforces 128-byte UTF-8 keys, depth 32, 4,096 value nodes,
256 KiB per serialized value, 2,048 entries, and 1 MiB aggregate serialized
overlay size. Rejected writes are atomic. These are provisional construction
bounds, not a frozen Lua contract.

## Validation evidence

The red-first harness initially failed because the provider/overlay headers did
not exist. It now passes 13/13 and proves shared canonical identity, 100,000
non-retaining reads, sparse writes, null/removal distinction, explicit merged
snapshots, two-character isolation, 64-character canonical sharing, and every
bound/recovery path. The measured retained C++ shells are 32 bytes for a
`ConfigurationDocument` and 56 bytes for an empty `ConfigurationOverlay` on
the pinned 64-bit MinGW build. No QObject, timer, watcher, worker, or read
registry is created.

The exact `configuration-gate-20260811` run built 56/56 targets in 648,346 ms
and passed 427 tests across 53 test targets. Tooling passed 72 runs/272
assertions; all 18 replays passed 114 assertions; capture, memory, matching,
localhost load, every application link, and offscreen GUI smoke passed.
After final undefined/non-finite value hardening, the exact source reran all 56
targets incrementally in 41,595 ms and repeated the same 53-target/427-test and
complete laboratory matrix.

The red-first production YAML harness now passes 13/13 against the Qt Core-only
`UserYamlAdapter`. It covers standard nested YAML, Unicode, bounded anchors and
merge keys, duplicate/complex-key rejection, malformed-input diagnostics,
alias cycles/expansion, input/depth/node/key/scalar/parser-memory limits,
single-mapping-document enforcement, unsafe numeric/tag rejection, and
bounded deterministic emission/round trips. Rapid YAML 0.16.0 is pinned at revision
`f8ac8dd50f4f7916579d55a05ebf9c6488e52670`, built as a cached static
dependency, and does not leak through the public adapter API.

The red-first `UserConfigurationStore` harness now passes 12/12. The store
performs bounded whole-file reads, publishes only valid complete candidates,
retains the last known-good document on a failed Reload, deterministically
serializes and reparses before Save, atomically replaces through `QSaveFile`,
and creates no watcher or polling timer. Its measured retained C++ shell is 144
bytes. A schema-driven Studio test also proves that a supported field can be
added, changed from text to Boolean, and removed without changing Studio GUI
code; the focused Studio harness passes 9/9, including explicit dirty-Reload
confirmation.

The real Core-only `UserConfigurationService` harness passes 12/12. It proves
typed global/character inheritance, complete-candidate schema validation,
last-known-good reload, deterministic Save/restart, override removal, stale
revision rejection, preservation of unregistered future branches, clean
malformed diagnostics, invalid-schema rejection, and 64-character snapshot
access without a retained scope registry. Its current built-in schema contains
the provisional `character.home_town` persistence/UI field; no Lua or gameplay
consumer is implied yet.

The combined real-service/real-Studio harness passes 10/10. It proves GUI Save
through the service to disk and restart, hand edit followed by Reload, exact
safe error propagation while editors and revisions retain last-known-good
state, failed-write retention, one manager/service shared by global and
character windows, unsaved editor preservation when reopening a scope, startup
parse diagnostics, the primary GrayDR entry point, and packaged seed loading.
The package seed is copied only when `engine.yaml` is absent, so packaging does
not overwrite an existing user file.

The exact `user-configuration-foundation-final-gate` run built 20 affected
test targets plus GrayDR, passed all 165 tests, passed tooling at 81 runs/298
assertions, and passed offscreen GUI smoke. The smoke process exited cleanly.

The completed real-service vertical slice passed the exact
`configuration-studio-release-0.1.77` gate: 61/61 targets built, 483/483 tests
passed across 58 test executables, tooling passed 84 runs/305 assertions, and
the complete replay/capture/memory/matcher/load/link/GUI laboratory passed.
Packaged EngineHost smoke and a 101-file SHA-256 manifest passed before the
isolated `engine-lab-0.1.77-configuration-studio-v1-20260811` package was
promoted.

## Evidence boundary

The corpus counts are confirmed against current Ruby source. The provider and
overlay boundary, frontend-neutral ConfigurationService contract, bounded
production YAML adapter, explicit single-file store, typed global/character
service/schema, real Configuration Studio persistence integration, and
non-destructive package seed are implemented and offline-tested. The current
field proves the vertical mechanism but is not yet consumed by scripts. The
read-only SQLite game-data runtime adapter is now implemented independently.
Account/workflow/preset scopes, legacy consolidation, session/durable stores,
Lua exposure, broad production schemas, and live use are not yet implemented;
their public design remains provisional.

The first shared game-data prerequisite is now implemented independently: a
Core-only typed `GameDataService` contract and bounded query/result policy. Its
red-first harness passes 9/9 for exact spell lookup, keyset pagination,
count/byte/order/continuation enforcement, explicit missing-versus-failure
semantics, and storage/frontend neutrality. No runtime storage adapter, shared
cache, package asset, or Lua exposure was claimed at that checkpoint. See
`ENGINE_GAME_DATA.md`.

The next game-data construction slice is now also implemented outside the core
boundary. The permanent builder converts all currently observed spell fields
into a typed, indexed SQLite schema, rejects unknown/duplicate/malformed input,
publishes atomically, validates corruption and versioning through immutable
read-only opens, and emits structured evidence. The real 379-spell source
builds twice to the same artifact hash in every full gate. Current schema v2
adds a deterministic sort ordinal and produces a 135,168-byte artifact. This
builder remains development/package tooling.

The next red-first slice is also complete: `SqliteGameDataService` implements
the storage-neutral contract over one private immutable/thread-confined
connection. Its 10/10 harness proves exact name/abbreviation lookup, filtered
keyset pages, generation/query-bound opaque continuations, named index plans,
teardown, failure mapping, and public boundary cleanliness. Full automation
also traverses all 379 real records through the adapter. The shared bounded
cache is now also implemented as a storage-neutral exact-lookup LRU with
256-entry/512 KiB defaults and immutable 4,096-entry/4 MiB ceilings. Its 10/10
harness proves count/byte eviction, generation reset, failure/page bypass, and
64-consumer sharing; the clean real-pack probe retained 5,976 accounted bytes,
added 4,096 private bytes, and measured 312 ns warm hits versus 67,777 ns
uncached. The packaged asset, EngineHost ownership/wiring, and Lua query API
remain unimplemented.
