# Master-train coordination: direct port versus native redesign

This review is a pre-freeze gate for the provisional Lua coordination API. It
is based on the production behavior in:

- `scripts/custom/master-train.lic`;
- `scripts/custom/master_train_handoff.rb`;
- the combat-trainer and hunting-buddy handoff plugins;
- the custom workorders, trading-train, and tarantula safe-stop boundaries.

The goal is to preserve what those scripts accomplish and their intentionally
simple failure policy, not their dependence on Lich or LNet.

## Actual intent

The production scripts implement a named-character collection workflow:

1. A configured giver counts full pouches after a completed hunt.
2. At threshold it sends specifically named coordinator Jang a one-way
   `handoff start` notice.
3. Jang notices the flag while training and reaches a safe interruption
   boundary. Some activities finish; some stop cooperatively; some restart or
   advance after the exchange.
4. The giver travels to room 2800 and sends one-way `handoff ready`.
5. Jang and that giver perform one serialized exchange. Jang may first give
   scrolls to Tirax or boxes to Braxa; the giver then transfers its collection.
6. A directed nod starts the physical transfer and another nod marks its end.
7. Both characters clean up, return to their origins, and resume according to
   the interrupted task's policy.
8. Several givers may flag Jang at once, but Jang processes one named pair at a
   time in configured order.

The central design principle is single authority, not merely fewer calls.
Only Jang receives collection notices, owns the participant flags, chooses the
next giver, and decides when to interrupt or resume work. Givers send facts and
then follow the game-level rendezvous; they do not replicate Jang's queue or
participate in distributed election. A different workflow may name a different
authority (for example Alaint for healing), and a genuinely exclusive workflow
may still choose leases. Authority is selected by the script, not hard-coded in
the engine.

The failure policy is deliberately blunt. Each phase has one bounded timeout.
On failure the script logs a strict warning/error, clears local flags, performs
safe cleanup, returns when possible, and continues. Items already transferred
stay transferred. There are no retry loops, lock renewals, distributed rollback
attempts, or automatic repair state machines. A human examines the evidence and
patches the game-specific failure if it is worth handling.

LNet private text, `Watchfor`, downstream-buffer draining, process-global
flags, and a Ruby `ConditionVariable` are replaceable transport/process
mechanisms. Exact named targets, local boolean state, simple one-way notices,
single bounded waits, safe interruption, partial-transfer honesty, and
deterministic multi-giver ordering are product requirements.

## Existing Engine Lab primitives

The Engine Lab already has two useful but distinct layers:

- `dr.command` and `dr.wait_regex` provide dispatch-bound native matching,
  explicit timeout/data-loss outcomes, and bounded evidence for physical game
  interaction.
- `dr.workflow` provides coordinator-scoped leases, FIFO waits, fencing, and
  exact-target ownership handoff for workflows that truly need exclusive
  authority.

The lease registry is not limited to two characters. A fake-runtime fixture
uses Luxur as owner with croflux, Tirax, and Braxa queued for one resource; they
acquire FIFO with strictly increasing fences as each prior owner ends.

`WorkflowHandoff` is intentionally point-to-point: one source owner and one
exact target owner. No broadcast or "any worker" primitive is required by the
production scripts. The tested round-trip giver/Jang/giver baton remains valid
advanced coverage for workflows that need durable ownership completion, but it
should not be the default master-train coordination path.

## Direct port

A direct port preserves the production module almost literally. It keeps:

- local `start` and `ready` flags per configured giver;
- the configured participant order;
- the task-specific safe-stop and restart/advance policies;
- the game-level nod/GIVE/ACCEPT sequence;
- one timeout per phase followed by log/cleanup/continue.

The only fundamental replacement is native exact-target messaging instead of
LNet. The implemented small surface is:

```lua
local sent = dr.workflow.send("Jang", "handoff start", {
  ttl_ms = 4 * 60 * 1000
})

local notice = dr.workflow.receive({
  timeout_ms = 4 * 60 * 1000
})

local queued = dr.workflow.drain()
```

`send` means "accepted into this exact active target script's bounded
mailbox," not "the target acknowledged or completed the workflow." `receive`
returns the message ID, exact source owner, target owner, text, and enqueue/
expiry timestamps, or `reason = "timeout"`. `drain` consumes the currently
queued messages for that exact script owner in FIFO order. No lease, renewal,
fencing token, or acknowledgement is required.

Giver skeleton:

```lua
local COORDINATOR = "Jang"

local sent = dr.workflow.send(
  COORDINATOR,
  "handoff start",
  { ttl_ms = 4 * 60 * 1000 }
)
if sent.reason ~= "sent" then
  dr.log("HANDOFF: could not notify Jang", sent.reason)
  return
end

local ok, problem = pcall(function()
  safe_stop_current_task()
  travel_to(2800)

  local ready = dr.workflow.send(
    COORDINATOR,
    "handoff ready",
    { ttl_ms = 4 * 60 * 1000 }
  )
  assert(ready.reason == "sent")

  local start = dr.wait_regex("^Jang nods to you\\b", {
    timeout_ms = 6 * 60 * 1000
  })
  assert(start.reason == "match")

  transfer_payload(COORDINATOR)
  dr.command("nod " .. COORDINATOR)
end)

if not ok then
  dr.log("HANDOFF ERROR", problem)
end
safe_cleanup()
return_to_origin()
```

Jang skeleton:

```lua
local flags = {}
for _, giver in ipairs(configured_participants) do
  flags[giver] = { start = false, ready = false }
end

local function observe(notice)
  local giver = notice.source_owner.character_id
  if flags[giver] and notice.text == "handoff start" then
    flags[giver].start = true
  elseif flags[giver] and notice.text == "handoff ready" then
    flags[giver].ready = true
  end
end

local notice = dr.workflow.receive({ timeout_ms = 4 * 60 * 1000 })
if notice.reason == "message" then observe(notice) end

local giver = first_configured_ready_pair(flags)
if giver then
  local ok, problem = pcall(function()
    safe_stop_current_task()
    travel_to(2800)
    dr.command("nod " .. giver)
    receive_until_final_nod(giver)
  end)
  if not ok then dr.log("HANDOFF ERROR", problem) end
  flags[giver] = { start = false, ready = false }
  safe_cleanup()
  return_to_origin()
end
```

Application helpers shown above are script modules, not claimed engine APIs.
The production behavior does not require a reliable-delivery protocol. A send
can fail because the exact target script is inactive or its mailbox is full; a
receive can time out; both are ordinary logged outcomes.

## Recommended native redesign: simple first

The recommended redesign keeps the same coordination semantics while improving
only boundaries the engine can make genuinely safer:

1. Replace LNet with a bounded native exact-target mailbox.
2. Keep local booleans for `start` and `ready`; they are appropriate state
   for this short-lived workflow.
3. Use native dispatch-bound transactions for nod, GIVE, ACCEPT, container
   operations, and their one-shot timeouts.
4. Make training activities cooperative task modules with explicit safe
   checkpoints and a simple `resume`, `restart`, or `advance` outcome.
5. Use typed room/hands/inventory/bleeding state where captured parser evidence
   supports it. Keep text matching where the parser does not yet know enough.
6. On any coordination or game failure, emit bounded evidence, clean up, and
   continue. Do not add automatic retries unless a real repeated failure proves
   one specific retry is worthwhile.

This is a native redesign because it removes LNet, process-global hooks, and
cross-script mutation; gives each active script an exact mailbox; and turns
task interruption into an explicit contract. For collection, only Jang reads
the mailbox and owns the flags. The other participants do not hold a mirrored
workflow state. It is intentionally not a distributed transaction system.

## Optional lease/fencing path

Leases remain first-class for different problems:

- two scripts genuinely competing for one exclusive workflow resource;
- stale actors must be prevented from issuing protected work;
- ownership must survive an asynchronous claim and transfer;
- a caller explicitly wants durable acknowledged completion.

The existing round-trip baton fixture proves giver → Jang → the same giver and
target-stop recovery with a newer replacement fence. A script may choose that
path, but master-train should not pay its acquire/handoff/ack/renew/release cost
for ordinary start/ready notices.

## Implemented evidence and remaining gaps

The simple coordination transport is now implementable:

- `WorkflowMessageRegistry` is Qt Core-only, bounded to 1,024 pending messages,
  limits text to 1,024 characters and TTL to one hour, and preserves FIFO order.
- Accepted notices survive source-script exit. Target-script exit deletes only
  that exact owner's mailbox, so a replacement script cannot consume stale
  notices.
- `dr.workflow.send`, `receive`, and `drain` resolve owners internally. Lua
  cannot provide a target script ID, generation, or owner key.
- A fake-runtime fixture sends Luxur, Tirax, and Braxa to one named Jang
  coordinator and proves exact-source FIFO. Another fixture delays Jang and
  proves the notices remain after both senders finish.
- The standalone mailbox harness passes 10 tests; runtime passes 10; the full
  workflow-Lua harness passes 14, including the optional round-trip baton and
  target-stop recovery.

The cooperative task and executable-comparison checkpoint is now implemented:

- `CooperativeTaskOrchestrator` is Qt Core-only, one-active-task-per-owner,
  bounded, and acts only at script-declared checkpoints.
- Provisional `dr.task` exposes begin, request, checkpoint, resume, finish, and
  current operations. `resume`, `restart`, `advance`, and `finish_current`
  remain explicit script outcomes rather than engine automation.
- `examples/master-train/direct_port.lua` implements the simple local-flag
  path. `coordinator_authority.lua` keeps the same authority/failure model and
  adds safe checkpoints.
- `engine-task-examples` executes both modules and proves deterministic
  three-participant ordering, no lease dependency, one attempt on failure, and
  all four task policies.

`ENGINE_COOPERATIVE_TASKS.md` records the exact contract and evidence.

The remaining gameplay-evidence gaps are:

1. Typed inventory does not yet contain enough container, quantity, held/worn,
   or stable item identity to replace all pouch/box/scroll text logic honestly.
2. Nods, offers, GIVE, and ACCEPT can use scoped response transactions now;
   typed interaction events should be added only if capture evidence proves
   they materially improve the real flow.
CPU-bound `while true do end` remains covered by the separate bounded
instruction-hook checkpoint in `ENGINE_LUA_EXECUTION_SAFETY.md`; message and
lease semantics remain uninvolved.

## Freeze decision

The pre-freeze gates are complete. The final authorized run used four real
prompt-ready sessions, proved three exact senders reaching one authority,
three FIFO lease successors with increasing fences, and two independent
cooperative-task policies. It sent no gameplay command. The exact post-live
source then passed the complete 54-build/403-test and laboratory matrix.

Simple message, optional lease/handoff, and cooperative-task v1 result schemas
are frozen independently. Exact named targets remain the contract; broadcast
or group claim is still intentionally absent. This preserves the smaller
native replacement for LNet without turning a deliberately pragmatic game
script into a recovery system it does not need.
