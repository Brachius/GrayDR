# Lua Low-Allocation Native CPU Safety

## Scope

This checkpoint measures retained Lua standard-library operations that can
consume substantial CPU while executing inside C without proportionally large
allocations. The Lua instruction hook cannot preempt those calls until they
return. This is a focused boundary for the measured string-pattern and sort
paths, not a universal deadline for every native call.

The permanent `engine-lua-native-cpu-safety` harness runs pressure cases in
disposable child processes with an outer timeout, then verifies rejection and
same-state recovery after policy is installed.

## Red-first evidence

Against the previous policy:

- `string.match("^a*a*a*a*a*a*a*a*a*b$", string.rep("a", 256))`
  remained inside the native Lua pattern matcher past the two-second child
  deadline and had to be terminated;
- one-mebibyte literal searches with 1,024- and 4,096-byte needles took about
  60-63 ms and 208 ms;
- eight-mebibyte literal searches took about 130-167 ms for 64- and 256-byte
  needles;
- default `table.sort` took about 53-57 ms for 100,000 items, 152-166 ms for
  250,000, 321-334 ms for 500,000, and 695-727 ms for one million; and
- none of those native calls was interrupted by the Lua VM instruction hook.

The pathological Lua-pattern timeout is the correctness-critical result. The
larger sorts establish an evidence-based compatibility boundary instead of
removing normal sorting preemptively.

## Policy

`LuaEngine` now wraps retained string matching and sort entry points:

- `string.find`, `string.match`, `string.gmatch`, and `string.gsub` accept at
  most 8 MiB of input and 256 bytes of pattern;
- Lua pattern metacharacters are rejected for those APIs, with guidance to use
  the bounded native PCRE2-backed `dr.match`, `dr.captures`, or
  `dr.wait_regex` APIs;
- `string.find(..., true)` preserves explicit plain-search semantics, including
  metacharacters treated literally;
- literal find, match, gmatch, and gsub behavior remains available within the
  bounds; and
- `table.sort` accepts at most 100,000 items.

These limits are engine-owned constants rather than mutable script settings.
The existing 32 MiB Lua allocator remains the separate control for
memory-backed expansion. Lua hook control and closure-upvalue access are also
removed, preventing scripts from disabling the execution guard or recovering
the original unwrapped standard-library functions.

## Accepted evidence

After policy:

- the former pathological pattern rejects in 0 ms;
- 1 MiB searches with 1,024- and 4,096-byte patterns reject in about 4 ms;
- 250,000-, 500,000-, and one-million-item sorts reject in 0-1 ms;
- the exact accepted 8 MiB/256-byte literal worst case succeeds in about
  167 ms;
- the accepted 100,000-item sort succeeds in about 55 ms; and
- every rejected case successfully runs a follow-up script in the same Lua
  state.

A red-first capability assertion also caught implementation drift: the docs
said `debug.sethook` was absent, but hook and upvalue controls were still
available. The accepted fixture proves those escape hatches are now removed;
the audited 276-script corpus contains no use of them.

The focused compatibility matrix passes 6 targets/55 tests. The final
`native-cpu-debug-gate-20260811` pipeline compiled 51 production/test targets
under the corrected single-release qmake contract and passes 48 targets/345
tests, 40 tooling runs/143 assertions, six fixtures/18 replays/81 assertions,
capture promotion, six-state memory, the 100,000-match benchmark, 25 six-
connection load children, all application links, and GUI smoke. GUI PID 8564
was absent afterward.

No package, profile, normal Lich script, stable GrayDR file, or live session
was touched.

## Remaining boundary

This checkpoint does not prove that every retained C function is time-bounded.
Future native capabilities must still be inventoried and measured before they
inherit a safety claim. Operating-system stalls and any unreviewed native call
remain outside the Lua VM instruction deadline.
