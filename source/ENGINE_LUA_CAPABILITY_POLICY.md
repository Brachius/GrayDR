# Lua Native Capability Policy

## Purpose

The Lua instruction guard can preempt runaway Lua virtual-machine work, but it
cannot interrupt a C function that does not return. The first native-call
review therefore narrows the standard-library surface available to engine
scripts before any packaged API freeze.

This is a capability boundary. Memory-backed expansion and pathname-based
file access now have separate engine-owned limits, but this is not a claim
that every retained native call is time-bounded.

## Removed capabilities

`LuaEngine::installCapabilityPolicy` removes these entries after the standard
libraries open and before user source loads:

- `os.execute` and `os.exit`, so a script cannot launch a shell command or
  terminate the host process;
- `io.popen`, so a script cannot create a subprocess pipe;
- `io.read`, `io.lines`, `io.input`, and `io.stdin`, so scripts cannot wait on
  process-standard input;
- `debug.debug`, so scripts cannot enter the interactive debug console;
- `debug.gethook` and `debug.sethook`, so scripts cannot inspect, replace, or
  clear the engine-owned instruction hook;
- `debug.getupvalue`, `debug.setupvalue`, `debug.upvalueid`, and
  `debug.upvaluejoin`, so scripts cannot recover or replace original C
  functions retained behind capability wrappers;
- `package.loadlib`, native-module searchers 3 and 4, and the contents of
  `package.cpath`, so scripts cannot load arbitrary native DLLs.

## Preserved capabilities

The first policy intentionally retains compatibility needed by trusted local
scripts:

- pure-Lua `require` through preload and the guarded local-file searcher;
- the engine-supplied `lich_compat` preload module, which captures only the
  existing native `dr.command` function and grants no new host capability;
- ordinary literal `string.find`, `string.match`, `string.gmatch`, and
  `string.gsub` within engine-owned input/pattern limits; regex semantics are
  supplied by the bounded PCRE2-backed `dr.*` APIs;
- `table.sort` for up to 100,000 items;
- `package.preload` and `package.path`;
- `io.open`, filename-based `io.output`, and ordinary file handles for local
  regular-file paths;
- `loadfile`, `dofile`, and `package.searchpath` for local regular-file paths;
- `os.remove` and `os.rename` for local regular-file paths;
- non-process `os` functions such as `clock`, `date`, `time`, and `difftime`;
- the ordinary base, coroutine, string, table, math, utf8, and safe debug
  functionality.

The reviewed example Lua corpus does not call any removed function. The Ruby
compatibility census is useful intent evidence, but it is not proof about how
future Lua scripts will spell the same operation.

## Residual native-call risk

Retained file operations execute in C and are not interruptible by the Lua
instruction hook while the call is in progress. The child-process fixture
proved that `io.open`/read, `loadfile`, and `dofile` could block on a Windows
named pipe. Every retained pathname entry point now rejects network, device,
root-relative, drive-relative, alternate-stream, reserved-device, wildcard,
and existing reparse-point paths before entering the C runtime. Relative and
fixed-local-drive files remain compatible. See `ENGINE_LUA_FILE_SAFETY.md`.

This local-file policy narrows the observed stall path; it is not a filesystem
sandbox or a universal native-call deadline. Any future need for remote or
reparse-backed files belongs behind a bounded engine service.

Retained standard-library string/table functions also execute in C. The output
safety harness measured `string.rep` constructing a 64 MiB string in 236 ms,
before the bounded `dr.log` call rejected the result. The dedicated native-
allocation harness then measured 64 MiB `string.rep` and `string.gsub` calls at
289 ms and 375 ms with no instruction-hook intervention. Every Lua state now
uses a 32 MiB engine allocator budget; those pressure calls fail visibly and
the state recovers for its next script. This bounds memory-backed expansion,
not arbitrary CPU-only native work. See `ENGINE_LUA_NATIVE_ALLOCATION_SAFETY.md`.

The same evidence-first rule applies to PCRE2, parser, and future native API
calls. This checkpoint narrows a known high-risk surface; it does not make all
C calls bounded.

Low-allocation CPU paths are measured separately in
`ENGINE_LUA_NATIVE_CPU_SAFETY.md`. Before policy, a pathological Lua pattern
remained in native matching past a two-second child deadline and one-million-
item `table.sort` took about 695-727 ms without instruction-hook intervention.
The retained string APIs now use bounded literal semantics and route regex work
to `dr.*`; sort is capped at 100,000 items. Accepted-boundary and rejected
fixtures all prove same-state recovery. This remains a focused policy, not a
universal native-call deadline.

## Evidence

The standalone `engine-lua-capabilities` harness was run red first against the
unrestricted standard libraries, then passes 4/4 after the policy and retained-
path fixture were added. It proves the removed process/native-loading surface,
pure-Lua preload and file-searcher modules, `loadfile`, `dofile`, file-handle
access, and the protected execution hook.

The affected compatibility matrix passes 6 targets/64 tests. The fresh full
gate passes 41 Qt targets/313 tests, 24 tooling runs/88 assertions, six
fixtures/18 deterministic replays/81 assertions, guarded capture promotion,
25 independent six-connection load processes, every application link, and
offscreen GUI smoke. GUI process 13116 was absent after the gate completed.

No package, profile, normal Lich script, stable GrayDR file, or live session
was touched.

The later `engine-lua-file-safety` harness records the retained local-file
baseline in disposable children and enforces rejection plus same-state
recovery for Windows device/named-pipe paths. Positive capability fixtures
also cover local file search, module loading, output, rename, and removal.

The current `engine-lua-capabilities` harness passes 5/5, including preserved
literal string operations, explicit plain search, the accepted sort boundary,
visible rejection of Lua-pattern and oversized-sort cases, and the removed
hook/upvalue escape surface. The last fixture was red first: the documented
debug restriction was not actually installed until this review exposed the
implementation drift.
