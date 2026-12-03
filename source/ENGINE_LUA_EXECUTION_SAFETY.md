# Lua execution-slice safety

This checkpoint prevents a pure-Lua runaway such as `while true do end` from
holding one character's shared Qt event loop indefinitely. It is intentionally
separate from cooperative task checkpoints and workflow leases.

## Runtime contract

Every call to `lua_resume` receives a fresh 250 ms uninterrupted execution
slice. A Lua count hook samples every 10,000 virtual-machine instructions. If
the wall-clock slice deadline has expired, the hook force-yields to C++.
`LuaEngine` recognizes that yield as engine preemption, discards the coroutine,
and completes the script as failed with a diagnostic such as:

```text
lua execution slice exceeded 250 ms without yielding (observed 250 ms)
```

The forced yield is not raised as an ordinary Lua error. Script `pcall` cannot
catch it and restart the runaway before the host regains control. Nested Lua
coroutines inherit the hook; even when a nested yield returns through
`coroutine.resume`, the owning C++ guard retains the preemption flag and fails
the outer script when control returns.

Ordinary script yields are unaffected. `dr.wait_prompt`, response waits,
workflow waits, and other native suspension points return normal `LUA_YIELD`
without the preemption flag. The next event-driven resume receives a new
250 ms slice. This is not a total script lifetime or total CPU quota.

Safe portions of the Lua debug library remain available. Hook control and
closure-upvalue access are removed before user source loads, so a script cannot
replace/clear the engine guard or recover an original function hidden behind a
capability wrapper. The 276-script census plus a direct corpus search found no
existing Lich/custom use of those debug controls.

## Lifecycle behavior

Preemption uses the existing `scriptFinished(false, error)` path. Therefore a
runaway script:

- is recorded as failed in `ScriptSupervisor`;
- loses queued and active command work owned by its cancellation context;
- releases local command-resource and coordinator workflow leases;
- cancels its active cooperative task; and
- clears active script identity so another script can start normally.

There is no second cleanup path and no lease-based attempt to recover a Lua
thread that is still executing.

## Evidence

The standalone `engine-lua-guard` harness passes 8 checks. It proves bounded
force-yield, ordinary-yield distinction, finite computation, protected hook
ownership, nested-coroutine coverage, and behavior inside `pcall`.

The integrated `engine-lua-preemption` harness passes 7 checks. It proves:

- an infinite loop fails and returns control within a 1.5-second outer bound;
- ordinary wait/resume cycles rearm without failure;
- a one-million-iteration finite fixture completes within one production
  slice;
- command, lease, task, and lifecycle cleanup after preemption; and
- a second character session progresses after the bounded runaway slice.

The affected compatibility/boundary matrix passes 12 targets/113 tests. All
seven manually enumerated `.pro` projects include the guard, and doctor audits
both required files independently. EngineHost, EngineCtl, and DevLab link.

The fresh `lua-preemption-gate-20260811` pipeline passes 39 Qt targets/303
tests and 18 tooling runs/56 assertions with zero failures. It also passes the
276-script API census, six fixtures/18 deterministic replays/81 assertions,
guarded capture promotion, six-state Lua memory measurement (47,104 private
bytes per state in that run), 100,000 native matches at about 793,650/second,
six-connection load, every application link, and offscreen GUI smoke. The
smoke process was cleaned up. No package, profile, Lich script, or live session
was touched.

## Explicit limits and next evidence

The instruction hook runs only while Lua virtual-machine instructions execute.
It cannot interrupt a C/C++ function that blocks before returning to Lua. This
checkpoint therefore does not claim to solve:

- synchronous filesystem/process/console calls from Lua standard libraries;
- a native engine API call that blocks internally;
- an unbounded PCRE2/native parser call; or
- operating-system stalls.

Those surfaces require separate inventory and bounded native-call policies.
They must not be described as protected merely because the Lua caller has an
instruction hook. Before a packaged API freeze, decide whether the 250 ms
deadline should remain fixed or become an engine configuration with a
conservative bounded range. Do not expose a script-level switch that can
disable the guard.

The first separate review is now implemented in
`ENGINE_LUA_CAPABILITY_POLICY.md`. Process execution and termination,
subprocess pipes, standard-input readers, interactive debugging, and arbitrary
native DLL loading are removed. Pure-Lua modules and guarded fixed-local-drive
file APIs remain available. Network/device/reparse pathname forms reject before
C-runtime I/O. See `ENGINE_LUA_FILE_SAFETY.md`.

The engine-owned `dr.*` source inventory is recorded separately in
`ENGINE_LUA_NATIVE_CALL_INVENTORY.md`. It confirms that waits yield instead of
blocking on sockets. Follow-up lines are now separately closed for direct
PCRE2 limits, Lua output/control-client backpressure, the per-state native
allocator, large state projection, retained local files, and measured
low-allocation string/sort CPU paths. See
`ENGINE_LUA_NATIVE_CPU_SAFETY.md`. None of those focused controls turns the Lua
instruction hook into a universal deadline for every present or future C call.
