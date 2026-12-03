# Engine Lab optional Lich compatibility tier

The native `dr.*` API remains the preferred surface. `lich_compat` is an
explicitly required Lua module for migration helpers whose behavior is proven
useful by the local Ruby script corpus. It does not recreate Lich globals or a
second engine path.

## Corpus evidence

The permanent Ripper-backed census currently finds 1,966 actual `bput`
invocations in 276 parseable scripts. Of those, 1,007 consume the returned
matched string and 959 ignore it. The older lexical total included one
`respond_to?(:bput)` symbol reference; a regression fixture now prevents that
from being counted as a call.

The same census finds 44 actual `reget`/`regetall` history queries, all with
consumed returns. Forty-one use literal limits, the maximum is 400, and 25 are
filtered.

Persistent flags are also concrete rather than hypothetical: 355 registrations
in 68 files, 590 reads, 367 resets, 304 deletes, 24 boolean writes, and 53
capture reads. Registrations contain 441 literal strings, 136 literal regexes,
and 22 dynamic matchers; the maximum registration has 18 matchers and the
largest literal matcher is 170 UTF-8 bytes. One production file has at most 40
registrations and 63 total matchers. Those measurements justify one
script-local response-watch primitive and a small optional facade, not a
process-global event table or callback system.

## `lich_compat.bput`

```lua
local compat = require("lich_compat")
local matched, result = compat.bput(
  "get sword",
  { [[You get]], [[What were you referring to?]] },
  { timeout = 15 }
)
```

`bput` submits a dispatch-bound `dr.command` transaction and returns:

1. the matched substring when `result.reason == "match"`, otherwise `""`; and
2. the complete native structured result, including reason, selected pattern,
   captures, command provenance, sequence boundaries, and diagnostics.

Returning the matched substring is deliberate. The production Ruby helper
returns `MatchData#to_a.first`; it does not necessarily return the whole game
line when a pattern matches only part of that line.

Patterns are one non-empty string or a dense array of 1 through 63 non-empty
strings. Defaults are case-insensitive PCRE2 matching, line scope, a 15-second
post-dispatch timeout, and no prompt completion. Supported compatibility
options are:

- `timeout` or `timeout_seconds` (1 millisecond through 3,600 seconds);
- `dispatch_timeout_ms`;
- `case_insensitive`, `dot_all`, `multiline`, and `extended`;
- `maximum_buffer_characters` and `maximum_diagnostic_lines`; and
- `class`, `priority`, `lease_token`, `suppress_no_match`, and `debug`.

Like Lich `DRC.bput`, a prompt does not complete the match wait. When the game
actually returns a recognized blocking response, `bput` performs the matching
recovery and resends the original command: wait/frozen-world and typeahead
delays, `wake`, `stop play`, invisibility release plus `unhide`, stun/web waits,
or standing recovery. Each resend starts a fresh 15-second response wait. These
actions are response-driven; `bput` does not proactively stand, wake, stop
playing, or unhide. Caller pattern indexes remain one-based despite the private
recovery matcher.

The module is installed in `package.preload`, does not create a global, and
retains the original native command function when required. Reassigning
`dr.command` afterward cannot divert compatibility calls onto a script-defined
path.

## `lich_compat.reget`

```lua
local compat = require("lich_compat")
local lines, result = compat.reget(
  5,
  { [[You see]], [[Obvious paths:]] },
  { case_insensitive = true }
)
```

`reget` performs one read-only `dr.history` query. It accepts an integer line
limit from 0 through 1024, where zero or omission means all retained lines;
patterns may be omitted, one non-empty string, or a dense array of at most 64.
Options are the boolean PCRE2 fields `case_insensitive` (default true),
`dot_all`, `multiline`, and `extended`.

It returns the line array plus the complete native result, or `nil, result`
when no lines match. The structured result makes bounded retention loss and
regex failure visible instead of silently presenting an empty global queue.
The module retains the original `dr.history` binding when required. It neither
consumes journal entries nor creates a compatibility buffer. See
`ENGINE_RESPONSE_HISTORY.md`.

## `lich_compat.flags`

```lua
local Flags = require("lich_compat").flags

Flags.add("drop", "falls", {
  pattern = [[^Your (?<item>.+) falls\.$]],
  case_insensitive = false,
})

local value = Flags["drop"]
if value then
  dr.log(value.item)
  Flags.reset("drop")
end
```

This is a local variable backed by native `dr.watch`; requiring the module does
not create global `Flags`. Legacy literal-string matching defaults to
case-insensitive. Because Lua has one string type rather than Ruby's distinct
String and Regexp objects, a case-sensitive legacy regex is represented by a
pattern table with `case_insensitive=false`; each pattern can carry its own
PCRE2 options.

Reads return `nil` for an unknown name, `false` while pending, `true` after a
manual boolean set, and a truthy capture table after a regex match. That table
contains Lua-indexed positional captures and named keys. `Flags.status(name)`
returns the complete native structured result. Retention loss, regex failure,
and disconnect raise visibly on a compatibility value read instead of looking
like `false`. `reset` advances only that watch; `delete` releases it. Boolean
assignment is supported for existing names. `add`, `status`, `reset`, and
`delete` are reserved facade method names; the measured corpus has no literal
flag-name collision with them.

The facade retains the original native watch functions when required and adds
no callback, polling thread, shared mutable state, or second response buffer.
Every watch belongs to one running script and is released on every terminal
script path. See `ENGINE_RESPONSE_WATCHES.md`.

## Deliberate omissions

`ignore_rt=true` still rejects visibly because shared engine roundtime cannot
be bypassed safely. Unknown options also reject before dispatch. Recovery lives
in the existing Lua compatibility module; native `dr.command` remains a neutral
command/response transaction with no gameplay policy.

## Evidence

`engine-lich-compat` is a standalone real-Lua harness with fake native command,
history, and watch functions. Its 29 passes cover defaults, bounded option
forwarding, retained bindings, terminal reasons, Lich-style performing and
roundtime recovery, nil history results, flag captures/booleans/evidence loss,
malformed arguments, unsupported options, and roundtime-bypass rejection. The
26-pass `engine-lua-session` target proves
the helpers use the real `EngineSession` dispatcher and response journal while
same-named watches remain isolated per character.
