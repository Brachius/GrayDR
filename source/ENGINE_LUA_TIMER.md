# Engine Lab cooperative Lua timer

## Corpus evidence

The repeatable 276-file census finds 1,237 timing calls in 185 files. The two
largest spellings are 665 `pause` calls in 162 files and 570 `waitrt?` calls in
117 files. Roundtime already has a typed event-driven wait; a plain bounded
duration wait was the remaining common timing primitive.

## Provisional native contract

```lua
dr.wait_ms(250)
```

`dr.wait_ms(milliseconds)` accepts an integer from 0 through 3,600,000. Zero
returns immediately. A positive value yields the current Lua coroutine and
resumes it from the Qt event loop after the single-shot deadline. Prompt,
text, room, inventory, and other game events do not wake it.

The name and millisecond unit are provisional until native-script ergonomics
are reviewed. The engine does not create a global `pause` or copy Ruby's
implicit seconds contract. A later optional compatibility helper can convert
seconds to this bounded primitive without adding another timer.

## Ownership and cleanup

One `LuaEngine` runs at most one coroutine, so it can own at most one active
timed wait. Stop, failure, successful completion, workflow-client replacement,
and destruction stop the timer and clear the wait state. A stopped wait cannot
resume a replacement script. Sequential waits reuse the same object, and
different character engines remain independent.

## Cost and bounds

- Retained per character: one boolean wait discriminator added to
  `LuaEngine`; normal structure padding may absorb it.
- Timer objects per character: unchanged. The existing workflow timeout
  `QTimer` was renamed and reused as the general Lua wait timer.
- Variable retained cost per wait: constant; no history, queue, registry
  entry, polling worker, or text allocation is created.
- Shared/global cost: zero.
- CPU: O(1) validation, timer registration, and wake handling.
- Session-length growth: none; each wait replaces the one inactive timer
  registration and terminal cleanup clears it.
- Public bound: 0 through 3,600,000 ms (one hour).

The standalone `engine-lua-timer` harness first failed because `dr.wait_ms`
was absent. Its accepted cases cover zero and positive waits, event isolation,
sequential reuse, stop/restart cleanup, two-character independence, invalid
types/ranges, and recovery after rejection.

## Validation evidence

The dedicated `timer-gate-20260811` run on RYZEN built all 55 registered
targets in 636,895 ms and passed all 414 tests across 52 test executables. The
tooling suite passed 71 runs/270 assertions; all 18 replay runs passed 114
assertions; capture promotion, six-state memory, native matching, localhost
load, every application link, and offscreen GUI smoke passed.

The companion scale gate passed the 16 workflow-Lua tests and measured a
2,961,408-byte private-memory delta across 64 real Lua states, or 46,272 bytes
per state. Five fresh 64-connection/100-message loads all passed; the minimum
throughput was 2,757,723 bytes/second and the maximum elapsed time was 123 ms.
