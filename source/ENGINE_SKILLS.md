# Engine Lab skills and experience state

This document records the design and evidence gate for character skill and
experience state. The base rank/percent/mindstate path has fixture, scale,
package, and live-character evidence; the broader family remains provisional
while modified ranks, skillsets, waits, and unobserved legacy brief XML are
separate unfinished slices.

## 1. User outcome

One character script must be able to answer, cheaply and without parsing text:

- what rank and rank percentage a named skill currently has;
- what 0-34 learning mindstate it currently has;
- which observed skill should be trained next; and
- whether a recent action changed the observed state.

The engine supplies current game state. A cohesive training or hunting program
can compare records, keep its own workflow baselines, and decide what to do
next without splitting that policy across top-level scripts. The native state
is read-only to Lua; scripts cannot falsify the character's observed game
state.

## 2. Evidence and provenance

The repeatable 2026-08-12 corpus audit covers 276 parseable files (236 native,
40 custom). Its focused `skills_usage` section reports:

- 384 current-state queries in 72 files;
- 265 mindstate reads, 94 rank reads, 21 modified-rank reads, two rank-percent
  reads, and two skillset reads;
- 11 compatibility mutations, 10 session-tracking calls, and 10 full-list
  enumerations;
- 111 dynamic-name mindstate reads and 17 dynamic-name rank reads; and
- 34 distinct literal names with a 15-byte maximum.

The dominant outcome is indexed current-state lookup. Mutation and session
tracking are real migration pressures, but they do not justify making parser
state mutable or retaining an engine-side history per script.

The GrayDR parser already recognizes `component` IDs beginning with `exp`,
excluding `exp tdp`. `support/mock.xml` retains old protocol examples of full
mindstate labels, brief `[n/34]` values, whisper presets, empty component
updates, and `clearStream id='experience'`. The sample's original acquisition
metadata was not retained, so it is **legacy recorded reference**, not confirmed
current protocol evidence. Current named-character log roots were unavailable
when this design was written. Synthetic fixtures derived from that sample must
be labelled accordingly.

The guarded 2026-08-12 live runs established the missing semantic split. All
four saved characters reached a prompt and supplied a current experience
component set. Components are the incremental activity projection: empty
components are normal for skills whose mindstate is clear, while populated
components carry the current rank, percent, and named mindstate. They are not a
complete skill catalog. A separate `exp all 0` command produced the complete
two-column text form on all four saved characters. The final secret-free
0.1.84 report counted 6, 52, 52, and 49 valid records for Luxur, croflux,
Matza, and Dehaka respectively. Each native collection was complete and
bounded, and each Lua snapshot/get probe agreed with the native state. No
current `<d>` numeric-brief component was observed, so that specific legacy
form remains provisional rather than guessed away.

The broad census also sees the constant `Skills`, primarily in cross-game Lich
code. It is not evidence that the DragonRealms engine needs a native clone of
that unrelated surface.

## 3. Direct migration and preferred native shapes

A later optional `lich_compat` adapter can offer familiar read behavior:

```lua
local mindstate = DRSkill.getxp("Athletics")
local rank = DRSkill.getrank("Athletics")
local percent = DRSkill.getpercent("Athletics")
```

That adapter may preserve zero-on-missing behavior for a direct port. It must
delegate to native state. `clear_mind`, `reset`, `baseline`, `current`, and
gained-rank tracking belong in script-local compatibility state, not in the
shared parser projection. Modified ranks require separately observed `exp mods`
output. Skillsets and guild aliases are shared game facts and belong in one
process-wide catalog, not copies in every Lua state.

The preferred provisional native surface is:

```lua
local skill, reason = dr.skills.get("Athletics")
-- skill = {
--   name = "Athletics",
--   rank = 542,
--   percent = 37,
--   mindstate = 18,
--   mindstate_name = "analyzing"
-- }

local snapshot = dr.skills.snapshot()
-- snapshot = { complete = true, skills = { ...canonical-name order... } }
```

Names are strict UTF-8, trimmed, at most 128 bytes, and compared
case-insensitively by an exact normalized key. There is no implicit prefix or
fuzzy match. Exact aliases can be added by the shared catalog once guild state
is available. `get` returns `nil, "not_observed"` when absence is inconclusive
and `nil, "not_found"` only after a complete collection has been observed.

The first slice exposes only rank, percent, numeric mindstate, and canonical
mindstate name. Modified rank, skillset, guild aliases, rested experience,
gained-event history, and a skill wait are separate evidence-driven slices.
This keeps an uncertain XML highlight marker out of the public contract.

`snapshot` is intentionally named to make its temporary materialization
visible. Normal training loops should use `get`. The hard collection ceiling is
256 observed records. `EngineSession` recognizes only the exact normalized
`exp all 0` command as a catalog refresh, accumulates valid rows in a bounded
temporary map, and atomically replaces the last good catalog at the response
prompt. A malformed or empty refresh preserves the previous catalog. Only that
full command makes collection completeness true.

Experience components update records incrementally. An empty component sets a
known record's mindstate to clear while preserving rank and percent; an
experience clear-stream resets known mindstates before the following active
components arrive. Neither operation deletes catalog identity. Components
seen before the first catalog can provide useful partial records, but the
collection correctly remains incomplete.

## 4. Shared primitives and layer boundary

`SessionState` remains the one per-character projection consumed by Lua, JSON,
the headless host, and the frontend. It gains one bounded typed skill map and
collection metadata. There is no second Lua-owned map, response history,
watcher registry, timer, worker, or polling thread.

The Qt Core-only skill-value parser accepts the bounded name/text/brief inputs
and returns a typed record or clean diagnostic. The separate Qt Core-only
`SkillCatalogParser` recognizes the confirmed two-column command form.
`EngineSession` owns the command-scoped temporary catalog because it already
sees both dispatched commands and normalized response text. `XmlParserThread`
emits raw experience component, empty, and clear notifications while retaining
its existing GUI behavior; `ParserSignalBridge` adapts those notifications as
incremental activity changes. Core code does not include GUI, Qt Widgets, XML
parser, or `GameDataContainer` headers.

The parser integration fixture exposed that GrayDR's old clear path emptied the
visible experience window without clearing `GameDataContainer`'s scripting
maps. Commit `662e68d` corrected that stale-state behavior while adding the
typed adapter; the permanent fixture now prevents either representation from
retaining pre-refresh skills.

## 5. Measured resource cost and bounds

The permanent `engine-skills-scale` child-process harness measures isolated
1/6/64-character cases with 100 skills per character. On RYZEN with Qt 5.12.12
and MinGW 7.3.0, the 2026-08-12 evidence was:

- Retained process-private delta for 100 populated skills was 32,768 bytes for
  one character, 26,624 bytes per character at six, and 27,136 bytes per
  character at 64. This replaces the earlier 19 KiB design estimate; use a
  measured working budget of 32 KiB per ordinary 100-skill character. The
  256-record hard ceiling remains a safety bound, not an expected population.
- Two hundred complete clear/reload cycles over all 64 characters added zero
  process-private bytes beyond the populated state. The one- and six-character
  probes showed only 8,192 and 73,728 bytes of allocator warm-up respectively,
  with no retained record-count growth.
- Clearing 64 maps reduced the populated delta from 1,736,704 to 532,480
  bytes. Object destruction left 843,776 bytes in the process allocator. The
  allocator does not promise immediate OS return, so the enforced invariant is
  no session-length growth and bounded cleanup, not a zero private-byte delta.
- One hundred thousand exact case-insensitive lookups took 40, 39, and 45 ms
  for the 1/6/64-character probes respectively. Updating 1.28 million records
  across 200 64-character refreshes took 1,202 ms.
- Lua retained growth after garbage collection was 748 bytes for one state,
  4,392 bytes across six, and 46,848 bytes across 64 (about 732 bytes per
  state). Each case performed at least 100,000 `dr.skills.get` calls; the
  64-state case also materialized 1,280 complete snapshots in 388 ms.
- The original worst observed Lua peak above its post-GC current size was
  92,346 bytes. Adding the required `modified_rank` scalar raised the measured
  100-record snapshot peak to 131,127 bytes, so the enforced temporary
  allocation ceiling is now 160 KiB. At 64 characters,
  state plus Lua creation retained 4,661,248 process-private bytes and the full
  read/snapshot workload added 315,392 bytes of allocator growth.

Structural bounds remain:

- Fixed per character is one empty `QHash` shell plus collection metadata;
  there is no per-skill watcher or history object.
- Variable history/waiter cost: zero in the first slice. Updates replace map
  entries and cannot grow with session duration.
- Process-shared cost: the 35 canonical mindstate labels, expected below 4 KiB.
  A later skillset/alias catalog must also be process-shared and independently
  measured.
- Temporary parser cost: component input is capped at 512 UTF-8 bytes. A
  catalog line is capped at 32 KiB and yields at most 256 records. During one
  explicit catalog refresh, `EngineSession` retains at most one additional
  bounded skill map; it is released at prompt or disconnect and cannot grow
  with session length. Raw command text is not retained by the skill state.
- Temporary Lua cost: one small table for `get`; `snapshot` is capped at 256
  records and must remain below the enforced 160 KiB temporary-allocation
  budget.
- CPU: average O(1) exact lookup/update/removal; O(n log n) canonical sorting
  for a snapshot with n <= 256; bounded linear parsing over at most 512 bytes.
- Lifecycle: disconnect/character destruction releases the map. Clear replaces
  it immediately. Stop/error only releases Lua return values because no
  script-owned native skill state exists.

These measurements must be rerun when the skill record, alias catalog, or Lua
surface grows. Live protocol validation is still required before API freeze;
it is separate from this completed scale gate.

## 6. Cohesive native composition

A native training policy needs no cross-script flag merely to select work:

```lua
local function lowest_mindstate(names)
  local best
  for _, name in ipairs(names) do
    local skill = dr.skills.get(name)
    if skill and (not best or
        skill.mindstate < best.mindstate or
        (skill.mindstate == best.mindstate and skill.rank < best.rank)) then
      best = skill
    end
  end
  return best
end
```

The same Lua program can own travel, combat, training selection, and handoff
policy as modules or coroutines. Cross-character messages and leases remain
available only when the workflow truly crosses an authority boundary.

## 7. Fixture-first implementation slices

1. **Focused census (complete):** classify direct methods, semantic categories,
   dynamic/literal names, and bounds in permanent tooling.
2. **Typed value parser and state:** first write a Qt Core-only red harness for
   full labels, brief values, all 35 mindstates, whitespace, bounds, malformed
   values, atomic rejection, exact/case-insensitive lookup, removal, clear,
   completeness, and the 256-record ceiling.
3. **GrayDR parser adapter:** first write an integration fixture from the
   legacy recorded sample. Run whole, one-byte, and deterministic random chunk
   plans. Assert activity clear/update semantics and prove the stale
   `GameDataContainer` clear behavior before fixing it.
4. **Lua read API:** first write a standalone red harness for `get`, `snapshot`,
   strict arguments, absence reasons, deterministic ordering, and no mutation
   endpoints. Then bind the same `SessionState` owned by `EngineSession`.
5. **Scale and long-session evidence (complete):** measure 1/6/64 state maps and Lua
   consumers, 100,000 exact reads, repeated update/clear cycles, allocator
   return after collection, and destruction churn.
6. **Integration and package:** add structured JSON/replay assertions, core
   boundary checks, dependency-aware automation, packaged bridge execution,
   and manifest verification.
7. **Live gate before freeze (complete for the base catalog path):** current
   component traffic and the full `exp all 0` catalog shape are confirmed
   without combat. Package 0.1.84 validated complete bounded native state and
   Lua reads on all four saved characters. The unobserved `<d>` brief form is
   retained as an explicit coverage gap rather than blocking the confirmed
   catalog path.

The live gate now has a permanent, separately authorized harness. `EngineHost`
accepts paired `--private-capture-after-handshake` and
`--acknowledge-private-capture` options. It attaches a future-events-only
`TransportLedgerCapture` synchronously after the session key and frontend
handshake have been written to the private ledger but before the socket is
flushed. Native regressions prove the boundary occurs after those writes and
that retained login/session-secret events are not backfilled.
`Skills Live Validation.cmd` stages a validated package and protected profile,
sends one noncombat `exp all 0` per named character, validates the prompt-bound
typed state, and runs a Lua snapshot/get consistency probe. It then reduces the
private capture to counts, tag/attribute names, mindstate labels, and canonical
value shapes before deleting the entire stage. Raw bytes, host output, copied
credentials, and temporary scripts are never retained by the normal path.

Each run still requires fresh explicit consent for both character login and
temporary private capture. The harness reports missing legacy brief-component
coverage rather than guessing a toggle or freezing that uncertain marker from
partial evidence.

## 8. Deferred decisions

- Whether the native wait surface should be `dr.skills.wait` or a broader typed
  state wait remains open. It must reuse the existing coroutine/event-loop
  machinery and add no per-skill history.
- Modified ranks need a bounded parser for explicit `exp mods` command output.
- Skillsets and guild aliases need a shared catalog and current-game-data
  review. They are not user YAML settings.
- Gained highlighting and baseline/rank-gain tracking need separate semantics.
  The legacy XML marker and `DRSkill.gained_skills` do not mean the same thing.
- No public name or result shape is frozen until the live gate passes.
