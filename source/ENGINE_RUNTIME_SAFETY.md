# Engine Lab Qt runtime safety

## Concurrent parser crash diagnosis

The first full `workflow-control-gate-20260811` run passed all 40 Qt targets
and 309 tests, then its single six-connection DevLab load process terminated
with no stdout or stderr. The child runner previously omitted the exit code, so
instrumentation was added before changing parser behavior.

A normal-speed 200-process reproduction produced nine failures, primarily
Windows access violations (`0xc0000005`). Lifecycle markers localized the fault
after payload delivery while parser workers were active. An opt-in Windows
stack walker then proved the faulting thread was a parser worker and resolved
the stack through `QRegularExpression::~QRegularExpression`,
`XmlParserThread::onProcess`, and `WorkQueueThread<QByteArray>::run`.

The load matrix separated burst concurrency from ordinary parsing:

- 100 launches at 1 connection x 100 messages: zero failures;
- 100 launches at 6 connections x 1 message: zero failures;
- 100 launches at 6 connections x 10 messages: zero failures; and
- 100 launches at 6 connections x 100 messages: three access violations.

Qt documents `QRegularExpression` as reentrant, but its release JIT is a
separate execution path. A symbolized Qt debug build, where regex JIT is off by
default, passed 200/200. The unchanged release build with only
`QT_ENABLE_REGEXP_JIT=0` also passed 200/200. That A/B result, plus the captured
stack, is the basis for the runtime policy; parser-wide locking was not added.

## Product policy

`GrayEngine::configureQtRuntimeSafety()` disables Qt's regex JIT before Qt
application construction in GrayDR, EngineHost, and EngineDevLab. Doctor audits
all three entrypoints. This does not disable the engine's native PCRE2 matcher:
Lua/script matching continues through the separately compiled and cached native
service. The policy only affects Qt's legacy parser regular expressions.

`HeadlessConnection` also destroys and joins its parser worker before QObject
can delete the parser's shared child data. This is deterministic teardown
hardening discovered during the same investigation; it is not claimed as the
root cause of the burst crash.

## Permanent diagnostics and gate

`EngineDevLab load --trace-lifecycle` flushes stage, module, exception, and
Windows stack-frame records on demand. Release DevLab builds retain a linker map
for resolving local frames. The automation now reports child exit/termination
status instead of only empty streams.

The normal DevLab gate launches 25 independent 6-connection x 100-message load
processes and fails on the first bad child. Its aggregate report retains the
slowest elapsed time and minimum throughput. The final gate passed all 25
launches with a 15 ms worst elapsed time and 2,120,000 bytes/s minimum.

The complete post-fix `workflow-control-gate-20260811` passed 40 targets/309
tests, 24 tooling runs/88 assertions, six fixtures/18 replays/81 assertions,
capture promotion, memory/native-match checks, all production/dev-lab links,
and offscreen GUI smoke. Smoke PID 3204 was cleaned up. No package, profile,
normal Lich script, stable executable, or live session changed.
