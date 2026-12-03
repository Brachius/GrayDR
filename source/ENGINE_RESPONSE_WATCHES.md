# Engine Lab script-local response watches

Response watches provide persistent, named text observations for one running
Lua script. They are built on the existing per-character `ResponseJournal` and
native PCRE2 matcher; they do not create another queue, parser path, or global
event table.

## Native API

```lua
dr.watch.add("drop", {
  { pattern = [[^Your (?<item>.+) falls\.$]] },
  { pattern = [[^you drop (?<item>.+)$]], case_insensitive = true },
}, {
  dot_all = false,
  multiline = false,
  extended = false,
})

local result = dr.watch.get("drop")
dr.watch.reset("drop")
dr.watch.set("drop", true)
dr.watch.set("drop", false)
dr.watch.remove("drop")
```

`add` accepts one string, one pattern-spec table, or a dense array of strings
and pattern specs. Global options are fallbacks; a pattern spec may override
`case_insensitive`, `dot_all`, `multiline`, and `extended`. Native defaults are
case-sensitive. A successful replacement of an existing name starts at the
current journal sequence, so stale text cannot satisfy the new definition.

`get` returns `nil` for an unknown name. Otherwise it returns the standard
structured response result, including reason, selected pattern index, matched
text, numbered/named captures, sequence boundaries, and diagnostics. `reset`
forgets the retained value and starts after the current sequence. `set` supports
the rare legacy boolean-latch use; setting false has reset semantics. `remove`
deletes one name.

## Semantics and ownership

- Each registry belongs to one `LuaEngine`, hence one running script and one
  character session.
- Text arriving while that script is yielded on other engine work still
  advances every watch.
- The newest matching event replaces the older retained match and captures
  until reset.
- Prompt events do not complete a watch. Disconnect, regex execution failure,
  and journal overrun remain visible terminal results until reset.
- Completion, runtime error, CPU preemption, and explicit stop clear the whole
  registry.
- A watch has no callback and cannot execute Lua from the parser/event path.

The registry is bounded to 256 active names, 1 through 64 patterns per name,
512 active patterns in total, 128 UTF-8 bytes per Lua name, and 256 UTF-8 bytes
per Lua pattern. These limits cover the measured corpus maxima of 40
registrations and 63 total matchers per file, 18 matchers per registration, and
170 bytes per literal matcher while bounding native allocations outside Lua's
allocator.

## Optional compatibility facade

```lua
local Flags = require("lich_compat").flags
Flags.add("drop", "falls")

local match = Flags["drop"]
if match then
  dr.log(match.item)
  Flags.reset("drop")
end
```

The facade is opt-in and local; no global `Flags` is installed. Unknown names
read as `nil`, pending names as `false`, manually set names as `true`, and
matches as truthy tables containing positional and named captures. Non-match
terminal reasons raise instead of becoming false. `Flags.status(name)` returns
the native structured result when a script wants to handle those reasons
explicitly.

Legacy string patterns default to case-insensitive. Case-sensitive regexes and
other per-pattern options use a pattern-spec table because Lua does not carry
Ruby's String-versus-Regexp type distinction. `add`, `status`, `reset`, and
`delete` are reserved method keys; the measured corpus contains no literal
collision.

## Fixture evidence

`engine-response-watch` is the standalone core harness. It proves observation
while a caller is occupied elsewhere, independent reset, latest-match
replacement, explicit retention loss, atomic invalid-regex rejection,
same-name replacement, the 256-name/512-pattern caps with replacement capacity
reclamation, boolean state, and teardown.

The native Lua harness covers parsing, per-pattern options, captures, malformed
definitions, the 256-byte pattern bound, and lifecycle cleanup. The real
`EngineSession` harness proves use of the shared journal and per-character
isolation. The optional compatibility harness uses real Lua with fake native
bindings to prove local facade semantics and retained native functions.

The standalone target passes 12/12. The final full gate passes 51 targets/401
tests plus the complete replay, capture, memory, matcher, load, link, and GUI
laboratory.
