# Lua Local-File Safety

## Risk and measured baseline

Lua's instruction hook cannot interrupt a standard-library C function. A
permanent child-process harness therefore measured retained file APIs before
changing policy. Ordinary 8 MiB local reads and writes completed in 32-39 ms,
and one-mebibyte `loadfile`/`dofile` fixtures completed in 12-15 ms.

The unchanged engine did not return within 1,500 ms when `io.open` read from a
connected Windows named pipe. `loadfile` and `dofile` blocked on the same pipe.
The parent harness killed each disposable child, so collecting this evidence
could not wedge the offline suite. Lua's built-in file-module searcher rejected
that exact pipe path immediately in the tested MinGW runtime, but it had no
engine-owned policy and was not relied upon as a safety boundary.

## Boundary

The retained pathname APIs now pass through one engine-owned local-file gate:

- `io.open` and filename-based `io.output`;
- `loadfile` and `dofile`;
- `os.remove` and `os.rename`;
- `package.searchpath`; and
- file-based `require`, through a replacement Lua-file searcher that uses the
  guarded search and loader functions.

The gate accepts relative paths and absolute paths on fixed local or RAM-disk
drive roots. It rejects UNC, device, root-relative, drive-relative, wildcard,
alternate-data-stream, Windows reserved-device, and existing reparse-point
paths before calling the C runtime. `loadfile()` and `dofile()` without a path
are rejected rather than falling back to standard input. Preloaded modules and
ordinary local pure-Lua modules remain available.

This is a trusted-script reliability boundary, not an adversarial filesystem
sandbox. A local path can change after validation, hard links remain ordinary
files, and a fixed drive may have behavior outside the engine's control. If
real scripts eventually need network/reparse-backed files, expose that access
through a separately bounded engine service instead of weakening the
synchronous Lua entry points.

## Accepted evidence

After policy, all pipe probes reject in 0 ms with a visible `local regular
file` diagnostic and the same Lua state successfully runs a recovery script.
The harness also rejects reserved device aliases across every retained entry
point. Its positive fixtures preserve 8 MiB local reads/writes, `loadfile`,
`dofile`, local `package.searchpath`, file-based `require`, `io.output`, rename,
and removal.

The permanent target is `engine-lua-file-safety`; it is part of the automated
Engine Lab test inventory. Full-gate counts and the clean build identifier are
recorded in `ENGINE_STATUS.md` and `ENGINE_HANDOFF.md` after validation.

No package, stable GrayDR file, normal Lich script, profile, or live session is
part of this policy checkpoint.
