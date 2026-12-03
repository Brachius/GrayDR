# Lua Engine-Owned Native Call Inventory

## Scope

This review covers C++ functions exposed through `dr.*`. It is separate from
the Lua standard-library capability policy. The purpose is to identify calls
that can keep the engine thread inside C++ after the Lua instruction hook has
stopped running.

The classifications below are based on source tracing, not timing claims.

## Call classes

| Class | Lua surface | Current behavior |
| --- | --- | --- |
| Command submission | `dr.send`, `dr.command` | Submits to the in-memory router. `dr.send` returns an ID; `dr.command` registers a response transaction and yields. Neither waits synchronously for a socket response. |
| Event waits | `dr.wait_prompt`, `wait_roundtime`, `wait_room`, `wait_inventory`, `wait_container`, `wait_combat`, `wait_vital`, `wait_text` | Records wait state and yields. Timers/events resume the coroutine later. |
| Regex | `dr.match`, `dr.captures`, `dr.wait_regex`, response patterns in `dr.command` | Pattern compilation and matching run synchronously through direct PCRE2 10.47 16-bit matching with caller-owned match/depth/heap limits and JIT disabled. Wait APIs yield after bounded validation; response evaluation returns structured `regex_error` on resource exhaustion. |
| State reads | `dr.state`, vital/room/status/combat accessors, inventory/container accessors and searches | Copies or projects current in-memory state synchronously; no filesystem or network I/O. A permanent harness covers typed state through 20,000 items, flat projection through 100,000, and missing search through 250,000 without truncating parser-owned state. |
| Local resources | `dr.acquire_lease`, `renew_lease`, `release_lease` | Bounded in-memory registry operations. |
| Workflow | `dr.workflow.*` | Calls the injected local `WorkflowClient`. Immediate operations use bounded coordinator registries; wait/receive operations register a timer or result ID and yield. No peer network wait occurs inside the Lua call. |
| Cooperative tasks | `dr.task.*` | Bounded in-memory state transitions and record projection. Checkpoints do not wait. |
| Output | `dr.log` | Emits synchronously with a 64-argument/65,536-byte per-call limit. In EngineHost the signal path can flush stdout and an optional log file. Each EngineCtl client's queued output is capped at one mebibyte; a stalled client is aborted on overflow. |

## Bounded native-regex surface

`NativeMatcher` bounds patterns to 4,096 characters, input to 1,048,576
characters, match operations to 100,000, backtracking depth to 1,000, and
interpreter heap to 8,192 KiB. The direct PCRE2 static library is 16-bit,
Unicode-enabled, and built without JIT.

The matcher cache is now a 256-entry LRU `QCache` keyed by pattern and options.
The red-first matcher-safety harness proves that a 257th unique valid pattern
evicts an entry instead of growing a long-lived character's cache.

The standalone safety harness now runs each adversarial expression in a
disposable child process with a 2,000 ms outer kill boundary, so a wedged match
cannot wedge the test runner. With the unchanged Qt matcher and production JIT
policy, `^(a+)+$`, `^(a|aa)+$`, and `^(a?){64}a{64}$` returned ordinary valid
no-match results in 308 ms, 230 ms, and 443 ms respectively. A one-mebibyte
linear baseline matched in 1 ms. Two adversarial probes exceeded the Lua VM's
250 ms execution slice, proving that input-size limits and the Lua instruction
hook do not bound synchronous native regex execution.

The three adversarial probes now terminate with structured `match_limit`
failures in 2-4 ms rather than returning ordinary no-match after 230-443 ms.
The one-mebibyte linear baseline remains 1 ms. Direct Lua calls fail visibly;
Lua/JSON response transactions distinguish `regex_error` and expose the exact
`regex_failure` from compile-time `invalid_pattern`.

The focused matrix passes 4 targets/52 tests. The full gate passes 43
targets/327 tests, 28 tooling runs/106 assertions, 18 replays/81 assertions,
25 load-process launches, all links, and GUI smoke. Smoke PID 10632 was
confirmed absent. See `ENGINE_REGEX_SAFETY.md`.

## Bounded output surface

The permanent `engine-lua-output-safety` harness measures real discard,
flush-per-line file, and deliberately stalled EngineCtl paths in disposable
child processes. Pre-policy evidence showed that one 64 MiB output call could
cross the 250 ms VM slice and that a non-reading control client could accumulate
about 5.7 MiB of queued output.

`dr.log` now accepts at most 64 arguments and 65,536 total UTF-8 bytes per call.
EngineControlServer caps each client at one mebibyte of queued output and aborts
the slow client on overflow. The full gate proves an eight-mebibyte burst still
reaches normal sinks while the stalled subscriber is disconnected at a maximum
observed 1,018,474-byte queue. See `ENGINE_LUA_OUTPUT_SAFETY.md`.

## Bounded native allocation surface

Native Lua standard-library allocation/expansion occurs before an engine call.
Before policy, 64 MiB `string.rep`, `string.gsub`, and `table.concat` results all
succeeded, consumed roughly 134-145 MiB of peak process working set, and did not
trigger the instruction guard; rep and gsub took 289 ms and 375 ms.

Every Lua state now uses an engine-owned allocator capped at 32 MiB. The 8 MiB
baseline calls preserve normal semantics, while all 64 MiB pressure calls fail
with `not enough memory` in 0-111 ms and the same state successfully runs its
next script. See `ENGINE_LUA_NATIVE_ALLOCATION_SAFETY.md`.

## Bounded low-allocation CPU surface

The permanent native-CPU harness found a pathological Lua pattern that remained
inside the C matcher past a two-second child deadline. Default `table.sort`
measured about 53-57 ms at 100,000 items, 152-166 ms at 250,000, 321-334 ms at
500,000, and 695-727 ms at one million, with no instruction-hook intervention.

Retained string matching now accepts literal semantics only, with 8 MiB input
and 256-byte pattern caps; regex patterns route to the already bounded
PCRE2-backed `dr.*` surface. `table.sort` is capped at 100,000 items. Rejected
cases recover on the same state, while exact accepted boundaries retain normal
behavior. This closes the measured low-allocation paths, not every possible
native call. See `ENGINE_LUA_NATIVE_CPU_SAFETY.md`.

## Lower-priority surfaces

Retained standard-library pathname calls have now been measured separately.
Before policy, `io.open`/read, `loadfile`, and `dofile` remained blocked past a
1,500 ms child deadline on a Windows named pipe. The local-file gate now covers
`io.open/output`, `loadfile/dofile`, `os.remove/rename`, `package.searchpath`,
and file-based `require`; all pipe probes reject in 0 ms and recover on the
same Lua state. Ordinary fixed-drive files and pure-Lua modules remain
available. See `ENGINE_LUA_FILE_SAFETY.md`.

State projections and inventory/container searches have now been measured at
adversarial synthetic sizes. A 20,000-item typed JSON projection took 223 ms;
the same Lua `dr.state` path took 192 ms and 11.2 MiB of Lua allocation. Flat
inventory projection of 100,000 items took 57 ms, and a 250,000-item missing
search took 121 ms. These results do not justify truncating observed state.

The one-mebibyte EngineCtl boundary rejects a 10,000-item requested state as
`response_too_large` and preserves the connection. No response is silently
cut off; paging remains evidence-triggered future work. See
`ENGINE_STATE_PROJECTION_SAFETY.md`.

Command, workflow, task, and ordinary wait calls contain no blocking socket or
filesystem operation in the reviewed path. This does not exempt future
implementations: any new `dr.*` C++ function must be classified here and must
not inherit `guarded` status merely because its Lua caller is guarded.

## Related evidence

- `ENGINE_LUA_EXECUTION_SAFETY.md` covers VM instruction preemption.
- `ENGINE_LUA_CAPABILITY_POLICY.md` covers removed and retained standard-
  library capabilities.
- `ENGINE_RUNTIME_SAFETY.md` covers the separate Qt parser regex-JIT policy.
- `ENGINE_REGEX_SAFETY.md` records the adversarial harness and native-limit
  decision.
- `ENGINE_LUA_OUTPUT_SAFETY.md` records synchronous output and control-client
  backpressure measurements and limits.
- `ENGINE_LUA_NATIVE_ALLOCATION_SAFETY.md` records retained Lua expansion
  measurements and the per-state allocator budget.
- `ENGINE_STATE_PROJECTION_SAFETY.md` records large typed/flat/control state
  measurements and the no-truncation decision.
- `ENGINE_LUA_FILE_SAFETY.md` records blocking named-pipe evidence and the
  retained local-regular-file boundary.
- `ENGINE_LUA_NATIVE_CPU_SAFETY.md` records the pathological Lua-pattern and
  large-sort evidence plus the retained literal/sort boundary.
