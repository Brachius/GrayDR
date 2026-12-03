# Engine Lab Build Automation

## Build-worker contract

The Engine Lab tool runs doctor, source/dependency audits, and the cached
PCRE2 dependency check before starting target workers. Independent qmake/make
targets then use a bounded outer worker pool; each target keeps its own build
directory and qmake/make logs.

Defaults are two concurrent targets and two MinGW jobs inside each make. The
outer bound is configurable with `--target-jobs 1..8`, and `--target-jobs 1`
retains serial behavior. Test execution, DevLab, packaging transitions, and GUI
smoke remain ordered stages.

When a target fails, the pool records the first failure, stops dequeuing new
targets, waits only for targets that were already running, and re-raises the
original failure. Tests and later stages do not start. This is bounded
stage-level fail-fast behavior; it does not force-kill a compiler that is
already writing its own target artifacts.

The automatically generated build-tree name is memoized for one tool process.
A run that crosses a wall-clock second can no longer scatter its targets among
multiple timestamp-derived trees.

## Qmake output isolation

Qt 5.12's `exclusive_builds` compatibility logic rewrites directory strings
that contain the words `debug` or `release`. A fresh tree named
`native-cpu-debug-gate-20260811` therefore generated release Makefiles whose
`DESTDIR_TARGET` pointed into the sibling
`native-cpu-release-gate-20260811` tree. Engine targets and all 345 tests built
and passed, but the GUI deployment correctly failed because no executable
existed in its current tree. This was deterministic qmake path rewriting, not
a compiler, source, cache, or live-session failure.

The permanent tool now passes `CONFIG-=debug_and_release`,
`CONFIG-=debug_and_release_target`, and `CONFIG+=release` to every target qmake
invocation. It then parses the generated Makefile before make and aborts if
`DESTDIR_TARGET` does not resolve to the expected executable inside the
target's own directory. Tests prefer artifacts in the new single-release root
and fall back to the historical release subdirectory, preserving existing
build trees without allowing a stale historical executable to shadow a fresh
one.

## Evidence

The tooling harness passes 42 runs/152 assertions. Dedicated fixtures prove:

- the configured worker ceiling is honored;
- no queued target begins after the first observed failure; and
- an implicit build-tree path remains stable for the invocation lifetime;
- qmake is constrained to one release configuration; and
- generated executable destinations cannot escape their target directory; and
- current single-release artifacts win over historical release-layout copies.
- the compatibility harness is part of every full test matrix; and
- every manually enumerated Lua project links the compatibility module.

A clean six-target sample using the same source, PCRE2 cache, and inner `-j2`
took 287,386 ms serially and 214,714 ms with two outer workers, a 25.3% wall-
time reduction while live GrayDR sessions remained untouched. All six parallel
artifacts then passed 31/31 tests.

The clean `parallel-full-gate-20260811` run compiled 50 production/test targets
with the default pool in 1,026,659 ms. Its separate single-target GUI build took
245,230 ms. The complete gate passes 47 targets/341 tests, six fixtures/18
replays/81 assertions, guarded capture promotion, memory/matcher/25-child load
checks, all application links, and GUI smoke. PID 10352 was absent after
cleanup.

The later `native-cpu-debug-gate-20260811` regression run deliberately retained
`debug` in the tree name. With the output-isolation fix, all 51 targets remained
inside that tree and built in 644,556 ms. The complete pipeline passes 48
targets/345 tests, 40 tooling runs/143 assertions, six fixtures/18 replays/81
assertions, capture promotion, memory/matcher/25-child load checks, every
application link, and GUI smoke. PID 8564 was absent after cleanup.

The qmake-output checkpoint changed development tooling only. It did not alter
engine, package, stable GrayDR, script, profile, or live-session behavior.

## Compatibility automation extension

The permanent script census now combines lexical coverage with syntax-tree
classification of actual `bput` calls. It reports used and ignored returns and
regression-tests symbol references, case subjects, receiver chains,
conditions, arguments, rescue/ensure/loop bodies, and ignored statements.
Current output is 1,966 calls, 1,007 used, and 959 ignored across 276 scripts.

`engine-lich-compat` is registered as a first-class test target. Doctor's
manual-project audit requires `lichcompatmodule.cpp/.h` in all eight `.pro`
files that directly enumerate `luaengine.cpp`; aggregate `core.pri` consumers
inherit it. This turns both the module test and its link wiring into permanent
automation rather than a manual checklist.

The fresh `lich-compat-gate-20260811` run built all 52 production/test targets
in 719,065 ms. Its pipeline passes 49 targets/364 tests, 42 tooling runs/152
assertions, the semantic script audit, six fixtures/18 replays/81 assertions,
capture promotion, memory/matcher/25-child load checks, all links, and GUI
smoke. PID 2184 was absent after cleanup.

The final post-review incremental `all` rerun rebuilt all 52 targets in 65,875
ms, repeated the 49-target/364-test and full laboratory matrix, and left GUI
smoke PID 11664 absent afterward.

## History and resource-mode extension

The census gate now emits semantic history-query counts in addition to `bput`
usage: 44 used/0 ignored calls, 25 filtered calls, and a maximum literal limit
of 400. The new `engine-response-history` standalone target is registered in
every complete build/test matrix, bringing manual PCRE2 project auditing to 12
projects.

`--live-safe` is a tested convenience mode that forces both independent target
workers and inner MinGW make jobs to one. It changes only build concurrency and
does not inspect, stop, or otherwise interact with game sessions. Explicit
`--target-jobs` and `--jobs` remain available for measured tuning, while the
default stays at two by two.

The tooling harness now passes 44 runs/158 assertions. The fresh
`history-gate-20260811` run built 53 targets in 387,767 ms and the complete
pipeline passed 50 targets/383 tests, six fixtures/18 replays/81 assertions,
capture/memory/matcher/load checks, every application link, and GUI smoke.

The final post-review incremental run rebuilt all 53 targets in 93,049 ms,
repeated the same test and laboratory matrix, and left GUI smoke PID 9740
absent after cleanup.

## Response-watch and corpus-bound extension

The permanent semantic census now reports complete `Flags` operation shape in
addition to the qualified registration count: registrations, reads, resets,
deletes, writes, capture reads, literal/dynamic matcher kinds, regex case
policy, maximum matchers per registration, and maximum literal matcher UTF-8
bytes, plus maximum registrations and total matchers per file. Its standalone
harness passes 2 runs/59 assertions.

`engine-response-watch` is a first-class standalone test target and the manual
PCRE2 project audit now covers 13 projects. The tooling harness passes 45
runs/160 assertions. The fresh `watch-gate-20260811` pipeline built 54 targets
with 8 outer workers and 4 inner jobs in 623,615 ms; all 51 executable targets
and 400 tests then passed, followed by the complete DevLab and GUI-smoke stages.
PID 6492 was absent after cleanup.

After the aggregate native-pattern safety review, the exact final source
rebuilt all 54 targets at 6×4 in 189,909 ms and passed 51 targets/401 tests plus
the complete laboratory matrix. GUI PID 3644 was absent after cleanup.

That clean timing is slower than earlier lower-concurrency full gates and is
recorded as an oversubscription result. Dedicated-machine operation removes the
need for `--live-safe`, but it does not make 32 simultaneous compiler jobs
efficient for many duplicate-source Qt targets. Keep the tested bounds
configurable and use a lower outer×inner product for future clean gates.
The measured 6×4 rerun was about 70% faster than 8×4 and is the current
high-throughput choice for this source-heavy matrix.

## Dedicated-machine preset

The measured 6×4 choice is now encoded as `--dedicated`; full and focused runs
no longer need repeated `--target-jobs 6 --jobs 4` entry. The preset changes
only build concurrency, remains separate from packaging/content decisions, and
is mutually exclusive with `--live-safe`. The original options hash is copied
before either preset is applied.

The automation harness passes 47 runs/167 assertions, including dedicated
values, input immutability, and the mode conflict. A real six-target cached CLI
run reported `target_jobs=6`, `make_jobs=4`, and completed in 4,402 ms with no
failures.

## Dependency-aware changed-file checks

`plan-changed` now discovers staged, unstaged, and untracked Git paths and
recursively follows qmake `.pro`/`.pri` includes and source declarations. It
reports ordered affected test/application targets plus the script-census,
DevLab, and GUI-smoke stages. Explicit path arguments provide a read-only plan
for a proposed change.

`check-changed` consumes the same plan in doctor-first fail-fast order: tooling
tests, optional script census, affected builds, affected Qt tests, DevLab, then
GUI smoke. Fixture changes always add DevLab and its executable; GUI changes
add GUI smoke. Any changed compilable source that no declared qmake target
covers fails closed. The complete `all` pipeline remains the commit gate.

The standalone Ruby harness passes 54 runs/193 assertions, including recursive
dependency resolution, direct test selection, fixture routing, unmapped-source
rejection, stage order, and immediate doctor failure. A real hypothetical
`engine/sessionstate.cpp` plan selects 27 tests plus EngineHost, DevLab, and GUI,
where the former manual matrix selected only 12. The actual tooling-only tree
completed `check-changed` through doctor and all tooling assertions in about
three seconds.

The exact final source then passed the complete dedicated gate: 54/54 targets
built, 403/403 tests passed across 51 test targets, all 18 DevLab replays passed
114 assertions, and every capture/memory/matcher/load/link/GUI stage passed.
GUI-smoke PID 5192 was absent after cleanup.

The package-recording tail now updates both the registered Qt test-target count
and the passed-test count through one tested status formatter. The former
hand-maintained target-name block could no longer represent the 51-target
matrix and has been removed.

## Lua settings dependency extension

`engine-configuration-lua` is now a registered standalone target. Doctor's
manual-project audit requires `configurationservice.cpp/.h` and
`luaconfigurationmodule.cpp/.h` in every project that directly enumerates
`luaengine.cpp`; aggregate `core.pri` users inherit the dependency. A negative
tool fixture proves a missing configuration dependency fails before qmake.

The changed-file planner follows the new sources through all dependent tests
and applications. The exact settings affected plan selected 32 tests plus
EngineHost, DevLab, the game-data builder, and GUI. Its fail-fast first pass
correctly stopped on a GUI compile-time include gap after the other 35 targets
built. After the focused fix, the same incremental gate built 36/36, passed
274/274 selected tests, and completed game-data, DevLab, and GUI smoke. Tooling
now passes 98 runs/367 assertions.

Package bridge smoke now also creates one temporary Lua script, reads the
packaged seed's `character.home_town` through `dr.settings.get`, requires the
typed `Crossing` sentinel and successful script completion, then removes the
script and automation profile before manifest verification. Its validator has
positive and missing-sentinel/completion fixtures. The promoted 0.1.80 preview
passed this stronger smoke and still verified all 104 manifest entries.
