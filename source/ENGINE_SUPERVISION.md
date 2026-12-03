# Engine Lab script supervision

This document defines the `0.1.75` local supervision checkpoint and its exact
boundary. It is the source of truth for what is usable now versus what remains
for cross-character workflows.

## Current per-character contract

Every production Lua run started through `EngineSession` receives one
monotonic session-local identity (`script:1`, `script:2`, and so on), lifecycle
state, priority, and cancellation context. One Lua runtime slot currently
exists per character, although the standalone supervisor supports and tests
multiple records and owners. Completed records are capped at 256; running
records are never pruned.

`CommandIntent` carries source, owner, class, priority, roundtime/connection
policy, immediate/prompt/response completion, cancellation context, and lease
token. Priority ordering is stable, so FIFO is preserved within one priority.
Only one prompt/response command may hold the per-character completion lane;
immediate commands do not hold it.

The five classified command resources are `movement`, `combat`, `hands`,
`inventory`, and `spell-preparation`. Each `EngineSession` owns an independent
`ResourceLeaseManager`. Script and control intents for a classified command
must present a current token owned by the command owner. Validation occurs at
submission and immediately before dispatch. Manual input bypasses this lease
gate as an intentional operator override.

## Lifecycle and failure behavior

- Explicit stop and Lua failure cancel the script's active/pending command work
  and release every lease owned by that script.
- Successful completion releases leases but preserves accepted general
  commands. This keeps `dr.send("look"); return` behavior intact.
- A classified command that remains queued after successful completion loses
  authority when the lease is released and is discarded before dispatch.
- A yielded owner that never resumes does not renew its lease. A later lease
  operation sweeps the expired token, allowing recovery after its TTL.
- A stale owner cannot renew or release a replacement token and cannot dispatch
  a protected command with its old token.
- Lease expiry is not used to solve a CPU-bound Lua loop. A separate execution
  guard now force-yields a pure-Lua coroutine after a 250 ms uninterrupted
  resume and fails it through normal lifecycle cleanup. Native/C calls that
  block internally remain outside that instruction-hook guarantee.

Resource handoff exists in the local C++ manager and requires target
acknowledgement. Acknowledgement issues a fresh token and invalidates the old
one. It is not exposed to Lua because the real handoff requirement is
cross-character and belongs in the coordinator-level workflow facility.

## Current Lua surface

- `dr.send(text, options)` returns a command ID. Options are `class`,
  `priority`, `completion`, and `lease_token`.
- `dr.command(text, patterns, options)` accepts `class`, `priority`, and
  `lease_token` in addition to its response/matcher options.
- `dr.acquire_lease(resource, ttl_ms)` returns `acquired`, `token`,
  `blocking_owner`, and `expires_at_ms`.
- `dr.renew_lease(token, ttl_ms)` and `dr.release_lease(token)` return booleans.
- `dr.task.begin`, `request_interrupt`, `checkpoint`, `resume`, `finish`, and
  `current` expose one cooperative activity per script owner. Interruption is
  observed only at a named checkpoint; the engine does not preempt Lua.

Rejected Lua submissions raise a Lua error with the router's concrete reason,
such as `missing movement lease` or `invalid movement lease`.

## Structured diagnostics

`EngineSession::supervisionState()` is schema version 1. `RuntimeAdapter` and
EngineCtl state expose the same projection. It contains:

- `active_script_id` and bounded script records with owner, context, priority,
  lifecycle timestamps, state, and error;
- active local leases with token, resource, owner, and expiry;
- command-lane waiting state, pending count, last rejection, active command,
  and pending command metadata; and
- bounded cooperative-task records with policy, state, interruption reason,
  last checkpoint, timestamps, and each script's `active_task_id`.

Command text is intentionally omitted from the supervision projection. The
response journal and private transport ledger retain their existing, separately
bounded evidence responsibilities.

## Explicit cross-character gap

Two character sessions currently have separate lease managers and can both
acquire a local resource named `movement`. That is correct for command
ownership but insufficient for a master-train handoff. Session-local
`script:N` owner strings can also repeat between characters.

Cross-character coordination therefore uses a separate design:

1. a named `WorkflowLeaseRegistry` owned by `RuntimeCoordinator`;
2. globally unambiguous character/session/script owner identity;
3. expiring leases and monotonically changing fencing tokens;
4. structured blocker/expiry diagnostics and bounded event-driven waits;
5. acknowledged handoff that invalidates the former token;
6. Lua integration only after two-character C++ fixtures pass; and
7. a direct-port versus native-redesign review of the real master-train and
   handoff goals before the public Lua API is frozen.

The existing local manager must not be moved wholesale to coordinator scope:
one character's movement, combat, hands, inventory, or spell activity must
never serialize unrelated activity on another character.

`ENGINE_WORKFLOW_LEASES.md` now records four independently tested slices:
registry identity/fencing, coordinator ownership, live-script lifecycle/waits,
and acknowledged cross-character handoff. The C++ coordinator rejects guessed
or terminal parties and retains bounded structured outcomes for both parties.
Lua exposure is provisional through the frontend-neutral workflow client. The
direct-port versus native-redesign review selected exact mailboxes plus local
coordinator flags as the default master-train path; leases remain optional.

## Later cooperative-task checkpoint

`CooperativeTaskOrchestrator` adds a separate per-script activity contract. It
does not change the command scheduler, local command-resource leases, or
cross-character workflow registries. A pending interruption cannot seize Lua;
the owner reaches a named safe checkpoint and receives `resume`, `restart`,
`advance`, or `finish_current` as an explicit result. Stop, error, or an
otherwise abandoned script cancels its active task.

The standalone `engine-tasks` harness passes 13 tests, Lua integration passes
6, and the executable master-train comparison passes 8. See
`ENGINE_COOPERATIVE_TASKS.md` for the provisional API and freeze gate.

`ENGINE_LUA_EXECUTION_SAFETY.md` records the independent runaway-Lua guard.
Its standalone/integrated harnesses pass 8/7 checks; the affected matrix passes
12 targets/113 tests. Preemption becomes an ordinary failed script record, so
the existing supervisor releases its commands and leases and EngineSession
cancels its cooperative task.

## Acceptance evidence

`engine-supervision` covers stable priority/FIFO order, prompt and response
lanes, cancellation, lease contention/expiry, stale-token rejection,
acknowledged local handoff, script isolation, lifecycle cleanup, successful
one-shot command preservation, failure cancellation, bounded history, Lua
lease acquisition/rejection, and `dr.command` enforcement. The
`supervision-0.1.75` full gate passes the 14-run/35-assertion release-tool
harness, 26 Qt executables/182 tests, 18 replays/81 assertions, DevLab capture/
memory/matcher/load checks, and isolated GUI smoke.
