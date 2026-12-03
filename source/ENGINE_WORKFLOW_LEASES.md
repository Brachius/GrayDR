# Engine Lab workflow-lease contract

This document tracks cross-character workflow coordination separately from
the per-character command-resource leases in `ENGINE_SUPERVISION.md`.

## Slice 1: standalone registry contract

The source-only `workflow-leases-0.1.76` contract introduces two Qt Core-only
types without runtime or Lua integration:

- `WorkflowIdentitySource` issues a monotonic session generation and constructs
  structured owners from character ID, session generation, script ID, and
  script name. Equality uses character/session/script identity; diagnostic
  names do not redefine ownership.
- `WorkflowLeaseRegistry` owns arbitrary validated workflow names, expiring
  leases, globally monotonic in-process fencing tokens, structured busy-owner
  diagnostics, owner-bound renew/release, lazy expiry sweeping, and a 1,024
  active-lease cap.

The coordinator will own exactly one identity source and registry. A restarted
character receives a new session generation, so `script:1` for two characters
or two generations cannot collide. A lease acquired after expiry receives a
strictly newer fence; the former token cannot validate, renew, or release the
replacement.

Workflow names allow letters, numbers, `-`, `_`, `.`, `:`, and `/`, with a
128-character maximum. TTL must be between 1 ms and one hour. These constraints
bound accidental or hostile key growth before any Lua surface exists.

`engine-workflow-leases` is the standalone harness. Its 10 passes cover:

- same script ordinal across two characters and a restarted session;
- structured busy owner and expiry;
- timeout recovery and stale-fence rejection;
- independent workflow names;
- same-owner renewal without fence churn;
- owner-bound renew/release;
- invalid name/TTL rejection; and
- active-registry capacity.

## Not implemented in slice 1

- `RuntimeCoordinator` ownership or `EngineSession` registration;
- lifecycle-triggered release;
- wait subscriptions, timeout/cancellation, or events;
- handoff request/acknowledgement;
- Lua or EngineCtl APIs; or
- runaway-Lua preemption (subsequently completed as a separate execution-safety
  checkpoint).

Those remain independent harness-first slices. Per-character movement, combat,
hands, inventory, and spell-preparation leases stay in each `EngineSession` and
will not be moved into this registry.

## Slice 2: runtime ownership and identity wiring

`RuntimeCoordinator` now owns one mutable workflow registry and one internally
mutable identity source. Adapters can observe the identity source only through
a const pointer; they cannot mint session generations. Each newly added
`CharacterRuntime` receives a structured workflow session identity, and
duplicate registration returns the same runtime/generation. The coordinator
constructs workflow owners from an existing character's assigned generation.

`engine-workflow-runtime` is a separate integration harness. Its 8 passes prove
coordinator ownership, distinct character generations, duplicate-registration
stability, two-runtime contention through the shared workflow registry,
continued independence of both characters' local movement leases, and
rejection of owner construction for an unknown character. The existing
adapter/control/runtime/state fixtures remain green at 24/24, and production
EngineHost/EngineCtl both link in the isolated tree.

This slice still does not treat an arbitrary script ID as active authority.
Binding owners to live supervisor records, releasing leases at lifecycle
boundaries, and wait cancellation are slice 3. No Lua or control API can reach
the workflow registry yet.

## Slice 3: lifecycle authority and bounded waits

`RuntimeCoordinator::workflowOwner` now accepts only a character and script ID,
then resolves the diagnostic script name from that character's
`ScriptSupervisor`. Unknown, guessed, and terminal script records cannot become
workflow owners. Callers therefore cannot mint authority merely by choosing a
plausible ID or name.

`WorkflowLeaseRegistry::waitForLease` returns a monotonic wait ID. Immediate or
eventual acquisition produces a structured result with the resource, owner,
expiry, and fencing token. Busy waits retain structured blocker diagnostics;
timeout, explicit cancellation, and owner termination are distinct terminal
reasons. Pending waits are FIFO by wait ID, capped at 1,024, and completed
results are capped at 256. Results remain takeable even when an immediate
completion signal occurs before the initiating call returns.

The coordinator evaluates expiry and wait deadlines every 50 ms. Releasing a
lease also evaluates waits synchronously, so the first eligible waiter does not
need to wait for the timer. Every EngineSession terminal path emits one
lifecycle event after updating the supervisor record. The coordinator then
releases all leases held by that structured owner, completes that owner's own
pending waits as `OwnerEnded`, and wakes eligible peers. A peer receives a
strictly newer fencing token; the dead owner's token remains invalid.

`engine-workflow-lifecycle` contributes 10 passes for live-record authorization,
stop/normal-finish/Lua-error cleanup, FIFO wakeup and stale-fence rejection,
owner-ended cancellation, timeout versus cancellation, and bounded pending and
completed storage, including a real event-loop timer expiry. Together with the
registry/runtime harnesses, the workflow matrix passes 28/28; the impacted runtime/control/adapter/supervision/Lua-session
matrix passes another 41/41.

This slice covers a yielding script that fails, stops, or outlives its lease.
It did not claim recovery from `while true do end`; that independent gap is now
covered by `ENGINE_LUA_EXECUTION_SAFETY.md`, without changing lease semantics.

No handoff request/acknowledgement, Lua workflow API, EngineCtl projection, or
package is claimed by slice 3. Acknowledged transfer with stale-owner rejection
is the next workflow slice.

## Slice 4: acknowledged cross-character handoff

A workflow handoff is a durable two-party transaction. The current owner
requests transfer by fencing token to one structured target owner. The source
retains the lease until that exact target acknowledges; acknowledgement issues
a strictly newer fence, changes ownership atomically, and invalidates the old
token. A guessed owner, wrong target, stale token, duplicate request, or dead
supervisor record cannot obtain authority.

Pending requests are discoverable by the intended target in handoff-ID order
and emit `handoffRequested`. Terminal records distinguish acknowledgement,
request expiry, lease end, source end, target end, and source cancellation and
emit `handoffCompleted`. Request expiry leaves the source lease intact; earlier
lease expiry invalidates the request. Source termination removes both request
and lease, while target termination cancels only the request. Pending handoffs
are capped at 512 and retained terminal results at 256.

Retained results support non-destructive lookup by both parties, avoiding a
race where only the first observer could recover a missed signal.
`RuntimeCoordinator` authorizes those lookups, request, acknowledgement,
cancellation, and target discovery by resolving character/script pairs through
currently running supervisor records. The registry's destructive take remains
an internal/test cleanup operation.

`engine-workflow-handoff` contributes 12 passes for the registry transaction,
and `engine-workflow-handoff-runtime` contributes 8 for live cross-character
authorization and lifecycle wiring. All five workflow targets pass 48/48; the
impacted runtime/control/adapter/supervision/Lua-session targets pass 41/41,
and production EngineHost/EngineCtl link in the isolated tree.

This C++/Qt Core contract is real but its Lua spelling is intentionally not
frozen. The next slice must exercise a provisional Lua surface across fake
character runtimes. Before accepting that surface as public, compare a direct
port of the existing master-train/handoff intent with a redesign using typed
state, dispatch-bound transactions, workflow leases/fences, and structured
cross-character events. No EngineCtl projection or package is claimed here.

## Slice 5: provisional Lua workflow boundary

`WorkflowClient` is a Qt Core-only, frontend-neutral boundary injected into an
`EngineSession`. `RuntimeWorkflowClient` is the per-character adapter owned by
the multi-character runtime. It resolves the currently active source and target
script records internally; Lua supplies an exact target character name but no
script ID, owner identity, generation, or fencing authority.

The provisional nested surface is `dr.workflow.acquire`, `wait`, `renew`,
`release`, `handoff`, `incoming`, `next_handoff`, `ack`, `cancel`, `result`, and
`wait_result`. Lease waits, incoming handoffs, and retained results resume Lua
from coordinator events or explicit bounded timeouts. A handoff-result timeout
does not cancel the durable request. Stopping Lua leaves lifecycle cleanup to
the supervisor/coordinator, which completes its pending lease wait as
`OwnerEnded` and wakes eligible peers.

At the slice-5 checkpoint, `engine-workflow-lua` passed 9 tests. Six behavior fixtures cover
event-driven expiry, two-runtime acknowledgement, missing/inactive targets,
explicit incoming timeout, durable request retention after a local wait
timeout, and owner-ended cleanup. A four-character fixture adds one owner plus
three same-resource waiters and proves FIFO progress, lifecycle release, and
strictly increasing fencing tokens through all three successors.

That complete isolated matrix passed 32 targets/238 tests. EngineHost,
EngineCtl, standalone DevLab, and GUI link; DevLab fixture/replay/capture,
six-state memory, native matcher, six-connection load, and offscreen GUI smoke
also pass. No stable executable, runtime package, character profile, or live
session was changed.

The API is not frozen. `ENGINE_MASTER_TRAIN_DESIGN.md` records the required
direct-port versus native-redesign review. Exact named point-to-point targets
match the observed scripts; no broadcast or any-worker claim primitive is
planned. The round-trip ownership baton and target-stop recovery are now
covered as optional advanced behavior. Cooperative task interruption and
CPU-bound runaway Lua were retained as separate harness-first work and are now
completed in their own checkpoints.

## Slice 6: simple exact-target coordinator mailbox

The production handoff review established that its successful simplicity comes
from single authority: Jang alone owns collection flags and ordering; everyone
else sends notices to Jang. Symmetric lease ownership is therefore an optional
tool, not the default coordination model.

`WorkflowMessageRegistry` is a standalone Qt Core-only FIFO mailbox. Messages
bind exact structured source and target owners, are limited to 1,024 characters
and a one-hour TTL, and share a 1,024-record capacity. Accepted notices survive
source exit. Target exit deletes only that exact owner's messages, preventing a
replacement script from consuming stale work. There are deliberately no acks,
retries, renewals, fences, retained completion maps, or remote mutable flags.

`RuntimeCoordinator` owns one registry beside the advanced lease registry.
`RuntimeWorkflowClient` resolves the sender and the named target's current
active script internally and emits availability only to that exact target. The
frontend-neutral Lua additions are:

- `dr.workflow.send(target, text, {ttl_ms=...})`;
- `dr.workflow.receive({timeout_ms=...})`; and
- `dr.workflow.drain()`.

The standalone mailbox harness passes 10 tests for three-sender FIFO,
target isolation, sender-exit retention, target/replacement cleanup, expiry,
validation, capacity, and event ordering. Runtime coverage passes 10 tests.
`engine-workflow-lua` now passes 14 tests, including Luxur/Tirax/Braxa sending
to one Jang authority, delayed drain after senders exit, one bounded timeout,
four-character lease contention, and the optional round-trip baton.

The fresh `coordinator-mailbox-20260810` gate passes 33 Qt test targets and 256
tests, 16 tooling runs/42 assertions, six fixtures/18 replays/81 assertions,
guarded capture workflow, six-state memory, native matching, six-connection
load, all production/dev-lab links, and offscreen GUI smoke. The doctor now
audits all seven manually enumerated engine projects for mailbox source/header
dependencies before compiling. No package or live session changed.

Before freezing either surface, specify cooperative task interruption, compare
a direct port with a coordinator-authority prototype, and run an explicitly
authorized real two-character validation. Keep simple mailbox and advanced
lease result schemas independently reviewable.

## Slice 7: coordinator-global diagnostics

`WorkflowStateProjection` now projects the shared lease and mailbox registries
once at the `RuntimeCoordinator` boundary. It does not replicate coordinator
state into per-character documents. Schema v1 reports active leases, pending
waits, pending exact-target handoffs, pending messages, and bounded retained
completion counts with globally structured owner identities.

`EngineControlServer` exposes the global `workflow-state` operation and
`EngineCtl --workflow-state` prints it. Projection is observational: it never
consumes owner-bound results or messages, although observing time performs the
same lazy expiry/acquisition evaluation as the coordinator timer. Message text
is intentionally visible to this localhost diagnostic client.

`engine-workflow-diagnostics` passes 5 standalone tests. The focused
diagnostics/control/adapter matrix passes 14 tests, tooling passes 21 runs/67
assertions, workflow projection dependencies are audited in all three manual
runtime/control projects, and EngineHost plus EngineCtl link in
`workflow-control-20260811`. See `ENGINE_WORKFLOW_DIAGNOSTICS.md` for the schema
and package-smoke boundary. The provisional Lua API remains unfrozen pending
explicitly authorized live validation.

## Slice 8: first real two-character validation

The explicitly authorized live gate used Luxur and croflux through a
disposable copy of package
`engine-lab-workflow-live-validation-c39c85a-20260811`. Both saved accounts
authenticated through the headless host and reached real game prompts. The
scripts then exercised only coordinator memory; no gameplay command was sent.

The final run proved exact-target mailbox delivery from croflux to Luxur, one
250 ms empty-mailbox timeout, a Luxur-to-croflux acknowledged handoff with a
strictly newer fencing token, and lifecycle cleanup in which stopping Luxur's
holding script woke croflux's queued waiter. Final coordinator counts were
zero active leases, waits, handoffs, and messages. The disposable host and both
connections were closed afterward.

Three red runs diagnosed and corrected the new Ruby live harness itself: Ruby
keyword/hash forwarding, an invented `new_owner` assertion instead of the
actual `target_owner` schema, and reading schema-v1 counts at the top level
instead of under `counts`. The successful engine behavior did not require a
C++ or Lua API change. Those harness boundaries now have standalone tests, and
the exact handoff field spelling is documented before freeze.

This completes the first live gate, not the many-character ceiling. The
four-character fake-runtime contention fixture remains green. Before freezing
the provisional API, run one real 3-4 character contention/authority test with
additional saved test sessions. See `ENGINE_WORKFLOW_LIVE_VALIDATION.md`.

## Slice 9: four-character live gate and v1 freeze

Luxur, croflux, Matza, and Dehaka all reached real prompt-ready sessions in the
disposable harness. croflux, Matza, and Dehaka delivered to Luxur's exact
authority mailbox and acquired one shared resource in the same FIFO order with
strictly increasing fences 6, 7, and 8. A red-first extension also exercised
cooperative `resume` on Luxur and `finish_current` on croflux. No DragonRealms
gameplay command was sent, final coordinator counts were zero, and all sessions
and staged credentials were cleaned up.

The post-live dedicated matrix passes 54/54 builds, 51 test targets/403 tests,
18 replays/114 assertions, and every remaining laboratory/application stage.
`dr.workflow` and `dr.task` v1 are therefore frozen independently. Existing
names, required options, result reasons/fields, exact-owner resolution, fencing
semantics, and lifecycle cleanup are compatibility contracts. Four is the
current live evidence level, not a session-manager limit.
