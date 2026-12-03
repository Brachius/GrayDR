# Multi-character runtime

`RuntimeCoordinator` owns independent `CharacterRuntime` objects. The
prototype test creates six runtimes and verifies that each has separate state,
Lua execution, and command queues. Six is the current test/UI target, not an
engine hard limit; character IDs are stored dynamically so a larger session
set can be supported later as resource and layout work allows.

The coordinator can open either a raw test socket or a keyed StormFront
session. Keyed sessions send the session key and XML frontend handshake, then
prefix subsequent commands with `<c>` just like GrayDR's direct game path.

`authenticateCharacter(...)` is the isolated direct EAccess login path. It
retrieves a game host, port, and session key for one character, then feeds that
session into the same runtime. Multiple authenticator objects can run in
parallel, one per character, without sharing parser state or Lua state.
