# GrayDR Engine Lab Tool

This local tool owns the repeatable Qt/MinGW workflow on RYZEN. It invokes
qmake, MinGW make, QtTest executables, and the isolated `--engine-lab` GUI
smoke test directly, without nested PowerShell command construction.

Examples from this directory:

```text
Engine Lab Tool.cmd backup-files C:\LUAScriptEngine\Codex\work\graydr-engine-lab-source\engine\enginesession.cpp
Engine Lab Tool.cmd backup-worktree
Engine Lab Tool.cmd doctor
Engine Lab Tool.cmd test-tool
Engine Lab Tool.cmd plan-changed
Engine Lab Tool.cmd plan-changed graydr-engine-lab-source/engine/sessionstate.cpp
Engine Lab Tool.cmd check-changed --tree focused-changed --dedicated
Engine Lab Tool.cmd all --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd all --tree dedicated-gate --dedicated
Engine Lab Tool.cmd build-tests --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd build-tests --tree rebuild-0.1.64-devlab-release --target engine-combat
Engine Lab Tool.cmd build-tests --tree focused --target engine-response,engine-transport,engine-headless
Engine Lab Tool.cmd build-engine --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd build-devlab --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd game-data-pack-smoke --tree game-data-pack-focused
Engine Lab Tool.cmd devlab --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd devlab-scale --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd scale --tree rebuild-0.1.64-devlab-release --dedicated
Engine Lab Tool.cmd script-api-audit --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd configuration-corpus-audit --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd map-corpus-audit --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd map-action-audit --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd map-pack-smoke --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd map-runtime-smoke --tree rebuild-0.1.67-response-foundation
Engine Lab Tool.cmd test --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd test --tree rebuild-0.1.64-devlab-release --target engine-combat
Engine Lab Tool.cmd test --tree focused --target engine-response,engine-transport,engine-headless
Engine Lab Tool.cmd build-gui --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd gui-smoke --tree rebuild-0.1.64-devlab-release
Engine Lab Tool.cmd all --tree rebuild-0.1.64-devlab-release --package engine-lab-20261202-225547
Engine Lab Tool.cmd bridge-smoke --package engine-lab-20261202-225547
Engine Lab Tool.cmd verify-package --package engine-lab-20261202-225547
Engine Lab Tool.cmd finalize-package --tree rebuild-0.1.64-devlab-release --package engine-lab-20261202-225547
Engine Lab Tool.cmd package --tree rebuild-0.1.64-devlab-release --package engine-lab-20261202-225547
Workflow Live Validation.cmd --ack-live --package C:\LUAScriptEngine\Codex\work\graydr-engine-lab-package\engine-lab-20261202-225547 --profile C:\Ruby4Lich5\Lich5\Codex\work\graydr-engine-lab-package\profiles\default\client.ini --character Luxur --character croflux --report C:\Ruby4Lich5\Lich5\Codex\staging\workflow-live-validation.json
Travel Live Validation.cmd --ack-live --package C:\LUAScriptEngine\Codex\work\graydr-engine-lab-package\engine-lab-20261202-225547 --profile C:\LUAScriptEngine\Codex\work\graydr-engine-lab-package\profiles\default\client.ini --character Brachius --destination 1040038 --report C:\LUAScriptEngine\Codex\staging\travel-live-validation.json
Skills Live Validation.cmd --ack-live --ack-private-capture --package C:\LUAScriptEngine\Codex\work\graydr-engine-lab-package\engine-lab-20261202-225547 --profile C:\Ruby4Lich5\Lich5\Codex\work\graydr-engine-lab-package\profiles\default\client.ini --character Luxur --character croflux --character Matza --character Dehaka --report C:\Ruby4Lich5\Lich5\Codex\staging\skills-live-validation.json
```

The tool uses the fixed local Qt root configured by the Engine Lab handoff. It
also generates and incrementally builds the official PCRE2 10.47 16-bit static
library from `Codex\sources\pcre2-10.47` with Unicode enabled and JIT disabled;
all consuming qmake projects receive the same generated header and library
paths automatically. No separate CMake installation or manual dependency
build is required. The tool keeps logs beneath the selected isolated build
tree. It never starts or sends
commands to DragonRealms sessions. `all --package` and `package` run the same
fail-fast validation pipeline: doctor, orchestration tests, script API audit,
configuration corpus audit, DR map corpus audit, the value-free map
action-form inventory, production/test/tool builds, the complete offline
test matrix, deterministic real-corpus spell-pack build/immutable validation,
deterministic real-corpus travel-pack build/immutable validation (packaged as
`game-data/travel-map.sqlite3` and required by package verification),
DevLab, GUI build, and a fail-closed GUI smoke. Doctor aborts before
expensive work and also
audits Qt runtime-safety initialization in every parser-capable entrypoint.
It also verifies that every manually enumerated Lua project includes the
optional compatibility module implementation and header.
Tests collect all target failures within their stage; every other stage aborts
immediately. A package is then created under an
`.incomplete-*` name, smoke-tested through its packaged EngineHost, hash/file-set
verified, and only then promoted atomically to its final non-overwriting name
and recorded in the source-of-truth version files. Failed verification leaves
an explicitly incomplete directory for diagnosis, never a final package. The
`--target` option accepts a comma-separated focused set for both `build-tests`
and `test`, so impacted matrices do not require repeated wrapper invocations.
`plan-changed` reads staged, unstaged, and untracked Git paths by default and
recursively resolves each target's `.pro`/`.pri` declarations. Optional paths
relative to the Git root model a proposed change without editing it.
`check-changed` runs doctor, tooling tests, any relevant script, configuration,
or map corpus audit, affected builds/tests, DevLab, and GUI smoke in fail-fast order. Fixture changes
always route through DevLab; GUI changes route through GUI smoke; a compilable
source file with no declared target aborts instead of silently claiming
coverage. This focused workflow does not replace `all` at a commit checkpoint.
Independent qmake/make targets use a bounded two-worker pool by default while
each make retains `-j2`. Override the outer bound with `--target-jobs 1..8` and
the inner make bound with `--jobs`. Use `--live-safe` while game sessions are
active to force both levels to one worker without changing or inspecting those
sessions. On a RYZEN host dedicated to the Engine Lab, `--dedicated` applies the
measured six-target/four-make-worker preset without repeating both numeric
options. `--dedicated` and `--live-safe` are mutually exclusive. Doctor and dependency audits finish before
workers start. On the first target failure the pool stops dequeuing new work,
lets only already-running targets exit, and aborts the stage; tests and all
later stages do not run. An automatically named build tree is fixed for the
lifetime of one tool invocation.

`game-data-pack-smoke` builds the permanent Core+Sql headless pack tool, then
converts the current `scripts\data\base-spells.yaml` twice into disposable
SQLite artifacts beneath the selected build tree. It requires both pack hashes
to match, validates one through an immutable read-only open, and emits bounded
source/pack digest evidence. The full `all`/`package` pipeline runs the same
smoke after the Qt tests. Dependency-aware checks route builder changes through
the pack harness, builder app, and real-corpus smoke automatically. This tool
does not alter the source YAML or a runtime package.

Map-consuming commands (`map-corpus-audit`, `map-action-audit`,
`map-pack-smoke`, `map-runtime-smoke`) share one default corpus location: a
native `data\DR` under the project root wins when it holds `map-*.json`
sources, otherwise they fall back to the community data inside
`Lich reference\data\DR`. `--map-root` still overrides either.

`map-corpus-audit` runs its standalone harness first and then validates the
latest `data\DR\map-*.json` (or an explicit `--map-root`) without retaining
room text or movement commands. Its bounded report records source identity,
room/edge counts, graph inconsistencies, value-type distributions, and maximum
field sizes. The full pipeline runs it before any build, changed-plan routing
selects it independently for analyzer edits, and packages retain the report as
`MAP_CORPUS.json`. The audit never moves a character or changes map data.

`map-pack-smoke` builds the permanent `EngineMapPackBuilder` travel-map
converter (ENGINE_TRAVEL.md slice 2), converts the latest `map-*.json` (or an
explicit `--map-root`) twice into disposable SQLite travel packs beneath the
selected build tree, requires both pack hashes to match, and validates one
through an immutable read-only open. Its evidence line records room/edge
counts, synthetic-key/excluded-edge/quarantined-action/dropped-tag
diagnostics, and both digests. The full `all`/`package` pipeline runs this
smoke after the game-data pack smoke, and new packages carry the validated
artifact as `game-data/travel-map.sqlite3`, where EngineHost loads it at
startup; dependency-aware checks route travel pack/runtime changes through
it automatically.

`map-runtime-smoke` is the ENGINE_TRAVEL.md slice-3 measurement gate. It
builds the converter and the `engine-travel-runtime` probe, converts the real
corpus once, then runs the shared-graph probes against that pack: a load
probe (load time, retained graph bytes), consumer probes at 1/6/64 characters
(idle and active per-consumer retained bytes, deterministic route-latency
statistics), and a storage-format comparison probe that plans the same
deterministic routes through the in-memory projection and through direct
SQLite adjacency queries, requiring identical answers. Evidence lines are
retained as `travel-runtime-report.jsonl` beneath the build tree; only sanity
ceilings (load time, retained bytes) abort. It never opens a game session.

`map-action-audit` is the companion value-free legacy action-form inventory
(the prerequisite census for the travel pack converter's typed action
classifier from `ENGINE_TRAVEL.md` slice 2). It runs its own standalone
harness first, then classifies every `wayto`/`timeto` value in the latest
`map-*.json` (or an explicit `--map-root`) by structural shape only —
`direction`/`go`/`climb`/`wait`/quoted-dialogue/compound-sequence and
numeric/null/string timing — and never copies a literal wayto/timeto string
into its report. Compound (semicolon-separated) values also get a
segment-count histogram and per-segment shape counts. The full pipeline runs
it immediately after `map-corpus-audit`, and packages retain the report as
`MAP_ACTION_INVENTORY.json`. The audit never moves a character or changes map
data.

Every production/test target qmake invocation explicitly selects one release configuration and
disables Qt's `debug_and_release` target-path rewriting. The tool parses the
generated `DESTDIR_TARGET` before make and rejects any executable destination
outside that target's own build directory. This prevents build-tree names that
contain `debug` or `release` from silently redirecting artifacts into a sibling
tree. Artifact discovery prefers that current single-release root and falls
back to historical `release\` layouts only for older build trees.

The `devlab` stage validates fixture provenance and hashes, performs
18 whole/one-byte/seeded parser replays with expected-state assertions, records
Lua-runtime memory and cached native-match throughput, then launches 25
independent localhost-only six-connection burst-load processes. Any child
failure aborts the stage immediately; the aggregate records minimum throughput
and maximum elapsed time in `devlab-report.jsonl`. The report is retained in
validated packages for
native `EngineDevLab compare-reports` comparisons. Profiles, logs,
snapshots, and build debris are excluded. Before
updating `ENGINE_STATUS.md` and these examples, the tool applies the same
Git-aware backup rule under `D:\LUABackup`.

`scale` is the repeatable, offline many-character gate. It runs doctor and the
tooling harness first, builds the real workflow-Lua and DevLab targets, proves
64 distinct `CharacterRuntime`/Lua identities with 63 ordered coordinator
messages, keeps 64 character-specific scripts active across different math,
table, string, and branching workloads, then measures 64 real Lua states and
five fresh localhost-only 64-connection/100-message loads. It writes
`devlab-scale-report.jsonl` beneath the selected build tree and fails at the
first bad stage. `devlab-scale` reruns only the memory/load measurements against
an already-built tree. Neither command connects to DragonRealms. These are
offline scale measurements; the separate acknowledged live harness remains the
authority for the current four-real-session evidence level.

`backup-files` accepts one or more absolute paths or paths relative to the
project root. It rejects missing files and paths outside that root. A clean
Git-tracked file is skipped because `HEAD` already preserves it. Modified,
staged, untracked, and non-repository files receive collision-safe timestamped
copies in `D:\LUABackup`; a byte-identical existing backup is reused instead of
copied again. Generated build-tree files and package binaries are skipped.

`backup-worktree` is the major-checkpoint/disaster-recovery command. It creates
a verified bundle of all Git refs, a binary patch, exact copies of every
modified or untracked file, Git status, the root HANDOFF/project doctrine and
shared Lich/GrayDR knowledge base, and a manifest under `D:\LUABackup`.
Use it before a large coordinated change and at wrap-up while this repository
has no remote. It complements `backup-files`; it does not justify backing up
build output.

`Workflow Live Validation.cmd` is the explicit, separately authorized live
gate. It refuses to run without `--ack-live`, copies a validated package into a
disposable `Codex\staging` directory, imports the existing DPAPI-protected
Engine Lab profile only into that disposable copy, and always closes the host
and deletes the copy before writing its result. The source package, stable
runtime, profile, normal scripts, and GrayDR are never modified. Its
base gate proves prompt-ready authentication, exact-target mailbox delivery,
one bounded timeout, acknowledged fenced handoff, and lifecycle cleanup when a
lease owner is stopped. It also runs cooperative `resume` and `finish_current`
policies on two distinct sessions. Repeat `--character` from two through eight
times. With three or more characters it proves every participant can send to
one named authority and that all same-resource waiters acquire in request
order with strictly increasing fencing tokens. It sends no gameplay command. A
secret-free JSON report may be retained with `--report`; raw host output and
the temporary credential copy are not retained by the normal path. This live
gate is never invoked by `all`, `package`, or another offline command.
It also refuses an already occupied bridge port instead of attaching to a host
it did not launch.

`Travel Live Validation.cmd` is the explicit, separately authorized travel
gate (ENGINE_TRAVEL.md slice 6). It refuses to run without `--ack-live`,
stages a validated package into a disposable `Codex\staging` copy, imports
the protected profile only into that copy, and always closes the host and
deletes the copy before writing its secrets-free `--report`. Its default
readiness mode opens the named saved characters (one through four),
verifies prompt-ready state, and runs one bounded `dr.travel` probe per
character — resolving the character's current room against the shipped
travel graph, planning a route to `--destination`, and confirming idle
status — while sending NO movement command. Supervised movement requires
the additional `--ack-move` acknowledgment, exactly one character, and the
user-approved route/safety plan: it starts one `dr.travel.start` attempt,
polls typed status through the bridge, aborts (with `dr.travel.cancel`) on
any `--abort-status` response category (default `wrong_room` and
`disconnected`) or on `--movement-timeout`, and records every poll in the
report. Movement never includes combat and is never invoked by an offline
command.

`Skills Live Validation.cmd` is the separate noncombat current-protocol gate
for provisional typed skills. It requires both `--ack-live` and
`--ack-private-capture`, copies the selected package and protected profile into
disposable staging, and opens only the explicitly named saved characters. Each
character's private recorder is armed synchronously after EngineHost has
journaled the session key and frontend handshake but before it flushes the
socket. Capture therefore includes the initial server stream without
backfilling authentication or session-key traffic. The gate then sends one
`exp all 0` command per character, requires a prompt-bound response, validates
the complete bounded typed state, and executes a Lua
snapshot/case-insensitive-get consistency probe. Private raw
captures, host output, scripts, and copied credentials are removed with the
stage. The optional retained JSON contains only counts, field/tag names,
canonical value shapes, and aggregate state evidence; it never contains skill
names, raw output, credentials, or capture payloads. This gate is never invoked
by an offline build or package command.

The permanent `engine-lua-output-safety` target runs large single and burst
`dr.log` probes in disposable child processes. It measures the real runtime
signal path with a discard receiver, a flush-per-line file sink, and a local
EngineCtl subscriber that deliberately stops reading. The parent has a hard
10-second child boundary so output/backpressure experiments cannot wedge the
offline suite.

The permanent `engine-lua-native-allocation` target measures retained native
Lua string/table expansion in disposable child processes. It records elapsed
time, result size, execution-guard outcome, private bytes, and peak working set
for baseline and pressure-sized `string.rep`, `string.gsub`, and `table.concat`
cases, with the same hard 10-second parent boundary.

The permanent `engine-lua-native-cpu-safety` target measures low-allocation
standard-library work that can remain inside C, including Lua-pattern
backtracking and default-comparator table sorting. Adversarial calls run in
disposable children behind a two-second outer deadline.

The permanent `engine-lua-timer` target proves the bounded cooperative
duration wait independently of live game traffic. It covers immediate and
real event-loop deadlines, unrelated prompt isolation, sequential reuse,
stop/restart cleanup, two-character independence, invalid inputs, and recovery
on the same Lua engine.

The permanent Core-only `engine-configuration` target proves the shared
configuration-provider and sparse-overlay construction boundary without YAML,
filesystem, Lua, GUI, or persistence dependencies. It covers 100,000
non-retaining reads, two- and 64-character sharing/isolation, explicit
snapshots, null/removal behavior, retained-shell size, every write bound, and
atomic recovery.

The permanent `engine-lich-compat` target runs the real embedded Lua library
against a fake native `dr.command`. It proves the optional module's ordered
patterns, matched-string return, structured failure results, bounded option
mapping, retained native binding, and rejection of unsupported recovery or
roundtime-bypass policy before any EngineSession integration runs. Its fake
native history/watch bindings also prove the local Flags facade, captures,
boolean state, retained functions, and explicit evidence-loss handling.

The permanent `engine-response-watch` target exercises the C++ script-local
watch registry without Lua or GUI integration. It proves latest-match
replacement, independent reset, retention loss, invalid registration,
same-name replacement, owner capacity, boolean state, and teardown.

The permanent `engine-lua-file-safety` target measures ordinary local
`io.open`, `loadfile`, and `dofile` paths, then presents connected Windows
named pipes to every retained loader path in disposable children. Its parent
deadline made the original native stall measurable without wedging the suite;
the accepted policy must reject those paths visibly and recover on the same
Lua state before that deadline.

The permanent `engine-state-projection-safety` target builds large synthetic
typed state without parser or live-game traffic, then measures direct structured
JSON, Lua `dr.state`/inventory/search, and EngineCtl state-response paths in
disposable children. It records cardinality, serialized bytes, elapsed time,
allocator use, socket overflow, and process-memory growth.

The `script-api-audit` command first runs its standalone synthetic harness and
then parses and lexes every `.lic` and `.rb` file under the local `scripts`
tree. It records
native/custom usage of command-response helpers, passive waits, response
history, persistent flags, hooks, regex operations, options, captures,
lookarounds, anchors, interpolation, and whether actual `bput` calls consume or
ignore their matched-string return in `script-api-census.json` under the
selected build tree. `all` and `package` run this audit automatically, and new
packages retain the report as `SCRIPT_API_CENSUS.json`. Use `--scripts-root`
only when intentionally auditing another fixture corpus. Persistent-flag
metrics include operation counts, literal/dynamic names and matchers, regex case
policy, maximum matchers per registration, and maximum literal matcher UTF-8
bytes so native limits can be tied to measured production use.
The same report contains 20 broad `api_families` with aggregate/member counts,
native/custom scope, selected unqualified helpers, and qualified receiver
methods so settings, objects, hooks, maps, skills, spells, GUI, and specialized
DragonRealms libraries remain visible in the permanent evidence.
Its `configuration_usage` section separately measures merged profile calls,
base-data calls, returned members, and mutable store operations/keys. This
keeps profile snapshots, session state, and durable state from being designed
as one undifferentiated compatibility table.

The `configuration-corpus-audit` command first runs its synthetic analyzer
harness, then walks the authoritative `scripts/profiles` and `scripts/data`
YAML syntax trees. Its JSON contains filenames, aggregate bytes/shape, and
bounded diagnostics only—never configuration scalar values. Parse failures,
duplicate or non-scalar keys, unresolved aliases, multiple documents, missing
includes, and include cycles make the command fail before compilation. Use
`--profiles-root` and `--data-root` only for intentional fixture corpora. `all`
and `package` run this audit after `script-api-audit`; new packages retain the
result as `CONFIGURATION_CORPUS.json`.

The DevLab stage also runs a fail-fast synthetic capture workflow before the
memory and load benchmarks. It creates a private bidirectional capture in a
temporary build directory, sanitizes it with a reviewed same-length redaction
plan, promotes it into a temporary copy of the fixture corpus, and validates
the resulting manifest. No live connection or retained private artifact is
used.

For deliberately reviewed private artifacts, the native commands are:

```text
EngineDevLab.exe sanitize-capture --acknowledge-reviewed-plan --input PRIVATE.jsonl --plan PLAN.json --output SANITIZED.jsonl
EngineDevLab.exe promote-capture --acknowledge-reviewed-promotion --capture SANITIZED.jsonl --review REVIEW.json --manifest MANIFEST.json
```

For an intermittent parser-load failure, rerun one bounded child with explicit
lifecycle and Windows crash-stack instrumentation:

```text
EngineDevLab.exe load --connections 6 --messages 100 --trace-lifecycle
```

Tracing is diagnostic and opt-in; the ordinary gate remains representative of
the release execution path and relaunches fresh child processes automatically.

Sanitization staging cannot write directly beneath `tests/fixtures`; promotion
is the only path into that corpus. Neither command is part of live capture and
neither grants permission to connect to DragonRealms.

`test-tool` runs every `test_*.rb` tooling harness in one process. That includes
the orchestration coverage for stage order, doctor fail-fast behavior, GUI
failure handling, and package promotion, plus the disposable live-workflow
client/staging tests. `all` and `package` run those non-live harnesses
automatically before expensive builds.

The individual `bridge-smoke` and `verify-package` commands remain available
for focused reruns. The smoke starts only the staged EngineHost on an ephemeral
localhost port and cleans up its synthetic profile and process afterward.
`finalize-package` idempotently resumes that verification and recording tail
for an existing staged package after an interrupted run.
