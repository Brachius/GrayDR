# Bounded response-history contract

Response history is a read-only projection of the existing per-character
`ResponseJournal`. It does not add a second text buffer, destructive queue, or
process-global cursor. Native Lua, the optional compatibility tier, command
transactions, and passive waits therefore observe the same normalized script
text and sequence provenance.

## Corpus evidence

The permanent syntax-tree census finds 44 actual `reget`/`regetall` queries in
28 scripts. Every call consumes its return. Forty-one use literal line limits,
the largest is 400, 25 apply a filter, and the observed filters include 27
string patterns and one regular expression. This justifies bounded history but
does not justify cloning Lich's global server buffer.

## Native API

`dr.history(options)` accepts:

- `maximum_lines`: integer 0 through 1024; zero means all retained lines;
- `patterns`: omitted, one PCRE2 expression, or a dense array of at most 64;
- `case_insensitive`, `dot_all`, `multiline`, and `extended`: booleans.

The newest line window is selected before optional patterns are applied. Lines
remain in arrival order, blank lines are omitted, and CR/LF boundaries split
across parser updates are reconstructed. The result always contains `reason`,
`lines`, `maximum_lines`, `available_line_count`, `scanned_line_count`,
`retention_truncated`, `discarded_text_through_sequence`, `start_sequence`, and
`end_sequence`. Regex failures additionally carry `pattern_index`,
`regex_failure`, and `error`.

Reasons are `complete`, `data_loss`, `regex_error`, `invalid_pattern`, and
`invalid_request`. A query reports `data_loss` only when its requested window
could include evicted or partial oldest text. A smaller newest-line query can
still complete after older events are evicted. Regex evaluation is atomic: a
runtime failure returns diagnostics and no partially filtered line set.

The journal retains at most 2,048 mixed events by default and allocates only as
traffic arrives. This covers the observed 400-line maximum even with a prompt
event interleaved after every line; retention remains deliberately bounded.
Durable forensic history belongs in the explicit capture/recorder tooling, not
in a script API.

## Optional compatibility

`lich_compat.reget(maximum_lines, patterns, options)` delegates once to
`dr.history`. It defaults to all retained lines and case-insensitive matching,
returns `lines, result`, and returns `nil, result` when no line matches. A Ruby
call shaped like `reget(5, "one", "two")` maps to:

```lua
local compat = require("lich_compat")
local lines, result = compat.reget(5, { [[one]], [[two]] })
```

The structured second result makes retention loss or regex failure visible.
The module retains the original native history binding when required, so later
script reassignment of `dr.history` cannot create a compatibility-only path.

## Executable evidence

`engine-response-history` is the standalone journal harness. It covers chunked
line reconstruction, blank suppression, newest-window-before-filter semantics,
case-insensitive ordered PCRE2 filtering, selective retention loss, partial
oldest-line eviction, the 400-line mixed-event corpus bound, invalid patterns,
runtime match limits, atomic regex failure, and request bounds. Real Lua and
EngineSession coverage lives in `engine-lua`, `engine-lua-session`, and
`engine-lich-compat`.

The fresh `history-gate-20260811` pipeline built 53 targets in 387,767 ms and
passed 50 targets/383 tests, 44 tooling runs/158 assertions, the 276-script
semantic census, six fixtures/18 replays/81 assertions, guarded capture
promotion, six-state memory, 100,000 native matches, 25 load children, every
application link, and GUI smoke. No package or live DragonRealms session was
changed.

After the atomic-regex-result review, the final incremental `all` rerun rebuilt
all 53 targets in 93,049 ms, repeated the 50-target/383-test and complete
laboratory matrix, and left GUI smoke PID 9740 absent after cleanup.
