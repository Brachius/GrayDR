# Engine Lab real-character workflow validation

## Scope and safety boundary

On 2026-08-11 the user explicitly authorized live testing with the saved test
accounts. The gate used Luxur and croflux from the isolated Engine Lab profile
and package `engine-lab-workflow-live-validation-c39c85a-20260811`, built from
source commit `c39c85a`.

`workflow_live_validation.rb` copied that package into a disposable
`Codex\staging` directory and copied the existing DPAPI-protected profile only
into the disposable package. It launched a separate host on localhost port
17910, selected only Luxur and croflux, and closed the host through its console
shutdown path. Normal completion deleted the temporary package, scripts, host
log, and credential copy. Stable GrayDR, the stable Engine Lab runtime,
profiles, normal Lich scripts, and the validated source package were not
modified.

The game connections were used only to prove real authentication and
prompt-ready session state. Every workflow scenario ran in coordinator memory;
the harness submitted no DragonRealms gameplay command.

## Harness-first evidence

Before connecting, the Ruby harness had standalone coverage for interleaved
bridge events, structured bridge failures, disposable package/profile staging,
generated handoff field spelling, schema-v1 counter extraction, cleanup, and
the mandatory `--ack-live` boundary. It also rejects a pre-existing bridge
listener before copying credentials. The final combined tooling suite passes
65 runs and 242 assertions.

The live bring-up intentionally retained the red evidence:

1. Both accounts reached prompt-ready state, then the first run stopped before
   a workflow scenario because Ruby 4 treated a bare request hash as keyword
   arguments. Explicit hash forwarding and an interleaved request regression
   fixed the harness.
2. Mailbox and timeout passed. The handoff completed natively, but the source
   probe asserted an invented `new_owner` key. C++ projection and existing Lua
   fixtures confirm the actual spelling is `target_owner`; the harness and API
   documentation now use and test that field.
3. Mailbox, timeout, and handoff passed. The owner-stop probe observed the
   expected active Luxur lease but looked for counts at the document root.
   Workflow schema v1 correctly stores them under `counts`; the fixed reader is
   regression-tested.
4. A fresh disposable run passed every scenario and cleanup check.

No C++ engine behavior was changed to make the live gate pass.

## Successful transitions

- Luxur and croflux each authenticated and reached a real visible game prompt.
- croflux sent `live-mailbox` to the exact active Luxur script; Luxur received
  it with croflux's structured owner identity. The final scenario completed in
  31 ms.
- Luxur performed an empty mailbox receive with one explicit 250 ms timeout;
  it returned `reason="timeout"` and continued. The scenario completed in
  280 ms.
- Luxur acquired an isolated test resource and requested an exact handoff to
  croflux. croflux acknowledged it, received a strictly newer fence, and
  released it. Luxur observed the retained acknowledged result. The scenario
  completed in 37 ms.
- Luxur acquired another isolated resource while croflux queued one FIFO wait.
  Stopping Luxur's script emitted `script_stopped`, released Luxur's ownership,
  woke croflux, and gave croflux a newer fence. croflux released it. The
  scenario completed in 79 ms.
- Final coordinator counts were zero active leases, pending waits, pending
  handoffs, and pending mailbox messages.
- The cleanup-aware report confirms both `host_stopped=true` and
  `stage_removed=true`; no EngineHost process or port-17910 listener remained.

The machine-readable, secret-free report is
`dev/evidence/workflow-live-validation-c39c85a-20260811.json`.

## Four-character and cooperative-task gate

The final authorized run used Luxur as coordinator authority with croflux,
Matza, and Dehaka as ordered participants. All four authenticated and reached
real prompt-ready state. The live runner then proved:

- croflux, Matza, and Dehaka delivered exact-target notices to Luxur in that
  order;
- those same three participants acquired one Luxur-held resource in FIFO order
  with strictly increasing fencing tokens 6, 7, and 8;
- Luxur completed the cooperative-task `resume` path through pause, explicit
  resume, continue, and finish;
- croflux completed the independent `finish_current` path and explicit finish;
- every final workflow count returned to zero; and
- the host stopped and the disposable package/credential copy was removed.

The task extension was red-first in the standalone harness. The focused runner
passes 10 runs/47 assertions and the complete tooling suite passes 66 runs/254
assertions. The secret-free reports are
`dev/evidence/workflow-live-validation-4char-20260811.json` and
`dev/evidence/workflow-live-validation-4char-task-20260811.json`.

## Freeze decision

The independent `dr.workflow` and `dr.task` v1 contracts are now frozen. Their
existing names, required options, result reasons/fields, owner-resolution
rules, and terminal cleanup semantics are compatibility commitments. Additive
fields remain possible; an incompatible change requires an explicit version.

The exact final source and tooling passed the complete dedicated gate after
live validation: 54/54 build targets, 51 test targets/403 tests, 18 replays/114
assertions, capture promotion, memory, 100,000 native matches, 25-child load,
all links, and GUI smoke. Four is the current real-session evidence level, not
the runtime ceiling. The live harness remains intentionally bounded to 2-8
sessions per invocation; the engine session manager itself is dynamic.
