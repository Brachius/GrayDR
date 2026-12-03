# Engine Lab typed vital and status evidence

Typed scalar enrichment advances only from retained fixture evidence. The
legacy vital/status string maps remain unchanged while `DomainStateProjection`
adds normalized values only when the parser input supplies an unambiguous
scalar.

## Confirmed fixture behavior

`tests/fixtures/combat-vitals-status.xml` is a sanitized recorded excerpt whose
original acquisition metadata was not retained. It establishes these narrow
fixture facts:

- `progressBar` values for health and stamina are the numeric strings `81` and
  `74`;
- `indicator visible='y'` accompanies `IconSTUNNED`;
- `indicator visible='n'` accompanies `IconHIDDEN`; and
- the legacy parser state exposes those exact strings unchanged.

This is `unverified-recorded` evidence, not a claim that every DragonRealms
vital or indicator uses the same range or alphabet.

## Projection boundary

`SessionState` accepts a finite numeric vital value as `numeric_value`. A value
that is not numeric or is not finite leaves `numeric_value` unknown. Status
normalization recognizes only the exact captured lowercase values: `y` means
`active=true` and `n` means `active=false`; every other value leaves `active`
unknown. Replacing a known value with an unknown one clears the known flag so a
stale normalized value cannot leak into a later projection.

`dr.vital()`, `dr.status()`, and the legacy EngineCtl string maps keep their
original values. Typed `dr.state()` and EngineCtl `structured_state` consume
the shared normalized records. The schema remains version 1 because no field
shape changed; previously nullable fields gained fixture evidence.

## Permanent evidence

`engine-combat` exercises the recorded parser fixture. `engine-domain-state`
proves normalization, Lua projection, false-valued JSON/Lua preservation, and
known-to-unknown reset behavior. The replay manifest asserts both typed vitals
and both typed statuses in whole-buffer, one-byte, and seeded-random modes,
raising the DevLab replay gate from 90 to 114 assertions.

The focused harnesses pass 12/12 tests. A fresh 12-target parser/state/Lua/
control/runtime/GUI integration matrix passes 92/92 tests.

The final dedicated gate built all 54 targets with six target workers and four
MinGW jobs, then passed 403 tests across 51 test targets. The tooling harness
passed 47 runs/167 assertions, all 18 DevLab replays passed 114 assertions,
and GUI-smoke PID 7360 was confirmed absent after cleanup.
