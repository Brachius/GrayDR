# State Projection Safety

## Scope

State projection is synchronous engine-thread work. `dr.state` first builds the
shared typed JSON projection and then copies it into Lua tables. EngineCtl state
responses additionally include legacy flat fields and serialize the complete
response for a local socket client.

The goal of this checkpoint is to measure those real paths before inventing an
item cap or discarding parser-owned state. It uses synthetic state only; no live
game or parser behavior is assumed.

## Permanent harness

`engine-state-projection-safety` populates deterministic room, vital, status,
inventory, and container records, then launches each probe in a disposable
child with a 10-second parent boundary. It measures:

- direct `DomainStateProjection::toJson` plus compact serialization;
- Lua `dr.state`;
- Lua flat inventory projection and missing-item search; and
- the real EngineCtl state request/response path.

Every report includes cardinality, elapsed time, serialized bytes, Lua
allocator use, socket overflow, and process-memory growth.

## Measurements

The accepted full-gate run measured:

| Path | Synthetic size | Elapsed | Result |
| --- | ---: | ---: | --- |
| Typed JSON | 1,000 items | 13 ms | 289,004 bytes |
| Typed JSON | 20,000 items | 223 ms | 5,495,004 bytes |
| Lua `dr.state` | 1,000 items | 11 ms | success; 613,933 Lua bytes |
| Lua `dr.state` | 20,000 items | 192 ms | success; 11,158,934 Lua bytes |
| Lua inventory | 100,000 items | 57 ms | full cardinality |
| Lua missing search | 250,000 items | 121 ms | correct false result |
| EngineCtl state | 1,000 items | 44 ms | 373,759-byte response |
| EngineCtl state | 10,000 items | 139 ms | structured size error |

The 20,000-item typed projections approach the 250 ms design slice but remain
below it on RYZEN. Those counts are deliberately adversarial, not claims about
real DragonRealms inventory size.

## Decision

Do not truncate `SessionState`, impose an arbitrary item-count cap, or add
paging to Lua based only on synthetic extremes. The 32 MiB Lua allocator already
bounds projection memory, normal and high-cardinality flat paths are well below
the slice, and preserving complete observed state is more valuable than hiding
items from scripts.

EngineCtl has a separate one-mebibyte output boundary. Before this checkpoint,
an oversized requested response incremented the overflow diagnostic and aborted
the client, leaving only a disconnect. Requested responses that exceed the
boundary now return a compact `response_too_large` error containing the encoded
and maximum byte counts; the connection remains usable. Unsolicited output or a
slow client's accumulated queue still aborts that client as before.

The harness proves the oversized state error and then successfully requests
coordinator workflow state over the same connection. No state is silently
truncated. Add paging only if a real consumer or captured state demonstrates a
need to retrieve a response above the control boundary.

## Evidence

The focused control/output/projection matrix passes 3 targets/11 tests. The
complete incremental gate passes 46 targets/337 tests, 32 tooling runs/116
assertions, 18 replays/81 assertions, capture promotion, six-state memory,
native matcher and 25-process load checks, every application link, and GUI
smoke. Smoke PID 12348 was confirmed absent afterward.

No package, profile, stable GrayDR file, normal Lich script, or live session was
touched.

## Remaining native-call work

Retained local file operations are the next unmeasured synchronous C surface.
CPU-heavy native calls whose cost does not scale with allocation also remain
outside the Lua allocator and instruction-hook guarantees.
