# Engine Lab workflow diagnostics

This checkpoint exposes coordinator-owned workflow state without copying it
into every character's state document. The schema is observational and
frontend-neutral: GUI code, EngineCtl, and future tools consume the same
`RuntimeAdapter` projection, while the workflow registries remain owned by
`RuntimeCoordinator`.

## Schema v1

The top-level document contains:

- `schema_version` and `observed_at_ms`;
- counts for active leases, pending and retained-completed waits, pending and
  retained-completed handoffs, and pending mailbox messages; and
- detailed arrays for active leases, pending waits, pending handoffs, and
  pending messages.

Owner references include character ID, session generation, script ID, script
name, and the stable owner key. Lease and wait rows retain blocker and fencing
information. Handoff rows identify both exact parties. Mailbox rows include
their bounded text, so callers should treat this localhost diagnostic endpoint
as script-visible operational data rather than a secret-redaction boundary.

Projection does not consume retained results or mailbox messages. Observing at
a supplied time does perform the registries' normal lazy expiry/acquisition
evaluation, matching the coordinator timer's behavior. Completed wait and
handoff bodies remain available through their existing owner-bound APIs; schema
v1 exposes only their aggregate counts.

## Control surface

`EngineControlServer` accepts the global `workflow-state` operation without a
character selector. `EngineCtl --workflow-state` prints the versioned document.
Per-character state remains unchanged and does not duplicate coordinator state.

The package bridge smoke now requests `--workflow-state` and requires schema v1
plus every count key. That package-level path will be exercised only against a
new isolated package checkpoint; the stable runtime package is not modified by
this source-only change.

## Evidence

The standalone `engine-workflow-diagnostics` harness has five tests covering
empty state, active lease/blocker detail, pending exact-target handoff, pending
mailbox source/target identity and text, and expiry-driven state transitions.
The control harness additionally creates two fake character runtimes and proves
that one global query reports their shared lease/message state while ordinary
character state does not. The focused diagnostics/control/adapter matrix passes
14 tests, tooling passes 21 runs/67 assertions, all seven workflow-aware manual
projects pass dependency audit, and EngineHost plus EngineCtl link in the
isolated `workflow-control-20260811` tree.

The fresh `workflow-control-gate-20260811` pipeline passes 40 targets/309 tests,
24 tooling runs/88 assertions, six fixtures/18 replays/81 assertions, the
25-launch six-connection load gate, all links, and offscreen GUI smoke. The
smoke process was cleaned up. The same gate exposed and then verified the
separate Qt regex-JIT safety fix documented in `ENGINE_RUNTIME_SAFETY.md`.
No live session, stable executable, package, profile, or normal Lich script is
changed by this checkpoint.
