# Cooperative task interruption

This document defines the source-only cooperative-task checkpoint. The feature
makes safe interruption an explicit script contract; it is not another Lua
scheduler, a thread preemptor, or an automatic recovery system.

## Boundary

One active Lua script owner may declare one active task. The task remains
inside that script's control flow. An interruption request records intent, but
does not stop Lua, issue a game command, mutate another character, or run a
handoff. The task reacts only when its own code reaches a named checkpoint.

That boundary is deliberate. A script can put checkpoints after spell cleanup,
between workorder items, after combat disengagement, or at another place where
the game state is known to be safe. A request received during an unsafe action
waits. A CPU-bound Lua loop that never reaches a checkpoint is handled by the
separate bounded execution slice in `ENGINE_LUA_EXECUTION_SAFETY.md`, not by
task policy.

The C++ `CooperativeTaskOrchestrator` is Qt Core-only and frontend-neutral.
`EngineSession` owns it, binds it to the active Lua owner, projects it through
schema-v1 supervision, and cancels an abandoned task when that script stops,
fails, or exits without finishing it. Terminal history is bounded to 256; an
active task is never evicted.

## Provisional Lua contract

```lua
local task = dr.task.begin("magic training", {
  after_interrupt = "resume"
})

-- Another part of this same coordinator script has observed a mailbox fact.
dr.task.request_interrupt(task.task_id, "handoff:Tirax")

local checkpoint = dr.task.checkpoint(
  task.task_id,
  "after-spell-cleanup"
)

if checkpoint.reason == "interrupted" then
  service_one_handoff()
  if checkpoint.after_interrupt == "resume" then
    dr.task.resume(task.task_id)
  elseif checkpoint.after_interrupt == "restart" then
    restart_activity_in_script()
  elseif checkpoint.after_interrupt == "advance" then
    choose_next_activity_in_script()
  end
elseif checkpoint.reason == "finish_current" then
  -- Continue naturally, then finish and service the pending request.
end

dr.task.finish(task.task_id, true)
```

The available calls are:

- `begin(name, {after_interrupt=...})`;
- `request_interrupt(task_id, reason)`;
- `checkpoint(task_id, checkpoint_name)`;
- `resume(task_id)`;
- `finish(task_id, success?, error?)`; and
- `current()`.

The four policies are intentionally caller-visible:

- `resume` pauses at the checkpoint; the script services the interruption and
  explicitly resumes the same task.
- `restart` terminates the current task at the checkpoint and reports restart;
  the script decides how to construct a fresh activity.
- `advance` terminates the current task and reports advance; the script chooses
  the next activity.
- `finish_current` retains the interruption request while the task continues;
  the script finishes naturally and then services the pending work.

The engine does not silently restart, advance, retry, or transfer control.
Repeated interruption requests are idempotent while pending and retain the
first reason, preventing a late notice from rewriting why a task stopped.

## Coordinator-authority comparison

The executable examples under `examples/master-train` compare two legitimate
paths:

- `direct_port.lua` keeps the production shape: exact one-way start/ready
  notices, coordinator-local flags, configured participant order, one bounded
  physical attempt, cleanup, and continue.
- `coordinator_authority.lua` keeps that same single authority and failure
  policy, but wraps the coordinator's current activity in explicit task
  checkpoints.

Both modules inject game-specific travel and exchange operations. This keeps
coordination semantics testable without pretending the engine already has
typed evidence for every nod, offer, container, and partial-transfer outcome.
Neither example needs a lease. Workflow leases and fencing remain available
for a different workflow that truly needs durable exclusive ownership.

`engine-task-examples` proves:

- configured ordering across three possible participants even when notices
  arrive in another order;
- one coordinator-owned `start`/`ready` flag pair per participant;
- one attempt, one cleanup/return path, flag clearing, and no retry on failure;
- a participant sends each fact once and stops after a rejected ready notice;
- resume services at a safe checkpoint and then explicitly resumes;
- restart and advance remain explicit caller decisions; and
- finish-current defers the handoff until natural task completion.

The lower-level `engine-tasks` harness passes 13 task-state tests,
`engine-task-lua` passes 6 Lua/lifecycle tests, and `engine-task-examples`
passes 8 QtTest checks containing the six executable scenarios above.

The fresh `cooperative-tasks-gate-20260810` pipeline passes 37 Qt test targets
and 288 tests with zero failures. It also passes 17 tooling runs/49 assertions,
the 276-script API census, six fixtures/18 deterministic replays/81 assertions,
guarded capture promotion, six-state Lua memory measurement, 100,000 native
matches, six-connection load, all application links, and offscreen GUI smoke.
The smoke process was cleaned up. No package, profile, normal Lich script, or
live session was touched.

## Frozen v1 contract and live gate

The v1 names, policies, states, checkpoint reasons, result fields, and terminal
cleanup are frozen. The authorized final live gate ran `resume` on Luxur and
`finish_current` on croflux inside real prompt-ready sessions. Both completed
without a gameplay command. In the same four-session run, Matza and Dehaka
joined croflux in the many-sender and FIFO lease scenarios.

The exact final source passed 51 test targets/403 tests plus the complete
replay, capture, memory, native-match, load, link, and GUI-smoke matrix. There
is no exactly-two assumption in task state: ownership is per script, while
point-to-point messages remain deliberately exact-source/exact-target. Do not
add broadcast, distributed flags, automatic retries, or lease ceremony unless
real workflow evidence requires them.
