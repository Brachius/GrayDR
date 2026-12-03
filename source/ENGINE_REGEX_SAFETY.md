# Native Regex Execution Safety

## Scope

This policy covers the regex engine used by `dr.match`, `dr.captures`,
`dr.wait_regex`, and response patterns in `dr.command`. It is separate from the
GrayDR parser's Qt regular expressions and from Lua VM instruction preemption.

## Measured baseline

`engine-native-matcher-safety` runs each adversarial probe in its own child
process. The parent has a 2,000 ms hard boundary and kills an unfinished child,
which makes the diagnostic harness recoverable without pretending a C++ worker
thread can be cancelled safely.

With the existing Qt 5.12 `QRegularExpression` implementation and production
JIT-disabled runtime policy:

| Probe | Result | Child time |
| --- | --- | ---: |
| `^(a+)+$` against 256 `a` plus `!` | valid, no match | 308 ms |
| `^(a|aa)+$` against 256 `a` plus `!` | valid, no match | 230 ms |
| `^(a?){64}a{64}$` against 64 `a` | valid, no match | 443 ms |
| `^a+$` against one mebibyte of `a` | valid, match | 1 ms |

These are diagnostic timings, not portable deadlines. Their significance is
that two probes exceeded the Lua VM's 250 ms execution slice while the matcher
reported no execution-limit error. The Lua instruction hook cannot run while
the engine thread is inside native matching.

## Implemented policy

`NativeMatcher` now uses the official PCRE2 10.47 C API directly in 16-bit mode
so `QString` subjects and capture offsets retain their UTF-16 representation.
JIT is not compiled into the static library. Every matcher context enforces:

- 100,000 match operations;
- 1,000 nested backtracking frames;
- 8,192 KiB of interpreter heap;
- the existing 4,096-code-unit pattern and one-mebibyte input caps;
- the existing 256-entry compiled-pattern LRU.

`PCRE2_ERROR_MATCHLIMIT`, `PCRE2_ERROR_DEPTHLIMIT`, and
`PCRE2_ERROR_HEAPLIMIT` map to distinct `NativeMatchFailure` values. Lua direct
matches raise a visible script error. Response transactions return
`reason=regex_error` plus `regex_failure`, while compile-time invalid patterns
remain `invalid_pattern`. EngineCtl JSON exposes the same distinction.

PCRE2 documents `pcre2_set_match_limit` as protection against expressions with
large search trees and `pcre2_set_depth_limit` as a bound on nested
backtracking. Pattern directives may lower caller limits but cannot raise them.
Qt 5.12's public `QRegularExpression` API does not expose those controls. The
Engine Lab tool therefore generates and fingerprints one static PCRE2 build,
passes its include/library paths to every qmake target, and audits all 11
projects that manually compile `nativematcher.cpp`.

Official references:

- https://github.com/PCRE2Project/pcre2/releases/tag/pcre2-10.47
- https://pcre2project.github.io/pcre2/doc/pcre2api/
- https://pcre2project.github.io/pcre2/doc/pcre2build/

## Acceptance evidence

The standalone PCRE2 harness proves UTF-16 Unicode matching, caller-side limit
enforcement, and that `(*LIMIT_MATCH=...)` cannot raise the caller's limit. The
adapter harness preserves options, named and absent captures, zero-length
matching, default character-class behavior, size caps, and cache eviction.

The three adversarial probes now return structured `match_limit` failures in
2-4 ms; the one-mebibyte linear baseline still matches in 1 ms. The permanent
outer 2,000 ms child boundary remains a fail-safe diagnostic, not the product
execution mechanism.

The focused matrix passes 4 targets/52 tests. The fresh full gate passes 43
targets/327 tests, 28 tooling runs/106 assertions, six fixtures/18 replays/81
assertions, the synthetic capture workflow, six-state memory measurement,
100,000-match benchmark, 25 six-connection load children, every application
link, and GUI smoke. Smoke PID 10632 was confirmed absent afterward.
