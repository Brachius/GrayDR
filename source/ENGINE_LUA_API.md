# Engine Lab Lua API

The Engine Lab embeds one Lua 5.4 state per character session. Scripts do not
access GrayDR widgets or shared process globals; they receive a small `dr`
table backed by that session's native state.

## Standing design contract

All additions follow `ENGINE_NATIVE_API_PRINCIPLES.md`. The public `dr.*`
surface is designed for the best native workflow, not around Lich's historical
top-level script boundaries. A single Lua program may compose modules,
coroutines, state machines, cooperative tasks, and cross-character authority
without splitting itself merely to imitate legacy script files.

For each API family, design and freeze review must report expected and measured
retained cost per character, variable cost per registration/event, global
shared cost, CPU complexity, every bound, and lifecycle cleanup. New helpers
must reuse existing journals, state projections, dispatchers, and coordinator
registries whenever those primitives fit. `lich_compat` remains a thin optional
migration layer and must not become a second engine.

When faithful Lich organization conflicts with the preferred native design,
that choice is presented to the user before names, ownership, lifecycle, or
result shapes are frozen. Existing `dr.workflow` and `dr.task` v1 contracts are
unchanged; this rule governs additive evolution and new families.

## Current API

```lua
local command_id = dr.send("look") -- queue a general command for this character
local lease = dr.acquire_lease("movement", 15000)
if lease.acquired then
  local move_id = dr.send("north", {
    class = "movement",
    priority = "foreground",
    completion = "prompt",
    lease_token = lease.token
  })
end
local renewed = dr.renew_lease(lease.token, 15000)
local released = dr.release_lease(lease.token)
local result = dr.command("look") -- no patterns: dispatch-bound prompt completion
local result = dr.command("get sword", {pattern1, pattern2}, {
  class = "inventory",
  priority = "normal",
  lease_token = lease.token,
  case_insensitive = false,
  dot_all = false,
  multiline = false,
  extended = false,
  scope = "buffer",             -- or "line"
  timeout_ms = 15000,           -- starts at actual dispatch; 0 disables
  dispatch_timeout_ms = 15000,  -- bounds time queued before dispatch; 0 disables
  complete_on_prompt = false,     -- patterned-command default; explicit override
  complete_on_room = false,
  maximum_buffer_characters = 8192,
  maximum_diagnostic_lines = 40
})
dr.log(...)                     -- send script diagnostics to the hosting frontend
dr.connected()                  -- whether the session command transport is connected
dr.pending()                    -- number of queued commands for this character
dr.vital("health")              -- one vital by game-supplied id (open key space)
dr.status("stunned")            -- one status by game-supplied id (open key space)
local state = dr.state()        -- schema-versioned structured snapshot (strict)
local number = dr.field("room.number") -- one value by schema path (strict)
local schema = dr.schema()      -- the declared field list (see below)
local found = dr.travel.search({ text = "bank", limit = 10 })
-- Distance-ranked destination search over the pack's community tags,
-- room titles (all variants), and stored description variants. `from`
-- defaults to the session's observed room. Candidate order: reachable
-- before unreachable, then match class (exact tag > title substring >
-- description substring - descriptions are the lower-confidence
-- fallback), then route cost, then room id. Each candidate reports
-- which class matched in `matched` ("tag"/"title"/"description").
-- total_match_count reports the untruncated match count; results are
-- strict-read tables (a typo like candidate.titel raises immediately).
dr.inventory_contains("sword") -- case-insensitive substring check
dr.container_contains("gem")   -- case-insensitive substring check
dr.match(pattern, text, false)  -- native cached PCRE2-backed boolean match
dr.captures(pattern, text)      -- native captures: full match, then groups
dr.watch.add("drop", {
  { pattern = [[^Your (?<item>.+) falls\.$]] },
  { pattern = [[^you drop (?<item>.+)$]], case_insensitive = true }
})
local watch = dr.watch.get("drop") -- pending, match, set, or explicit failure
dr.watch.reset("drop")             -- forget the value and advance its cursor
dr.watch.set("drop", true)         -- optional script-local boolean seed
dr.watch.remove("drop")
dr.wait_ms(250)                 -- bounded cooperative timer; milliseconds
local line, why = dr.wait_input("^[0-9]+$", 30000, "pick a number")
-- Claim the next typed Manual line (accepted design 2026-08-13). The
-- prompt is emitted through script output so the claim is visible.
-- Returns the line when it matches; nil,"released" when the user typed
-- something else (that line continues to the game); nil,"timeout".
-- script_args (plain global) is always an array of the invocation
-- arguments: `go2 town green` runs scripts/go2.lua with
-- script_args = {"town", "green"}. Typed-input routing (alias ->
-- promoted bare command -> `.` prefix -> game) is configured by the
-- commands.* user settings.
dr.wait_prompt()                -- yield until this character receives a prompt
dr.wait_roundtime()             -- yield until this character's roundtime ends
dr.wait_room()                  -- yield until this character receives a room snapshot
dr.wait_inventory()             -- yield until this character receives inventory lines
dr.wait_container()             -- yield until this character receives container lines
dr.wait_combat()                -- yield until this character receives combat text
dr.wait_vital("health")        -- yield until this vital changes
dr.wait_text("phrase")         -- yield until raw game text contains phrase
local result = dr.wait_regex(pattern, false) -- legacy boolean option remains valid
local result = dr.wait_regex({pattern1, pattern2}, {
  case_insensitive = true,
  dot_all = false,
  multiline = false,
  extended = false,
  scope = "buffer",             -- or "line"
  timeout_ms = 15000,           -- 0 disables the timeout
  complete_on_prompt = false,
  maximum_buffer_characters = 8192,
  maximum_diagnostic_lines = 40
})
local home_town, settings_failure =
  dr.settings.get("character.home_town")
local spell, spell_failure = dr.game_data.spell("Clear Vision")
local page, page_failure = dr.game_data.find_spells({
  name_prefix = "C", limit = 25
})
```

`dr.send` creates a script command intent and returns its positive command ID.
Its optional table accepts `class` (`general`, `movement`, `combat`, `hands`,
`inventory`, or `spell_preparation`), `priority` (`background`, `normal`,
`foreground`, or `urgent`), `completion` (`immediate` or `prompt`), and
`lease_token`. The native scheduler remains responsible for connection state,
roundtime, stable priority/FIFO ordering, completion lanes, and eventual
transport. A non-general scripted command is rejected unless its token belongs
to the running script and protects the matching resource. Manual input remains
an explicit operator override.

`dr.acquire_lease(resource, ttl_ms)` returns `acquired`, `token`,
`blocking_owner`, and `expires_at_ms`; the default TTL is 15 seconds and the
maximum is one hour. Acquiring a resource already held by the same script
renews its existing token. `dr.renew_lease(token, ttl_ms)` and
`dr.release_lease(token)` return booleans. Lease validation occurs again just
before dispatch, so a queued command cannot execute after its lease expires or
is released. A stopped or failed script loses its queued/active work and all
leases. A successfully completed script preserves accepted general sends but
still releases leases; scripts must wait for dispatch/response completion
before returning when a classified command could remain queued.

These lease calls are intentionally per-character command ownership only.
They do not coordinate master-train or handoffs between characters, and their
`script:N` owner strings are only unique inside one `EngineSession`.

## Typed settings and shared data

`dr.settings.get(field_id)` is a provisional, read-only view of the running
character's effective user setting. It resolves character override, global
value, and built-in default through the same process-shared
`ConfigurationService` used by Configuration Studio. Registered Boolean,
Integer, Text, and Choice fields become Lua boolean, integer, or string values.
Success returns the value alone; failure returns `nil` and one stable code:
`unknown_setting`, `unknown_scope`, `unavailable`, or `invalid_value`.

Named hunts (2026-09-08): a character may define hunts in Configuration
Studio (`characters.<id>.hunts.<hunt>`), each a settings layer that can hold
a per-hunt value for any field. `dr.settings.hunts()` lists the names;
`dr.settings.activate_hunt(name)` makes every following `get` resolve
hunt → character → global → default (returns `true`, or `nil` plus
`unknown_hunt` / `unavailable` — never a silent fallback to the main hunt);
`dr.settings.deactivate_hunt()` returns to the character; and
`dr.settings.active_hunt()` reports the selection. The selection is per Lua
engine, so master-train's `hunt <name>` step covers the activities it runs
in-process and no other script. `dr.settings.refresh()` keeps the selection.

Field IDs must be valid UTF-8 strings of at most 128 bytes. String results are
limited to 64 KiB. There is deliberately no `set`, `all`, YAML, path, native
diagnostic, or snapshot API. Settings change only through the shared service's
explicit Reload/Save lifecycle, so scripts cannot create a second authority or
retain a full configuration copy in every Lua state. The current built-in
schema contains only provisional `character.home_town`; expand schema and
specialized editors from real workflow needs before freezing this API.

`dr.game_data.spell` and bounded `dr.game_data.find_spells` query the separate
read-only shared-data service. They do not read `engine.yaml` or materialize the
SQLite pack into Lua. See `ENGINE_GAME_DATA.md` for record and page shapes.

## Optional migration compatibility

Compatibility helpers are not globals and are not part of native `dr.*`:

```lua
local compat = require("lich_compat")
local matched, result = compat.bput("look", {
  [[Obvious exits]],
  [[You see]]
}, { timeout = 15 })

local Flags = compat.flags -- optional local facade; no global Flags is created
Flags.add("drop", "falls")
if Flags["drop"] then Flags.reset("drop") end
```

This `bput` returns the matched substring (or `""`) plus the complete
structured result. Defaults are case-insensitive PCRE2, line scope, 15 seconds,
and no prompt completion. Like Lich `DRC.bput`, it waits for caller text rather
than a prompt and resends only after an actual recognized blocking response,
including roundtime/typeahead, sleep, performing, hiding, stun/web, and standing
conditions. It does not perform those actions proactively. Roundtime bypass and
unknown options reject before dispatch. The module retains the original native
command function and cannot be redirected by later reassignment of
`dr.command`. See `ENGINE_LICH_COMPAT.md`.

## Cross-character workflow API (frozen v1)

The separate coordinator-scoped surface is deliberately nested. Its v1 names,
required options, result reasons/fields, exact-owner rules, and lifecycle
cleanup semantics are frozen compatibility contracts. Future additions may be
additive; incompatible changes require an explicit API/schema version. The
simple exact-target mailbox is the recommended default for single-authority
workflows:

```lua
local sent = dr.workflow.send("Jang", "handoff start", { ttl_ms = 15000 })
local notice = dr.workflow.receive({ timeout_ms = 30000 })
local queued = dr.workflow.drain()
```

`send(target_character, text, options)` accepts a message only when the named
character has a currently running target script. The runtime resolves both
exact owner identities; Lua cannot supply or forge a script ID, session
generation, or owner key. A successful result has `reason="sent"`, `sent=true`,
`message_id`, text, timestamps, and structured source/target owners. Other send
reasons are `invalid_request` and `capacity`.

`receive(options)` consumes the next exact-target message in FIFO order or
returns `reason="timeout"` after its required bounded wait. A message result
has `reason="message"`, `message_id`, text, enqueue/expiry timestamps, and exact
owners. `drain()` immediately consumes all currently queued messages for the
calling script and returns them in FIFO order.

The registry is capped at 1,024 pending messages, 1,024 characters per text,
and a one-hour TTL. Accepted messages survive source-script exit. Target-script
exit deletes that exact mailbox, preventing a replacement script from seeing
stale notices. There is no implicit acknowledgement, retry, renewal, lease, or
remote mutable flag.

The intended coordinator-authority pattern is script policy: for collection,
all givers call `send("Jang", ...)`, while only Jang calls `receive`/`drain`,
owns local flags, and decides ordering. A healing workflow may choose Alaint.
The engine remains neutral and does not force symmetric peer-to-peer state.

The advanced optional ownership surface remains available for workflows that
genuinely require exclusion, stale-owner fencing, or acknowledged transfer:

```lua
local lease = dr.workflow.acquire("master-train:collection:Tirax", {
  ttl_ms = 15000
})
local waited = dr.workflow.wait("master-train:collection:Tirax", {
  lease_ttl_ms = 15000,
  timeout_ms = 30000
})
local renewed = dr.workflow.renew(lease.fencing_token, { ttl_ms = 15000 })
local released = dr.workflow.release(lease.fencing_token)

local request = dr.workflow.handoff(
  lease.fencing_token,
  "Jang",
  { request_ttl_ms = 30000 }
)
local result = dr.workflow.wait_result(request.handoff_id, {
  timeout_ms = 30000
})

local pending = dr.workflow.incoming()
local next_request = dr.workflow.next_handoff({ timeout_ms = 30000 })
local accepted = dr.workflow.ack(next_request.handoff_id, {
  lease_ttl_ms = 15000
})
local cancelled = dr.workflow.cancel(request.handoff_id)
local retained = dr.workflow.result(request.handoff_id)
```

Lease results include `reason`, `resource`, `fencing_token`, expiry, `owner`,
and structured blocking-owner diagnostics. Wait reasons distinguish
`acquired`, `timeout`, `cancelled`, and `owner_ended`. Handoff records include
`handoff_id`, resource, old/new fences, source and target owners, and request/
lease expiries. Terminal reasons distinguish acknowledgement, invalid request,
wrong owner, stale lease, duplicate pending request, capacity, missing record,
request expiry, lease end, source end, target end, and cancellation.

The exact acknowledged-handoff spelling is now live-validated:
`source_fencing_token` is the old fence, `fencing_token` is the new fence,
`source_owner` is the former owner, and `target_owner` is the new owner. There
is intentionally no separate `new_owner` alias. Keeping one owner field name
across requested and terminal records makes the result directly comparable to
the original request.

Lua supplies an exact target character name. The native runtime resolves that
character's currently running script and rejects missing, inactive, guessed,
or terminal owners. Both mailbox and handoff APIs are intentionally
point-to-point. Many characters may send notices to one named coordinator or
contend for one named lease; no broadcast/any-worker API is required by the
reviewed scripts.

Waits are event-driven. An immediate completion race is recovered from retained
native results before Lua yields. A local `wait_result` timeout does not discard
the durable request. Script stop/error/finish releases workflow ownership and
pending waits through supervisor lifecycle cleanup.

The fake-runtime harness includes four characters contending for one resource
and proves FIFO acquisition with newer fencing tokens. It also proves an
optional round-trip giver/Jang/giver baton, bounded target-stop recovery, three
named senders reaching one Jang authority in FIFO order, delayed drain after
senders finish, and one explicit receive timeout. The authorized live gate then
authenticated Luxur, croflux, Matza, and Dehaka, reproduced the three-sender
authority order and three-waiter FIFO order, and observed fences 6, 7, and 8.
No gameplay command was sent. See `ENGINE_MASTER_TRAIN_DESIGN.md` and
`ENGINE_WORKFLOW_LIVE_VALIDATION.md`.

### Cooperative task API (frozen v1)

`dr.task` is a script-local safe-checkpoint contract, not a scheduler or remote
preemptor. Its frozen v1 calls are `begin`, `request_interrupt`, `checkpoint`,
`resume`, `finish`, and `current`. The caller-visible policies are `resume`,
`restart`, `advance`, and `finish_current`; the engine never silently chooses
one. Task IDs, states, checkpoint reasons, interruption reasons, and terminal
cleanup remain part of the v1 result contract.

The final live gate executed `resume` through pause, explicit resume, continue,
and finish on Luxur, while croflux exercised `finish_current` and explicit
finish. Both ran inside real prompt-ready sessions without issuing a gameplay
command. Offline executable examples continue to cover all four policies and
the direct-port versus coordinator-authority designs. See
`ENGINE_COOPERATIVE_TASKS.md`.

`dr.command(text, patterns, options)` uses the `EngineSession`-owned command
transaction also used by the JSON control bridge. `patterns` may be omitted, a
single native regular expression, or an ordered array of up to 64 expressions;
an empty array is equivalent to omitting patterns.
Its options additionally accept `class`, `priority`, and `lease_token` with the
same meanings as `dr.send`; response completion is always owned by the command
transaction.
The response cursor and `timeout_ms` begin at the command's actual dispatch,
not at Lua submission, so disconnected queues and roundtime delays cannot
consume ambient pre-dispatch text. Plain `dr.command("look")` and
`dr.command("look", {})` preserve the send-and-wait-for-prompt behavior.
Commands with one or more patterns ignore prompts by default, matching Lich
`bput` and Warlock `MATCHWAIT`; `complete_on_prompt=true` is an explicit
override for a deliberately prompt-bounded capture.
Stopping the script cancels its transaction and removes the command if it has
not dispatched.

`dr.wait_prompt()` suspends the Lua coroutine without polling or blocking the
UI thread. The parser resumes it when that same character receives a prompt.

`dr.wait_ms(milliseconds)` is the provisional event-loop timer surface. It
accepts an integer from 0 through 3,600,000; zero returns immediately and a
positive duration yields without polling. It reuses the existing per-engine
workflow timeout object, so no additional timer object, queue, history, or
worker is retained per character. Stop and every terminal script path cancel
the wait. See `ENGINE_LUA_TIMER.md`.

`dr.wait_room()` follows the same event-driven model and resumes after the
parser publishes a complete room snapshot.

`dr.state()` returns schema version 1 of the same `DomainStateProjection` used
by EngineCtl JSON. Domain records carry `schema_version`, `source_sequence`,
`provenance`, and `complete`. Inventory and container records contain `kind`
and normalized `items`; blank and confirmed context/header lines are not
items. Each item has a confirmed `display_name`. The recorded exact `Your worn
items are:` context establishes `worn=true` for its following items; otherwise
`worn` remains `nil`. `observed_id`, `noun`, `quantity`, `parent_observed_id`,
and `held` remain `nil` until the parser has evidence for them. Finite numeric
vital strings expose `numeric_value`. The exact captured status values `y` and
`n` expose `active=true` and `active=false`; other status text leaves
`active=nil`. See `ENGINE_TYPED_ITEM_EVIDENCE.md` and
`ENGINE_TYPED_SCALAR_EVIDENCE.md`; do not infer unknown fields from display
text.

`dr.skills.get(name)` and `dr.skills.snapshot()` read the shared per-character
skill cache. Production GUI and headless sessions request `EXP ALL 0` once at
the first game-ready prompt, then ordinary parser events keep ranks and
mindstates current. A reconnect invalidates the old cache before taking a new
snapshot. Shared package code also provides `dr.skills.ensure()`: it waits up
to three seconds for that startup request and sends one bounded fallback
request only when startup did not complete. It retains no idle timer or
listener. Skills at rank 1750 or higher expose `capped=true` and are normalized
to `mindstate=34` (`mindstate_name="mind lock"`), because they cannot acquire a
new learning state. Lua travel calls `ensure()` before planning, and observed
skill ranks override any same-named configured traveler fact.

## Strict state reads (2026-08-13)

The snapshot is the ONE canonical read surface; the former flat accessors
(`dr.room_number()`, `dr.room_title()`, `dr.prompt_visible()`,
`dr.roundtime()`, `dr.combat_text()`, `dr.inventory()`, `dr.container()`,
and the other `dr.room_*` forms) were removed before the read-API freeze.
Reads are strict, driven by one declarative schema in
`engine/luaprojectionschema.cpp`:

- Reading a field that is NOT in the schema raises immediately, naming the
  field (`unknown field 'room_number' in dr.state(); see dr.schema()`).
  A silent-nil misread of this kind cost four live gate runs on 2026-08-13.
- A field that IS declared but currently absent (the `?`-marked optional
  fields) reads as `nil`: "not right now" is different from a typo.
- Assigning a missing field on a snapshot table raises; overwriting a
  present key only edits the script's local copy.
- `dr.field("room.number")` reads one value by dotted schema path with the
  same validation. `dr.vital(id)` and `dr.status(id)` remain the lookups
  for the game-defined open key spaces (ids live in game data, not code).
- `dr.schema()` returns the machine-readable declaration; the devlab
  `schema` operation prints the same JSON offline. A round-trip test
  (`tst_engine_domain_state`) asserts the schema and the serializer agree
  exactly, so this list cannot drift from the code.

Declared paths (generated from `EngineDevLab schema`; `[]` marks array
elements, `?` marks optional fields):

```
schema_version
sequence
prompt_visible
roundtime_ms
combat_text
room{schema_version, source_sequence, provenance, complete, title, number,
     description, objects, players, exits, exit_directions[], extra}
inventory{schema_version, source_sequence, provenance, complete, kind,
     items[]{schema_version, source_sequence, provenance, complete,
             display_name, observed_id?, noun?, quantity?,
             parent_observed_id?, worn?, held?}}
container{... same shape as inventory ...}
vitals[]{schema_version, source_sequence, provenance, complete, id, value,
     numeric_value?}
statuses[]{schema_version, source_sequence, provenance, complete, id, value,
     active?}
skills{schema_version, source_sequence, provenance, complete,
     skills[]{schema_version, source_sequence, provenance, complete, name,
              rank, percent, mindstate, mindstate_name, capped}}
```

The workflow, task, travel, command, lease, watch, and wait surfaces are
NOT frozen by this; strictness governs how values are read, not what shape
workflows take.

`dr.wait_combat()` resumes when the parser publishes the next combat update for
that character.

`dr.wait_vital(name)` resumes only when the named vital changes for that
character.

`dr.wait_text(phrase)` resumes when a raw game-text update contains the phrase,
using a case-insensitive substring match. It is useful for response cases that
do not yet have a dedicated parser event.

`dr.match`, `dr.captures`, and `dr.wait_regex` execute in the Qt/C++ host through
direct PCRE2 10.47 16-bit matching rather than Lua patterns. Caller-owned
match/depth/heap limits apply and JIT is disabled. The optional final boolean enables
case-insensitive matching. Compiled expressions are cached per character runtime.
Patterns are limited to 4096 characters and direct inputs to 1 MiB. Zero-length
direct matches are valid; event waits complete once and therefore do not use a
global-match progress loop.
`dr.captures` returns `nil` when there is no match; otherwise index 1 is the full
match and following values are capture groups.

`dr.history(options)` reads normalized complete nonblank lines from the same
bounded per-character response journal. `maximum_lines` accepts 0 through 1024
(zero means all retained lines), and `patterns` may be omitted, one PCRE2
expression, or a dense array of at most 64. Regex booleans are
`case_insensitive`, `dot_all`, `multiline`, and `extended`. The newest line
window is selected before filtering and retained arrival order is preserved.
The structured result reports `complete`, `data_loss`, `regex_error`,
`invalid_pattern`, or `invalid_request`, plus lines, counts, retention and
sequence provenance, and regex diagnostics. Runtime regex failure is atomic:
no partially filtered lines are returned. See `ENGINE_RESPONSE_HISTORY.md`.

`dr.wait_regex` is backed by the per-character response journal. It accepts one
pattern or an ordered array (up to 64). Arrival order wins first; when multiple
patterns match the same input, caller-supplied pattern order wins. Its result has:

- `reason`: `match`, `prompt`, `disconnected`, `data_loss`, or `timeout`;
- `pattern_index`: one-based selected pattern index for a match;
- `text` and `match`: the matched input scope and full matched substring;
- `captures`: full match at index 1 followed by numbered groups; an unmatched
  optional group is `false` so later indices do not collapse;
- `named`: participating named captures;
- `lines`, `diagnostics_truncated`, `start_sequence`, and `end_sequence` for
  bounded evidence and response provenance.

`dr.command` returns the same fields plus `transaction_id`, `command_id`,
`command`, `command_source`, `command_source_id`, `command_owner`, `submission_sequence`,
`dispatch_sequence`, and `dispatch_timestamp_ms`. Its `command_source` is
`script` and a supervised EngineSession run reports `command_owner` as its
session-local `script:N` identity. Direct low-level `LuaEngine` harnesses that
deliberately bypass EngineSession supervision retain owner `lua`. Source IDs
preserve the native manual/script/control enum for machine consumers. A
command result can also report `room` or a pre-dispatch `timeout`.
The command provenance fields are zero/empty/`unknown` on passive
`dr.wait_regex` results because no command owns that wait.

The journal normalizes GrayDR-rendered spans/entities into plain script text
before matching. This is distinct from true raw DragonRealms protocol. `line`
scope prevents matches from crossing response-line boundaries; `buffer` scope
supports patterns split across parser updates while retaining a configured cap.
If that journal cap evicts unseen events, the wait returns `data_loss` instead
of silently continuing to a timeout.
The response journal now shares one per-character monotonic sequence with the
private transport ledger. Exact socket bytes are deliberately not exposed to
Lua; scripts consume normalized text, typed state, and transaction provenance.
Ruby `/m` semantics map to `dot_all=true`, not `multiline=true`.

`dr.watch` is the script-local persistent response surface. A name observes the
same bounded per-character response journal used by transactions and history;
it does not allocate another text queue. While the script is yielded on other
engine work, every arriving text/prompt/disconnect update advances its private
cursor. The newest match replaces the older captured result until reset.
Direct native patterns default to case-sensitive PCRE2 and may override
`case_insensitive`, `dot_all`, `multiline`, or `extended` per pattern.

Each script may retain at most 256 names, each name may contain 1 through 128
UTF-8 bytes, and each registration accepts 1 through 64 patterns of at most 256
UTF-8 bytes each. One script may retain at most 512 compiled watch patterns in
total. Unknown names return `nil`; reset/set/remove return `false`
for unknown names. Retention overrun returns `data_loss`, invalid execution
returns `regex_error`, and disconnect is visible rather than becoming a false
negative. Watches are cleared on script completion, error, preemption, and
stop. See `ENGINE_RESPONSE_WATCHES.md`.

## Planned additions

- an explicitly normalized plain script-text stream distinct from rendered
  HTML output and true raw protocol events;
- richer item/container identity and containment fields backed by captured
  protocol evidence;
- spell, experience, and additional status event waits;
- cooperative task/orchestration primitives that preserve one-authority
  workflows without requiring leases or replicated participant state;
- only if later evidence requires it, exact-target typed phase events beyond
  the current message text without shared mutable character state;
- separately tested runaway-Lua preemption, now implemented as the bounded
  engine-owned execution slice documented in `ENGINE_LUA_EXECUTION_SAFETY.md`;
- any future remote filesystem or network capability only through a bounded
  engine service. Retained local-file entry points already enforce the
  fixed-local-drive boundary in `ENGINE_LUA_FILE_SAFETY.md`.

The native API intentionally exposes only state and command intent. The
optional compatibility tier remains a small Lua layer over those primitives;
it does not reproduce Lich globals, process-wide queues, or response tables.

The corpus evidence and compatibility boundaries for these additions are in
`SCRIPT_API_AUDIT.md`. The audit specifically avoids cloning LNet, process-global
match state, or arbitrary downstream hooks when the native multi-character host
can provide a smaller typed facility.

The native engine also supports loading Lua files and cancelling a suspended
script. Cancellation clears the coroutine and any session-owned command
transaction; an undispatched command is removed from the queue.

Retained Lua string matching is intentionally literal and bounded. `string.find`,
`string.match`, `string.gmatch`, and `string.gsub` accept at most 8 MiB of input
and 256 bytes of pattern. Lua pattern metacharacters reject with guidance to use
the bounded PCRE2-backed `dr.*` APIs; explicit `string.find(..., true)` keeps
plain-search semantics. `table.sort` accepts at most 100,000 items. See
`ENGINE_LUA_NATIVE_CPU_SAFETY.md`.
