# Warlock 3 Lua comparison input

This is a bounded source comparison, not a dependency or a request to alter the
installed Warlock client. The inspected official repository is
`https://github.com/sproctor/warlock3` at commit
`e7b56a4947c04aa2523f1ca55dd79faf102fd7dc` (2026-08-10).

## Useful confirmation

Warlock's current Kotlin Multiplatform design reinforces several Engine Lab
choices:

- scripting is a separate module behind `WarlockScriptEngine` and
  `ScriptInstance` interfaces rather than GUI objects;
- Lua uses one state per script and exposes a small host binding layer;
- higher-level conveniences such as `MatchList` and variable access are Lua
  bootstrap code over host functions;
- end-to-end Lua tests execute real temporary scripts against a fake client;
- the desktop app can run directly from source and can replay a file or stdin;
  and
- stop/suspend state is owned by the script instance, with waits tied to its
  lifecycle.

Those are useful patterns, but the Engine Lab already has stronger versions of
most of them through `EngineSession`, fixture replay, bounded Lua states, and
the permanent automation pipeline.

## Boundaries not to copy

The inspected implementation also shows why Warlock should remain comparison
material rather than an engine template:

- host bindings bridge suspend work with `runBlocking`, so a native binding can
  block the script thread;
- response waits consume a shared event flow without an Engine Lab-style
  command dispatch sequence or explicit data-loss result;
- regular-expression waits use the platform `Regex` directly without the
  Engine Lab's PCRE2 match/depth/heap limits;
- `LuaScriptInstance.start` receives a command handler, but Lua `put` calls the
  client directly instead of using that supplied handler;
- the public Lua surface is intentionally small and does not provide typed
  state, structured command results, multi-character workflow coordination, or
  the Engine Lab's output/allocation/file/native-CPU boundaries; and
- its compatibility-style `MatchList` waits indefinitely and returns only the
  caller object selected by the first matching event.

## Decisions for this engine

Keep the Warlock ideas that improve testability: real-interpreter fake-client
tests, a thin bootstrap over native functions, source-run ergonomics, and
replay-first diagnosis. Keep the Engine Lab's stricter architecture: one
dispatcher, dispatch-scoped response transactions, bounded PCRE2, typed state,
explicit terminal reasons, and no blocking GUI or socket work inside Lua
bindings.

The first `lich_compat.bput` slice follows that conclusion. It is Lua policy
over the existing native transaction and does not recreate Warlock's event-flow
wait or Lich's process-global queue.
