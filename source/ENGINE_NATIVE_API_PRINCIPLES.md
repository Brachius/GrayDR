# Engine Lab native API design principles

These are standing requirements for every new native Lua API family and every
compatibility proposal. They apply before implementation and again before any
public API is frozen.

The objective is not merely to reproduce Lich in another language. The engine
must provide the behavior real workflows need with substantially better
resource discipline and with a native architecture that is not constrained by
Lich's process and top-level-script model.

## Efficiency is an acceptance criterion

Using C++ does not make an API efficient by itself. Efficiency comes from
shared ownership, bounded retention, predictable teardown, measured hot paths,
and avoiding duplicated representations of the same stream or state.

For every proposed API family, its design note must state:

- fixed retained cost per character;
- incremental cost per active registration, waiter, lease, message, cached
  expression, or retained event;
- process-global or coordinator-global cost shared by all characters;
- temporary peak allocations for a call and the limit that bounds them;
- CPU complexity per input event and per API call, including the expected hot
  path and adversarial case;
- every count, byte, text-length, timeout, and TTL cap;
- lifecycle ownership and the exact completion, stop, error, disconnect, and
  expiry paths that release state; and
- whether cost is constant, capped, or otherwise dependent on session length.

An estimate is acceptable during design, but it must be labelled as an
estimate. Before freeze, representative measurements must replace estimates
for material retained state or hot paths. Report both total and per-character
values where meaningful; a hard safety ceiling is not an expected footprint.

Default measurement points are 1, 6, and 64 characters when the harness can
support them safely. Tests must include creation/destruction churn and a
steady-state or synthetic long-session case for anything that could grow over
time. The required evidence is bounded return after cleanup and no unexplained
monotonic growth, not one attractive idle snapshot.

## Prefer one shared bounded mechanism

Before adding storage, a timer, a worker, or a queue, ask whether an existing
engine primitive can supply the behavior. A compatibility facade should
usually be policy over native primitives and should not own another copy of
the input stream.

The current direction illustrates the rule:

- command transactions, passive waits, history, and script watches consume the
  same per-character response journal rather than separate text buffers;
- typed Lua and JSON state are projections of one `SessionState` rather than
  independently retained models;
- workflow leases, waits, handoffs, and mailboxes are coordinator registries,
  not one peer registry per character;
- command sources share `EngineSession` and one dispatcher path;
- optional `lich_compat` helpers delegate to native APIs instead of recreating
  Lich queues, globals, or polling loops; and
- replay, memory, matcher, and load evidence use production components rather
  than parallel test-only implementations.

Existing bounds are starting evidence, not permanent proof of optimal cost.
The response journal currently retains at most 2,048 events per character;
watches retain at most 256 names and 512 patterns per script owner; workflow
registries cap leases/waits/messages at their documented capacities and TTLs;
EngineCtl output queues are byte-bounded; and each Lua state has a 32 MiB
allocator safety ceiling. Future reviews must measure the normal retained cost
beneath those ceilings and revisit whether state truly needs per-character,
per-script, coordinator, or process scope.

No API may quietly scale with total session duration. If old data is evicted,
the caller must receive an explicit data-loss or expiry outcome when correctness
depends on that data. Silent truncation is not an efficiency strategy.

## Lich behavior is evidence, not the native shape

The script census answers what current scripts are trying to accomplish and
which migration semantics matter. It does not decide how native Lua programs
must be organized.

Lich often forces one logical workflow into several top-level scripts that
coordinate defensively through globals, flags, process discovery, or network
messages. The native API must not require that decomposition. One Lua program
must be free to own a coherent workflow through ordinary modules, functions,
coroutines, state machines, cooperative tasks, and explicit internal
ownership. Cross-script or cross-character messaging is appropriate when
there is a real authority boundary, not merely because a legacy workflow had
separate script filenames.

The combat-trainer/tarantula/hunting-buddy arrangement is retained only as an
example of one workflow split by Lich constraints. It is not an instruction to
redesign that workflow now, and its current script boundaries are not a native
API requirement.

Combat training is expected to be the most complex migrated Lich workflow.
Integration must not reduce it to a small helper beneath travel. Treat combat
policy, encounter phases, weapons/skills, creature tactics, safety, loot, and
recovery as independently fixture-testable components with explicit ownership,
while still allowing one cohesive hunting program to compose them without
cross-process flags. Public API decisions that constrain that composition need
representative combat-workflow evidence before freeze.

Configuration is schema-led and storage follows ownership and workload. Lua,
GUI, and control clients use frontend-neutral typed services; scripts never
receive parser access, SQL, or filesystem paths. One standard YAML file is the
canonical authority for user-owned settings only, Configuration Studio is the
primary editing surface developed alongside its parser/service, and direct hand
editing is a supported power-user workflow. Startup and explicit Reload parse a
temporary candidate; Save validates and atomically rewrites the complete user
file. TOML is not part of the design.

Shared, large, or read-heavy data is never swept into that YAML file merely
because a simplifying phrase such as "single source of truth" was used.
Shipped game data uses an independently evaluated versioned read-only SQLite
pack, bounded native queries, and a process-wide count/byte-bounded cache. Lua
receives requested records or bounded iterators, never full-pack
materialization. Optional user overrides remain sparse settings in the user
YAML rather than mutations of the pack.

This principle does not require every workflow to become monolithic. Separate
scripts, coordinator-authority messaging, and advanced leases remain valid
tools when they fit the actual ownership model. The requirement is that the
API support the best cohesive design without making legacy process boundaries
fundamental.

## Mandatory API-family review

Before implementation, record:

1. The user outcome and game/domain behavior being supported.
2. Corpus evidence from Lich plus any new workflows that are not represented
   in that corpus.
3. A direct migration shape and the preferred native shape.
4. Shared primitives reused and any new retained mechanism that is truly
   necessary.
5. The resource-cost model and planned memory/CPU/long-session harnesses.
6. How one coherent script can compose the capability internally.
7. Whether a thin `lich_compat` adapter is useful and what state, if any, it
   adds.
8. The fixture plan before integration.

Before freeze, publish the measured results and an explicit decision record.
If faithful Lich shape and best native design conflict, flag that choice to the
user before locking names, ownership, lifecycle, result shapes, or limits. Do
not silently freeze the compatibility-shaped option.

## Current implications

The existing `dr.workflow` and `dr.task` v1 contracts remain frozen; these
principles guide additive composition and all new API families. Their existence
does not require workflows to be split across scripts. The current response,
watch, state, supervision, workflow, and DevLab foundations broadly follow the
shared-and-bounded direction.

The remaining gap is systematic accounting. Current documents record many
individual caps and several memory/load baselines, but not every API family has
a comparable per-character retained-cost and long-session report. Future API
census work must close that gap family by family rather than treating native
implementation language as sufficient evidence of efficiency.

## Non-goals

- Do not set an arbitrary universal RAM number without representative evidence.
- Do not trade correctness or diagnosability for unreported truncation.
- Do not create a separate native subsystem merely to imitate a Lich class or
  global.
- Do not force all workflows into one script or force all workflows into many
  scripts.
- Do not treat compatibility prevalence as automatic approval for public API
  freeze.
