# Engine Lab configuration storage and user experience

## Product decision

Engine Lab uses a GUI-first configuration architecture with storage chosen by
ownership and workload rather than forced uniformity:

```text
User-owned settings                         Shared game data
-------------------                         ----------------
Configuration Studio / EngineCtl / Lua      bounded native Lua queries
                  |                                      |
       typed ConfigurationService                  GameDataService
                  |                                      |
       validated in-memory revision          read-only SQLite data pack
                  |
             engine.yaml
```

GrayDR's Configuration Studio is the primary user interface. One standard,
hand-editable `engine.yaml` document is the durable source of truth for
user-owned settings only. TOML is not part of the design.

Large shared/read-heavy reference data is evaluated separately. Spells,
creatures, towns, recipes, items, forage data, and similar shipped records live
in a versioned read-only SQLite game-data pack. They are not copied into
`engine.yaml` merely because "single source of truth" is used for user settings.

Both services are frontend-neutral. Engine core, YAML parsing, SQLite queries,
validation, and persistence do not receive Qt Widgets or GrayDR GUI objects.
Lua receives typed logical APIs, never arbitrary filesystem paths or SQL.

## Standing interpretation rule

"Single source of truth" and similar simplifying phrases apply only to
user-owned settings unless the user explicitly broadens them. Shared, large,
or read-heavy data always receives its own storage, memory, query, update, and
packaging analysis. It is never swept into a user file by default.

## User-owned settings: one YAML authority

One host-owned YAML document, referred to as `engine.yaml`, contains the
complete durable user configuration graph: schema version, global defaults,
account and character settings, workflow settings, named presets, and optional
sparse user overrides of shipped data. Authentication credentials remain in
their separate protected security store and are never written to this file.

Packaged defaults may create or upgrade `engine.yaml`, but production does not
merge multiple live user-setting files. Legacy Lich profiles are consolidation
inputs used to construct the canonical document; after conversion they are not
additional runtime authorities.

Temporary command-line and workflow overrides remain in
`ConfigurationOverlay`. They are sparse, character/workflow-local, and do not
persist merely because a script read or changed its local snapshot. An
explicit durable save is the only user-setting write path.

### ConfigurationService lifecycle

The user-setting service follows a strict read-on-load, write-on-save model:

1. At startup, read the complete YAML file into a temporary parse tree.
2. Parse and validate that tree without changing active state.
3. Publish one immutable in-memory revision only after the whole user document
   is valid. All characters share that revision and use sparse local overlays.
4. Read from memory during normal operation. Do not poll, watch, or reparse the
   file per script, character, setting, or command.
5. On an explicit Configuration Studio **Reload**, repeat the temporary
   parse/validate step and replace the active revision only if it succeeds.
6. On **Save**, validate the complete candidate document, serialize the entire
   canonical YAML document, atomically replace the file, and publish the new
   in-memory revision only after the write succeeds. Save never performs
   line-level patching or a three-way merge.

The implementation should use whole-file safe replacement semantics such as
Qt Core's `QSaveFile`: the logical operation is a complete overwrite, while a
failed write leaves the previous on-disk file intact.

There is deliberately no live synchronization. A hand edit becomes active
only after startup or explicit Reload. A GUI Save writes the current in-memory
candidate as the complete user-setting authority and supersedes external edits
made since the last successful load. Configuration Studio must make Reload and
Save behavior clear and confirm before Reload discards unsaved GUI edits.

### Fail-safe handwritten YAML

Power users may edit `engine.yaml` with an ordinary text editor using standard
YAML. The format must not depend on a proprietary DSL, SQL, TOML, or a GUI-only
encoding. The schema and examples should favor readable mappings and sequences.

The C++ YAML adapter must catch parser exceptions and reject malformed input
without crashing EngineHost or GrayDR. Diagnostics returned through
`ConfigurationService` must be safe, concise, and useful in the UI: filename,
line and column when available, and a plain-language reason such as malformed
indentation, duplicate key, invalid type, or exceeded bound. Diagnostics must
not dump the complete file or secrets.

Failure behavior is explicit:

- If startup parsing fails, no partial user configuration becomes active.
  GrayDR remains usable enough to show the error and offer Reload after the
  file is corrected; configuration-dependent scripts do not start against
  guessed values.
- If an explicit Reload fails after a valid revision exists, retain that last
  known-good in-memory revision and report that the edited disk file was
  rejected.
- If validation or writing fails during Save, retain both the active revision
  and previous on-disk file and show the service error in Configuration Studio.

GUI Save produces deterministic canonical YAML. Handwritten values and
structure are supported, but comments, quoting style, and cosmetic formatting
are not guaranteed to survive GUI Save because the file is intentionally
rewritten from the validated in-memory model.

## Shared game data: read-only SQLite

The game-data pack contains versioned shipped records such as spells,
creatures, towns, recipes, items, crafting data, and forage data. It is a
product asset, not user-owned configuration and not an alternate authority for
user settings.

The runtime contract is intentionally narrower than a general database:

- The pack is built and validated by development/package tooling; production
  opens it read-only and never performs a user transaction or schema migration.
- Queries are keyed, indexed, paged, and bounded by record count and serialized
  bytes. There is no public "load every table" primitive.
- `GameDataService` owns prepared statements and maps rows to typed native
  records. Lua receives requested records, bounded result iterators, or native
  handles, never SQL and never full-table materialization.
- Shared immutable results may be cached by pack generation and logical key.
  Cache entries are count/byte bounded and shared by all characters in the
  EngineHost process.
- A missing, corrupt, incompatible, or wrong-version pack produces an explicit
  startup/service error. It cannot silently fall back to cloning all source
  YAML into every Lua state.
- Optional user changes to shipped data are sparse overrides in `engine.yaml`;
  the packaged SQLite file remains immutable.

The source format used to build the pack may remain validated developer YAML or
another maintainable source representation. That build-time source is not
loaded by production Lua states and is not a second live user-setting source of
truth.

## Schema before storage

Every public user setting has stable schema metadata: value type, null/default
policy, constraints, scope/inheritance, display/help/editor metadata, schema
version, deprecation/migration behavior, and authorized write paths. Every
public game-data query has a typed input/output schema, ordering rule, result
bound, and missing-record behavior.

The schemas, not YAML spelling, SQLite layout, or GUI widgets, define public
correctness. Invalid YAML loads/saves never publish partial user configuration;
invalid or oversized game-data queries fail without retaining unbounded state.

## User experience

Routine user configuration is done in GrayDR's Configuration Studio. Schema
metadata generates a safe baseline editor with searchable sections, controls
appropriate to each type, immediate plain-language errors, defaults,
inheritance source, effective-value preview, dirty state, Reload, Save, and
Revert. Direct YAML editing remains a first-class power-user path.

For ordinary settings, the Studio is schema-driven rather than hand-coded per
field. Adding, removing, relabeling, reordering, documenting, constraining, or
changing a setting among supported Boolean, Integer, Text, and Choice types
must not require GUI source changes. The current fake-service harness proves
add, type-change, and removal behavior. GUI code is appropriate only when the
schema gains a genuinely new editor primitive, a compound domain-specific
editor, dynamic cross-field interaction, or a new navigation/scope concept.
Unknown handwritten YAML keys are not automatically public settings: a field
must have typed schema metadata before the Studio exposes it. Future
script-declared schemas must register through that same service boundary rather
than adding one-off widgets.

Complex built-in workflows receive specialized editors over the same service.
Combat training is expected to be the most complex migration and must have a
purpose-built plan editor for policies, phases, training goals, weapons,
creature tactics, abilities, safety, loot, and recovery. The generic editor is
a completeness fallback, not the intended combat user experience.

Future equipment-oriented Studio slices should include optional in-game
discovery rather than requiring users to transcribe parser references. Before
designing that slice, review the existing
`scripts/custom/inventory-spreadsheet.lic` implementation as the behavioral
reference for inventory/category capture, exact item-ID correlation, and
adjective/noun parser-reference discovery. Adapt those proven outcomes to the
engine's typed inventory and command path instead of inventing a second
discovery system or blindly porting the Ruby implementation. The resulting UI
should present detected gear for review and use it to populate choices such as
weapons to train; detection must not silently overwrite saved configuration.
This is a deferred plan item, not part of the current storage-layer slice.

Configuration Studio remains the primary first-class interface, not a later
wrapper around a completed parser. Parser/service-only work may reach an
internal test checkpoint, but it does not advance configuration user-readiness
until the corresponding Studio workflow passes its GUI acceptance harness.
This statement concerns settings. It does not claim that the current Engine
Sessions dock is a usable gameplay frontend; full-size per-character gameplay
surfaces remain separate frontend work documented in `ENGINE_UI.md`.

## Efficiency and safety requirements

### User settings

- Parse one user YAML file at startup and explicit Reload only. Normal reads
  use one shared immutable document; do not create one parsed copy per
  character or Lua state.
- Save is infrequent whole-document work. Serialization and disk I/O occur only
  on explicit durable save, never on reads or sparse overlay writes.
- No watcher, polling timer, worker, history, or cache is created per key,
  character, or script.
- Bound input bytes, syntax nodes, depth, mapping/sequence counts, key/scalar
  sizes, emitted output, overlays, and retained revisions using representative
  consolidated user-setting fixtures before freezing limits.

### Shared game data

- Open one bounded read-only SQLite connection per execution thread that needs
  it, not per character, script, query, or setting.
- Use prepared statements, indexes, explicit query/result limits, pack-version
  checks, and read-only enforcement.
- Never copy the complete pack into `engine.yaml`, a Lua table, or each
  character runtime. Materialize only bounded requested results.
- Measure process-wide cache size, per-query temporary bytes, repeated-query
  CPU, cold/warm behavior, and 64-character access before the game-data API
  freezes.

Per-character retained cost should remain a small scope/revision handle plus
touched user overlays and active bounded query results. Shared configuration
and game-data costs scale once per EngineHost process, not once per character,
and no retained collection may grow with session length.

## Harness-first implementation order

### User configuration track

1. **Studio shell and neutral contract - complete.** The fake-service GUI
   harness proves navigation, generated controls, validation messages,
   effective-value/source preview, dirty state, Save, and Revert without tying
   the GUI to storage.
2. **C++ YAML parser adapter harness - complete.** The 13/13 harness proves
   valid standard YAML, nested mappings/sequences, Unicode, bounded
   anchors/aliases, duplicate-key rejection, indentation/syntax diagnostics,
   hostile input and emitted-output limits, exception containment,
   deterministic serialization, and round trips.
3. **UserConfigurationStore load/reload/save harness - complete.** The 12/12
   harness proves bounded startup load, complete-candidate publication,
   last-known-good retention, explicit Reload, deterministic whole-file
   serialization, atomic replacement, revision publication, and absence of
   watchers/polling.
4. **First complete GUI/YAML slice - implemented and focused-tested.** The
   typed Core-only service and combined real-Studio harness prove GUI edit ->
   Save -> file -> restart, hand edit -> Reload -> GUI, malformed hand edit ->
   clean UI error with last-known-good retention, failed-write retention,
   global/character inheritance, stale-edit rejection, and package seed
   deployment without overwriting an existing `engine.yaml`. Global Studio is
   reachable from Settings; the development session dock can open the selected
   character scope.
5. **Provisional read-only Lua access - complete in source.**
   `dr.settings.get(field_id)` resolves the running character's typed effective
   value through the same shared service used by Configuration Studio. It does
   not expose YAML, paths, diagnostics, bulk snapshots, writes, or a second
   configuration authority. The standalone harness covers strict bounds,
   sanitized failures, and malformed native values; the runtime harness proves
   one service shared across 64 distinct character scopes.
5b. **Named hunts - complete in source (2026-09-08).** A hunt is a third,
   innermost settings layer at `characters.<id>.hunts.<hunt>` (same shape as
   a character branch; any field). Scope id `character:<id>/hunt:<hunt>`
   resolves hunt → character → global → default with the same schema-aware
   merge (`map` replaces, `object` inherits per property). The Studio's
   "Hunt:" picker edits that layer with the character's effective values as
   the inherited column; `Add hunt / Rename / Remove` edit the list. Hunt
   names are letters, digits, `-`, `_` (≤64 bytes). master-train's
   `hunt <name>` step activates the layer for the whole step through
   `dr.settings.activate_hunt`. Gear and Master Train stay character-level.
6. Expand as GUI-visible vertical slices: account/workflow/preset scopes,
   broader built-in schemas, revisions/undo, legacy profile consolidation,
   script-declared typed settings, and the specialized combat-plan editor.

### Shared game-data track

1. **Typed service contract - complete.** The Core-only `GameDataService` and
   query policy define exact typed spell lookup plus bounded, deterministic
   keyset pages independently of `ConfigurationService`. The 9/9 harness
   rejects invalid request and response shapes and proves no SQL/GUI/storage
   type enters the public contract.
2. **Deterministic spell-pack builder - complete.** The 8/8 harness proves
   complete typed source conversion, schema/version/application identity,
   named indexes, byte-identical output, source digest/generation, duplicate
   and schema-drift rejection, atomic publication, corruption diagnostics, and
   immutable read-only opening. The permanent CLI builds the real 379-spell
   corpus twice and validates identical hashes in every full gate.
3. **Read-only runtime storage adapter - complete in source.** The 10/10
   harness proves exact and filtered keyset-paged queries, fixed generation/
   query-bound continuation tokens, exact/page/filter index plans, strict
   response bounds, connection teardown, failure mapping, thread confinement,
   and public-boundary neutrality. Full automation traverses the real
   379-record pack through the adapter. Package deployment remains separate.
4. **Shared bounded cache and 64-consumer probe - complete in source.** The
   10/10 harness proves exact/negative deduplication, LRU count/byte eviction,
   immutable hard ceilings, generation invalidation, failure/page bypass, and
   one 16-entry cache shared across 64 consumers. The real-pack gate records
   accounted/private bytes and cold/warm/uncached CPU on every run.
5. **Immutable package deployment and shared runtime ownership - complete.**
   EngineHost owns one packaged adapter/cache, all character runtimes share its
   storage-neutral service, and the isolated manifest requires the validated
   pack plus Qt SQL runtime files without exposing paths publicly.
6. **Provisional bounded Lua queries - complete in source.**
   `dr.game_data.spell` and `dr.game_data.find_spells` expose strict typed
   exact/page operations through a dedicated storage-neutral module. The 9/9
   harness rejects SQL/path/unknown options, invalid UTF-8, implicit type
   coercion, unbounded requests, and malformed service results; 64 states
   share one cache and 500 collected page calls leave no session-length result
   history.
7. Integrate optional sparse `engine.yaml` overrides without mutating the pack
   or cloning its contents.

Each track remains harness-first, but GUI work is not blocked on completing the
entire game-data pack. A parser/service test alone is not a Configuration Studio
milestone, and a SQLite pack test alone is not proof of Lua efficiency.

## Current boundary

`ConfigurationProvider`, `ConfigurationOverlay`, the frontend-neutral
`ConfigurationService` contract, bounded `UserYamlAdapter`, explicit
`UserConfigurationStore`, typed `UserConfigurationService`, built-in schema,
and real Configuration Studio persistence path are implemented and tested. The
fake-service Studio harness passes 9/9, the YAML adapter 13/13, the store 12/12,
the typed service 12/12, and the combined real-service Studio 10/10. The strict
corpus audit passes 10 profile and 30 data source files with zero issues. Qt
5.12.12 on RYZEN already supplies QtSql and the qsqlite driver.

The packaged seed is canonical but deliberately minimal. The only current
built-in field, provisional `character.home_town`, proves persistence,
inheritance, schema-driven UI, and typed `dr.settings.get` access; it is not yet
consumed by gameplay logic. Independently, the read-only SQLite game-data
runtime service
is owned by EngineHost, shared by every character runtime, and exposed through
the provisional bounded `dr.game_data` spell lookup/page API. Sparse game-data
overrides, legacy profile consolidation, account/workflow/preset scopes,
revisions/undo, broad schemas, and the
specialized combat-plan editor remain unimplemented.
Existing profile keys remain migration evidence, not automatic public-schema
commitments; obsolete knobs can be dropped and known game facts can later move
to native rules or shared data without altering this storage boundary.

The exact first-slice release gate built 61/61 targets and passed 483/483 tests
across 58 executables, plus the complete offline DevLab and GUI matrix. The
packaged bridge and 101-file manifest passed before promotion of
`engine-lab-0.1.77-configuration-studio-v1-20260811`.

The independent game-data track now has both its Core-only bounded contract and
its separate deterministic development-side spell-pack builder. Current schema
v2 produces a 135,168-byte typed/indexed artifact from the real 379-record
source; repeated builds have identical hashes, and validation uses an immutable
read-only open. `SqliteGameDataService` now serves that artifact through exact
and filtered bounded keyset queries; its 10/10 harness and real-corpus traversal
are green. `CachingGameDataService` now provides the shared exact-lookup LRU;
its 10/10 harness and 64-consumer real-pack measurement are green. The latest
clean run retained 5,976 accounted bytes/4,096 private bytes and measured 312
ns warm hits versus 68,392 ns uncached. The 7/7 packaged-runtime harness and
5/5 coordinator runtime harness now prove fixed immutable deployment, clean
teardown, and one service shared by 64 real character runtimes. The separate
9/9 Lua harness now proves strict bounded exact/page access, one cache shared by
64 Lua states, and nonaccumulating repeated page results. See
`ENGINE_GAME_DATA.md`.

The user-settings Lua path is now implemented independently of game data.
`ConfigurationService::lookup` supplies one effective field without creating a
full schema/value snapshot; `UserConfigurationService` resolves that field
directly from the one validated document. Each Lua module retains only a
non-owning service pointer and its character scope. The 7/7 standalone harness
performed 6,400 reads across 64 Lua states with zero snapshot calls; after Lua
collection, total allocator growth was 58,432 bytes (913 bytes/state). The
production service also completed 6,400 direct reads with no retained scope
registry. The affected gate built 36/36 targets and passed 274/274 tests across
32 selected executables, then passed real game-data, DevLab, and GUI smoke.
The API and the current one-field schema remain provisional.
