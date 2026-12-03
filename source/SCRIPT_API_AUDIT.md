# Engine Lab script API audit

This audit checks the Engine Lab Lua surface against behavior used by the local
DragonRealms Ruby script corpus. It is a design input, not a promise to clone
Lich internals. Legacy mechanisms are retained only when their behavior remains
useful in a multi-character native host.

## Census interpretation and design gate

The census measures legacy behavior and migration pressure; it does not make
Lich's classes, globals, process boundaries, polling, or top-level script
layout the preferred native design. Every API family selected from census
evidence must also complete the review in `ENGINE_NATIVE_API_PRINCIPLES.md`:

- state the actual workflow outcome rather than only the legacy call name;
- compare a direct compatibility shape with the best cohesive native shape;
- show how one Lua program can internally compose behavior that Lich split
  across scripts;
- identify the shared bounded engine mechanism instead of adding a
  feature-local history, queue, worker, timer, or cache;
- estimate and then measure retained memory per character, variable cost,
  global shared cost, CPU behavior, teardown, and session-length growth; and
- flag compatibility-versus-native choices to the user before public API
  freeze.

Prevalence can justify migration support without justifying a native primitive.
A thin `lich_compat` facade may be the correct answer when the native engine
already exposes the underlying capability more coherently and efficiently.

## Repeatable evidence

Run the tested census through the local automation:

```text
Engine Lab Tool.cmd script-api-audit --tree <isolated-tree-name>
```

The command runs `dev/test_script_api_census.rb` first, then lexes every `.lic`
and `.rb` file beneath the selected scripts root. Its deterministic JSON report
is written to `<build-tree>/script-api-census.json`. `all` and `package` run the
same gate automatically, and new packages retain the result as
`SCRIPT_API_CENSUS.json`.

The 2026-08-10 baseline covered 276 parseable files: 236 native and 40 custom.
It found:

- 1,966 actual command-response `bput` calls in 186 files;
- 1,007 calls consume the matched-string return and 959 ignore it;
- 85 passive response waits in 29 files and 44 bounded-history queries in 28;
- 355 persistent event matcher registrations in 68 files;
- 590 persistent-flag reads, 367 resets, 304 deletes, 24 writes, and 53 capture
  reads;
- 5,982 regex literals in 231 files;
- 423 match-result calls, 205 boolean match calls, and 96 scans;
- 125 regexes with named captures, 38 with lookarounds, and 250 interpolated
  regexes;
- 2,457 case-insensitive regexes, 16 Ruby dot-all (`/m`) regexes, and 5
  extended (`/x`) regexes.

These are lexical measurements. They establish prevalence and concrete source
locations; they do not claim that every legacy call should be ported.

The report now also retains a broad `api_families` map instead of requiring an
ad hoc receiver scan whenever a new migration slice is chosen. Twenty named
families cover character state, configuration/persistence, coordination,
DragonRealms core helpers, frontend/GUI dependencies, hooks, inventory and
equipment, Lich services, magic, maps/travel, messaging, money, crafting,
healing, holy and Moon Mage helpers, summoned weapons, room/object state,
script lifecycle, and skills/experience. Each family records aggregate
occurrences and files, native/custom scope, individual constant references,
selected unqualified global calls, and qualified receiver methods.

The current broad evidence includes 234 files touching configuration or
persistence, 219 DragonRealms core-helper files, 155 script-lifecycle files,
147 inventory/equipment files, 136 map/travel files, 112 character-state
files, 99 room/object files, 75 skills/experience files, and 72 magic/casting
files. These totals overlap intentionally: one script can depend on several
families. They are migration-pressure measurements, not a percentage-complete
score and not a directive to recreate each Ruby class in C++.

The `configuration_usage` section drills into the highest-coverage family. It
separates profile snapshots, shared base data, and six mutable-store surfaces;
records default/literal/dynamic load forms; follows assigned configuration
results to top-level access; and classifies store reads, writes,
read-modify-writes, and named methods. The exact corpus currently has 237
profile loads, 223 base-data loads, and 1,076 classified mutable-store
references. See `ENGINE_CONFIGURATION_FOUNDATION.md` for the design and memory
implications.

The `skills_usage` section similarly separates direct `DRSkill` behavior from
the broad family count. The current corpus has 384 current-state queries in 72
files, dominated by 265 mindstate and 94 rank reads. It has only 11
compatibility mutations, 10 session-tracking calls, and 10 enumerations.
Dynamic names are required rather than exceptional: 111 mindstate reads and 17
rank reads use variables. The literal side contains 34 distinct names and the
largest is 15 UTF-8 bytes. The report records every direct method, semantic
category, literal/dynamic argument kind, literal name, source scope, and bounded
examples. This evidence favors one typed per-character state index with cheap
exact lookup; it does not justify reproducing `DRSkill`'s mutable class-variable
model as the native API. `Skills` references remain in the broad family census,
but the focused section intentionally measures only DragonRealms `DRSkill`
calls.

The `bput` usage split is syntax-tree derived rather than lexical. The harness
also proves that `respond_to?(:bput)` is a symbol reference, not a call; the
older lexical baseline counted that one site incorrectly.

History usage is now syntax-tree classified as well. All 44 `reget`/`regetall`
calls consume their return; 41 use literal line limits, the largest literal is
400, 25 apply filters, and observed arguments contain 27 string filters and one
regular-expression filter. The remaining three use a default or dynamic limit.

Persistent flags are syntax-tree classified rather than inferred from the
qualified `Flags.add` count. The 355 registrations comprise 250 string-only,
82 regex-only, 17 dynamic-only, and 6 mixed definitions. Their matchers include
441 strings, 115 case-sensitive regexes, 21 case-insensitive regexes, and 22
dynamic expressions. A registration has at most 18 matchers; the largest
literal matcher is 170 UTF-8 bytes. A single file has at most 40 registrations
and 63 total matchers. Of 24 writes, 23 assign `true` and the one
other expression is still used as a boolean. These measurements support a
small latch/capture abstraction rather than callbacks or globally shared event
state.

## Assessment of the 0.1.66 API

`dr.match` is a sound convenience for a direct boolean test. `dr.captures` is
useful for simple numbered groups. The cached C++ matcher itself is fast enough
that regex execution is not the architectural risk.

`dr.wait_regex` is not yet an adequate command-response primitive:

- it resumes without returning the matched text, capture groups, named
  captures, or the selected pattern;
- it accepts one pattern and cannot preserve ordered response-table behavior;
- it has no timeout or explicit prompt/disconnect result;
- it clears an aggregate 8,192-character buffer at wait registration but is
  not atomically bound to command dispatch;
- it matches across aggregate updates rather than offering explicit line and
  bounded-buffer scopes;
- its feed is named `rawText`, but it is currently GrayDR-rendered output that
  can contain HTML spans after XML parsing, not raw DragonRealms protocol and
  not a guaranteed plain script-text stream;
- its boolean case option cannot represent dot-all, multiline, or extended
  mode, and Ruby `/m` means dot-all rather than PCRE multiline;
- blanket rejection of zero-length-capable expressions is broader than needed
  for direct matching and does not reliably prove that every expression is
  non-empty on every possible input.

The next layer therefore needs response semantics, not more isolated regex
helpers.

## Target contract

Keep the small convenience functions, then add a shared native response layer
used by Lua and the JSON control bridge:

1. A per-character sequence journal records rendered output, normalized plain
   script text, prompts, disconnects, and timestamps without shared mutable
   account state.
2. A command transaction establishes its response cursor before queueing,
   associates the wait with the dispatched command, and starts its response
   timeout when dispatch occurs.
3. Ordered patterns are evaluated by arrival order and then caller-supplied
   pattern order. The result reports reason, selected pattern index, matched
   text, numbered captures, named captures, bounded diagnostic lines, and
   sequence boundaries.
4. `dr.wait_regex` uses the same result shape but is not tied to a command. It
   supports explicit `line` or bounded `buffer` scope and optional timeout.
5. Regex options use named fields such as `case_insensitive`, `dot_all`,
   `multiline`, and `extended`; they are not overloaded into a Ruby-style flag
   string.
6. A persistent event API replaces useful `Flags` behavior with script-owned
   named watches and captured values over the normalized response journal. It
   must preserve explicit retention loss and owner teardown rather than expose
   a process-global event table.
7. Bounded history access and global scanning are separate follow-ups. Their
   measured use justifies them, but they should build on the journal and match
   result instead of adding another buffer.

## Deliberate non-goals

- Do not reproduce LNet as the default account coordinator. The native host can
  route typed messages and acknowledgements directly between isolated sessions.
- Do not expose arbitrary downstream text mutation merely to clone
  `DownstreamHook`. Add typed observation or transformation points only when a
  demonstrated script behavior requires them.
- Do not reproduce Ruby global match variables, process-global response queues,
  or thread identity. Match results and cursors remain explicit and scoped to a
  character/script runtime.
- Do not port `DRC.bput`'s gameplay recovery policy wholesale into C++. Native
  code owns ordering, boundaries, timing, and evidence; reusable Lua libraries
  can own policy such as wake/stand/retry behavior.

## Completed fixture gate

The standalone response-journal/transaction tests now cover split input,
multiple lines in one update, ordered competing patterns and command cursors,
named and optional captures, response and dispatch timeout, prompt and room
completion, disconnect, explicit journal data-loss failure, bounded diagnostics, stale pre-dispatch exclusion,
per-character isolation, and Ruby `/m` to native dot-all option mapping.

`dr.wait_regex` consumes this journal for passive waits. The JSON control bridge
and `dr.command` now consume the `EngineSession`-owned dispatch-bound command
transaction and have no private response ring or waiter implementation. The
standalone Lua/session harness covers stale pre-dispatch exclusion, roundtime-
delayed dispatch, ordered native captures, command provenance, disconnect,
invalid patterns, and stop-time cancellation. Gameplay recovery policy remains
outside C++.

## First optional compatibility primitive

`require("lich_compat")` now provides `bput` as Lua policy over the same
`dr.command` transaction. It preserves the widely consumed matched-substring
return, adds the complete native structured result as a second return, and
defaults to case-insensitive ordered line matching with the legacy 15-second
timeout. It does not add a second response queue, matcher, dispatcher, or
global.

The original helper's wake/stand/unhide/busy retry policy is deliberately not
copied. Unknown retry options and `ignore_rt=true` reject before dispatch.
`engine-lich-compat` and `engine-lua-session` cover the standalone and real
session paths; see `ENGINE_LICH_COMPAT.md`.

## Bounded-history compatibility primitive

The second evidence-driven slice adds native `dr.history` and
`lich_compat.reget` over the existing `ResponseJournal`. The journal's default
bound is 2,048 mixed events, sufficient for the observed 400-line maximum even
with an interleaved prompt per line. Queries select the newest requested line
window before optional bounded PCRE2 filtering, preserve order, and report
explicit `data_loss` only when retention can affect that requested window.

No second buffer, destructive queue, global cursor, or process-wide match state
was added. The standalone history harness, native Lua tests, real
EngineSession path, and compatibility module prove line reconstruction,
filtering, bounds, retained native binding, and explicit atomic regex failure.
See `ENGINE_RESPONSE_HISTORY.md`.

## Script-local response-watch primitive

The third corpus-driven slice adds `ResponseWatchRegistry` over the existing
per-character `ResponseJournal`. Each script owns at most 256 named cursors.
Registrations use 1 through 64 independently configured PCRE2 patterns; Lua
names are bounded to 128 bytes and patterns to 256 bytes, above the measured
170-byte literal maximum. The registry also caps aggregate compiled patterns at
512, over eight times the measured 63-matcher per-file maximum. A watcher
retains the newest match and captures until reset, matching the observed
persistent-flag behavior rather than latching only the first match.

Native `dr.watch.add/get/reset/set/remove` returns the same structured response
shape used elsewhere. Cursor overrun is terminal `data_loss`, invalid regexes
leave no registration, same-name replacement starts at the current sequence,
and every terminal script path clears all registrations. Same-named watches in
two `EngineSession` instances remain isolated.

`require("lich_compat").flags` is an optional local facade. It defaults legacy
string patterns to case-insensitive, supports per-pattern overrides, boolean
set/reset/delete and captured reads, retains native bindings, and raises on
evidence loss. It creates no global `Flags`, callback loop, second response
buffer, or shared character state. See `ENGINE_RESPONSE_WATCHES.md`.

## Focused travel evidence

The `travel_usage` section separates actual movement, planning, resolution,
location, graph access/maintenance, frontend map, and tactical movement from
unrelated `DRCT`/`Map` receiver overlap. It finds 397 travel-execution calls in
118 files, including 396 `DRCT.walk_to` calls in 117 files. Destinations are
dynamic in 322 calls, integer literals in 73, and a string literal in one;
394 calls use one argument and only two pass the legacy second `false` flag.

Lower-level route planning appears 14 times, destination resolution 11 times,
and direct graph reads 18 times. The report separately excludes 123 item/shop/
disposal calls that made the earlier broad 136-file map/travel family less
precise. See `ENGINE_TRAVEL.md` for the measured map corpus, direct-port
comparison, efficiency contract, and harness-first implementation order.
