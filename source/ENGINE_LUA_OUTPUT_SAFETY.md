# Lua Output Safety

## Scope

`dr.log` is a synchronous engine-owned native call. Its signal path can reach
same-thread console and flush-per-line file sinks, and EngineCtl subscribers can
stop reading while the engine continues producing events. This checkpoint
measures those paths before imposing policy.

It does not claim to bound the Lua work used to construct a log argument.
Standard-library calls such as `string.rep` execute before `dr.log` receives the
result and are tracked separately.

## Standalone harness

The permanent `engine-lua-output-safety` target launches each probe in a
disposable child process with a 10-second parent kill boundary. The child runs
the real `RuntimeAdapter::scriptOutput` path against:

- a discard receiver;
- a temporary flush-per-line text file; and
- a localhost EngineCtl subscriber that deliberately stops reading.

The initial unbounded measurements showed that an eight-mebibyte single call
completed in roughly 36-85 ms depending on the sink, while 256 calls of 32 KiB
completed in roughly 14-73 ms. The non-reading subscriber accumulated about
5.7 MiB of queued server output during the burst. A single 64 MiB payload took
roughly 289-321 ms, crossing the 250 ms Lua VM slice while C++ was running.

## Policy

`dr.log` now accepts at most 64 arguments and 65,536 total UTF-8 bytes per call,
including tab separators. A larger call fails visibly in Lua before emitting a
partial output event.

EngineControlServer now limits each client's queued output to one mebibyte. If
the next JSON line would exceed that limit, or a socket accepts only a partial
write, the server increments an overflow diagnostic. An oversized requested
response is replaced with a compact `response_too_large` result and keeps the
connection usable. Unsolicited oversized output, accumulated slow-client queue
overflow, or a partial socket write aborts that client. A slow local tool cannot
grow shared engine memory without bound or stall other characters.

This is a per-call and per-client backpressure policy, not a log-rate limit.
Normal repeated output remains available, and file output remains synchronous.
If real scripts demonstrate a need for rate control, measure that workload
before adding buffering or dropping ordinary script messages.

## Evidence

The focused post-policy matrix passes 3 targets/34 tests. The full
`regex-limits-gate-20260811` pipeline passes 44 targets/331 tests, 30 tooling
runs/112 assertions, 18 replays/81 assertions, capture promotion, six-state
memory, native matcher and 25-process load checks, every application link, and
GUI smoke. Smoke PID 8068 was confirmed absent afterward.

In that gate, an eight-mebibyte 256-call burst reached the discard and file
sinks in 15 ms and 52 ms. The deliberately stalled EngineCtl client was aborted
after one overflow, with a maximum observed queue of 1,018,474 bytes and zero
bytes retained after disconnect. Oversized single calls emitted no output and
returned `dr.log output exceeds 65536 UTF-8 bytes`.

The same gate measured an important separate risk: constructing a 64 MiB value
with native Lua `string.rep` took 236 ms before `dr.log` rejected it. The output
limit protects sinks and socket queues but cannot inspect work that happens
before the call. That separate line is now covered by the 32 MiB per-state Lua
allocator budget and permanent expansion harness documented in
`ENGINE_LUA_NATIVE_ALLOCATION_SAFETY.md`.

No package, profile, stable GrayDR file, normal Lich script, or live session was
touched.
