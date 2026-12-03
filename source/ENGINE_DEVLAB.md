# Engine Lab developer laboratory

`EngineDevLab.exe` is the permanent offline fixture, replay, memory, and local
load tool for the isolated engine. It uses the production parser, state bridge,
Lua runtime, and headless socket classes; it never substitutes a second parser.

The normal automated run is:

```text
Engine Lab Tool.cmd build-devlab --tree <tree>
Engine Lab Tool.cmd devlab --tree <tree>
```

The automation writes one machine-readable result per operation to
`<build tree>\devlab-report.jsonl`. Validated packages retain the same report
as `ENGINE_DEVLAB_REPORT.jsonl` for later comparisons.

The self-contained many-character scale gate is:

```text
Engine Lab Tool.cmd scale --tree <tree> --dedicated
```

It fails fast through doctor, tooling tests, required builds, the 64-runtime
workflow/Lua fixture, and 64-state/64-connection measurements. For a fast
measurement-only rerun against an already-built tree, use `devlab-scale`; its
machine-readable output is `<build tree>\devlab-scale-report.jsonl`.

## Fixture provenance

`tests\fixtures\manifest.json` records a SHA-256 hash, repository-sanitization
status, description, and one provenance category for every retained fixture:

- `live-verbatim-sanitized`: byte-preserving live traffic with secrets and
  personal data removed;
- `live-derived`: based on confirmed live traffic but reduced or edited;
- `synthetic`: deliberately generated protocol input;
- `malformed-regression`: deliberately incomplete or malformed input retained
  to reproduce a defect;
- `protocol-assumption`: expected behavior not yet confirmed against live
  traffic;
- `unverified-recorded`: historical recorded input whose acquisition metadata
  was not retained.

Do not upgrade provenance merely because a fixture looks realistic. New live
captures must be sanitized before they enter `tests\fixtures`, and the manifest
hash must describe the sanitized repository copy.

The manifest also owns expected-state assertions and replay plans. The standard
matrix verifies every fixture as a whole buffer, one-byte chunks, and
seeded-random chunks. Assertions may address the shared `structured_state`
object, including schema version, provenance, completeness, and explicit nulls.
Dot-separated numeric path segments index JSON arrays from zero, allowing the
manifest to assert individual typed items, vitals, and statuses without a
custom one-off harness.
Parser-only replay has no EngineSession journal and therefore uses source
sequence zero; integrated EngineSession tests verify nonzero event ordering.

## Capture format

The reusable capture format is UTF-8 JSON Lines. The first object is:

```json
{"format":"graydr-capture-v1","provenance":"synthetic","sanitized":true,"description":"example"}
```

Each following object contains a monotonic offset, direction, and exact Base64
payload:

```json
{"offset_ms":12,"direction":"inbound","payload_base64":"PHByb21wdD4="}
```

Directions are `inbound` and `outbound`. Base64 preserves exact bytes without
assuming that all protocol traffic is valid UTF-8. The native core can load and
save this format now. Optional event fields retain transport sequence,
connection epoch, command ID/source/owner, purpose, private-data status, and
authentication-secret labels. Sanitized headers retain source-capture and
review-plan SHA-256 hashes plus the sanitizer version. Old v1 captures without
these optional fields remain readable.

## Commands

```text
EngineDevLab.exe validate-fixtures --manifest <manifest.json>
EngineDevLab.exe verify-replays --manifest <manifest.json>
EngineDevLab.exe replay --fixture <raw.xml> --mode whole
EngineDevLab.exe replay --fixture <raw.xml> --mode fixed --chunk-size 1
EngineDevLab.exe replay --capture <capture.jsonl> --mode random --chunk-size 31 --seed 20260810
EngineDevLab.exe memory --states 6
EngineDevLab.exe match-bench --iterations 100000
EngineDevLab.exe load --connections 6 --messages 100
EngineDevLab.exe sanitize-capture --acknowledge-reviewed-plan --input <private.jsonl> --plan <plan.json> --output <sanitized.jsonl>
EngineDevLab.exe promote-capture --acknowledge-reviewed-promotion --capture <sanitized.jsonl> --review <review.json> --manifest <manifest.json>
EngineDevLab.exe compare-reports --baseline <old.jsonl> --current <new.jsonl>
```

Replay modes are whole-buffer, fixed-size chunks, and deterministic random
chunks. A fixed random seed must reproduce the same chunk boundaries.

Memory output reports process private bytes and working set before and after
initializing the requested number of real `LuaEngine` instances. Results are
baselines, not hard pass/fail limits. Compare like-for-like builds and investigate
sustained regressions.

Load output uses localhost-only fake sockets. It waits until every submitted
prompt has passed through every connection's production parser before reporting
elapsed time and throughput. It does not connect to DragonRealms or running
GrayDR sessions.

## Offline many-character scale evidence

The scale gate intentionally combines distinct layers instead of
pretending a socket count alone proves script orchestration:

- `engine-workflow-lua` constructs 64 dynamic `CharacterRuntime`s backed by
  real Lua states, proves 64 distinct session generations, sends 63 messages
  through `dr.workflow.send`, and drains them in FIFO order at one authority;
- the same target keeps 64 independent scripts active simultaneously across
  four different workload bodies, resumes them in reverse order, and verifies
  every character receives only its own expected result;
- `memory --states 64` measures 64 real `LuaEngine` instances; and
- five separate `load --connections 64 --messages 100` children exercise 64
  concurrent localhost sockets and production parser workers per launch.

The 2026-08-11 RYZEN gate passed every layer. The focused workflow-Lua target
reported 16/16 tests, and the exact repeatable end-to-end run measured a
2,928,640-byte private-memory delta for 64 Lua states (45,760/state), and five
successful 64-connection loads with 6,400 messages per launch; the slowest
launch took 122 ms and the minimum measured throughput was 2,780,327
bytes/second. Earlier runs also passed with a 2,220,032-byte private delta and
a slowest 795-ms load, so these
numbers are observations rather than product guarantees.

This proves repeatable offline correctness and bounded resource behavior at 64,
not 64 live DragonRealms logins. The separately authorized live gate currently
proves four real prompt-ready sessions. Neither number is a hardcoded runtime
ceiling.

`compare-reports` compares like-for-like Lua private-byte and local-load
measurements and, when both inputs contain it, cached native-match throughput.
It reports whether input workloads match and does not enforce a performance
threshold.

`match-bench` repeatedly executes one cached `QRegularExpression` through the
same `NativeMatcher` used by Lua. It verifies that every operation matches and
that only one compiled cache entry exists.

## Private capture boundary

The native proxy records exact bidirectional bytes but is deliberately guarded:

```text
EngineDevLab.exe capture-private --acknowledge-private-capture \
  --upstream-host <host> --upstream-port <port> \
  --listen-port <local-port-or-0> --capture-seconds <seconds> \
  --output <private-staging.jsonl>
```

Output is always marked `sanitized=false`, and the command refuses paths under
`tests\fixtures`. Sanitized fixture promotion is a separate reviewed operation.
Building this command does not authorize connecting it to DragonRealms.

## Durable ledger capture and export

`TransportLedgerCapture` is an opt-in RAII attachment for an `EngineSession`'s
ledger. Once explicitly started with private-capture acknowledgment, it writes
the header once and flushes every future byte event before bounded in-memory
retention can evict it. It never backfills old history and must be finished
before its ledger is destroyed. No frontend or runtime enables it by default.

`CaptureWorkflow::exportPrivateLedger` is the snapshot alternative. It exports
only retained events after the requested sequence and fails if the ledger's
discard counters prove any requested history was lost. Both paths refuse an
existing destination and any destination beneath `tests\fixtures`.

## Reviewed sanitization and promotion

Sanitization is deliberately plan-driven; the tool cannot infer every account,
character, or personal identifier. A private review plan is versioned JSON:

```json
{
  "version": 1,
  "reviewed": true,
  "provenance": "live-verbatim-sanitized",
  "description": "reviewed room capture",
  "redactions": [{
    "label": "character",
    "direction": "inbound",
    "find_base64": "QWxpY2U=",
    "replacement_base64": "VVNFUlg=",
    "minimum_matches": 1,
    "maximum_matches": 1
  }],
  "required_absent_base64": ["QWxpY2U="]
}
```

Find/replacement byte strings must have equal length, so event boundaries and
timing remain stable. Rules operate on the full stream for one direction and
therefore catch values split across socket reads. Match bounds fail closed.
Authentication-labelled writes are automatically replaced byte-for-byte while
preserving line endings. Every `required_absent_base64` value is checked across
the final inbound and outbound streams. The reviewed plan remains private; its
exact hash, not its sensitive contents, is stored in the sanitized capture.

Sanitization writes only to staging outside `tests\fixtures`. Promotion is a
second acknowledged step with a separate review file containing version 1,
`reviewed: true`, a safe `.jsonl` fixture path, description, and non-empty
expected-state assertions. It accepts only captures marked reviewed and
sanitized with source/plan hashes, writes the new fixture without overwriting,
atomically replaces the manifest, and rolls back the new fixture if validation
fails. Capture fixtures replay only inbound events through the production
parser; outbound events remain available as evidence but are ignored by parser
replay.

The normal DevLab automation runs this entire path with synthetic secrets and a
temporary copy of the fixture corpus before memory and load benchmarks. No live
capture or retained private artifact is involved.

## In-process transport ledger

Each headless `EngineSession` now also owns a bounded, private in-memory
`TransportLedger`. It shares the character's monotonic `EventSequence` with the
normalized response journal and records connection epochs, exact binary socket
reads/writes, timestamps, and command provenance. Authentication-bearing
session-key writes are marked separately from ordinary private traffic.

This ledger is diagnostic runtime history, not a fixture promotion shortcut.
It is not exposed by EngineCtl and has no automatically enabled disk writer.
Retention evictions report discarded event, byte, and sequence totals instead
of losing history silently. The standalone `engine-transport`,
`engine-capture-workflow`, fake-socket `engine-headless`, and synthetic CLI
smoke tests verify this boundary without contacting DragonRealms.

The core-only `engine-domain-state` harness separately verifies schema-v1
records, unknown-field behavior, EngineSession ordering for room/inventory/
container/vital/status observations, and Lua consumption of the same projection
used by JSON adapters.
