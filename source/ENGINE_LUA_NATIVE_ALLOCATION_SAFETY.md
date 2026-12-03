# Lua Native Allocation Safety

## Problem boundary

The Lua instruction hook cannot run while a retained standard-library C
function owns the engine thread. The output-safety work exposed this with
`string.rep`: building the argument happened before bounded `dr.log` could
inspect it.

This checkpoint addresses memory-backed native expansion. It does not claim to
preempt every native call that can consume CPU without allocating, and it does
not replace the separate file-I/O risk recorded in the capability policy.

## Standalone measurement

The permanent `engine-lua-native-allocation` target launches each case in a
disposable child process with a 10-second parent kill boundary. It measures
baseline and pressure-sized `string.rep`, `string.gsub`, and `table.concat`
through the real `LuaEngine`, recording elapsed time, result size, execution-
guard outcome, process private bytes, peak working set, and Lua allocator use.

Before policy, all 64 MiB results succeeded and the instruction guard did not
intervene:

| Call | Elapsed | Peak working-set growth |
| --- | ---: | ---: |
| `string.rep` | 289 ms | about 134 MiB |
| `string.gsub` | 375 ms | about 145 MiB |
| `table.concat` | 92 ms | about 135 MiB |

The first two exceeded the nominal 250 ms VM slice while inside C and still
completed successfully. This confirms the instruction hook is not a native
allocation boundary.

## Policy

Every `LuaEngine` now creates its state with one engine-owned allocator capped
at 32 MiB. The allocator accounts reallocations, rejects growth beyond the
per-state budget, and exposes current and lifetime-peak Lua bytes for tests and
future diagnostics.

The policy is deliberately below the pressure results and above the measured
8 MiB compatibility cases. It applies to all Lua allocations rather than
wrapping selected library functions, so scripts retain normal string/table API
semantics and newly used native expansion paths inherit the same bound.

Allocation refusal is a visible Lua `not enough memory` failure. The failed
script is cleaned up normally, and the same Lua state must successfully execute
a subsequent script; the harness enforces that recovery contract for every
pressure case.

## Post-policy evidence

In the fresh full gate:

- all 8 MiB baselines succeeded in 11-49 ms;
- 64 MiB `string.rep` failed in 0 ms;
- 64 MiB `string.gsub` failed in 111 ms;
- 64 MiB `table.concat` failed in 18 ms;
- every pressure case returned `not enough memory`, stayed below 32 MiB of
  tracked Lua allocation, and recovered on the same state; and
- the six-empty-state DevLab baseline remained 54,613 private bytes per state.

The `native-allocation-gate-20260811` pipeline passes 45 targets/334 tests, 31
tooling runs/114 assertions, 18 replays/81 assertions, capture promotion,
six-state memory, native matcher and 25-process load checks, every application
link, and GUI smoke. Smoke PID 9208 was confirmed absent afterward.

No package, profile, stable GrayDR file, normal Lich script, or live session was
touched.

## Remaining native-call work

Large engine state projections are the next engine-owned measurement surface.
Retained file operations remain synchronous C calls. Native functions that can
perform expensive CPU work without proportionate allocation still require
evidence before they can be called time-bounded.
