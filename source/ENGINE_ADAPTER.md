# Frontend adapter

`GrayEngine::RuntimeAdapter` is the frontend-neutral boundary for the
prototype. A frontend creates one adapter around a `RuntimeCoordinator`, adds
characters by ID, and subscribes to character-scoped signals. It does not need
to know about `QTcpSocket`, `XmlParserThread`, `GameDataContainer`, Lua
coroutines, or command dispatch.

Typical ownership looks like this:

```cpp
auto* coordinator = new GrayEngine::RuntimeCoordinator(parent);
auto* adapter = new GrayEngine::RuntimeAdapter(coordinator, parent);

adapter->addCharacter("cleric");
adapter->addCharacter("warrior");
adapter->openCharacter("cleric", host, port, sessionKey);
adapter->submitCommand("cleric", "look");
adapter->runScript("cleric", scriptPath, &error);
```

For a bounded command response, `submitCommandResponse(...)` creates a
character-scoped transaction whose cursor and response timeout begin at that
command's actual dispatcher event, not at request receipt. Completion is
reported through `responseTransactionFinished(id, transactionId)` and consumed
with `takeResponseTransactionResult(...)`. Cancelling a transaction before
dispatch also removes its queued command so ownerless work cannot run later.
Callers identify intent as `Manual`, `Script`, or `Control`; that source is
retained on the dispatch event and transaction result.

For direct login, the adapter also exposes `authenticateCharacter(...)`; it
retrieves the game session key and opens the character automatically.

The adapter forwards raw text, prompt, vitals, roundtime, room, status,
combat, connection, command, and script lifecycle events with the character ID
attached. `state(id)` provides read-only-by-convention access to the current
parsed snapshot for widgets that need to refresh on demand.
`responseJournal(id)` exposes the same bounded sequence journal used by Lua and
the localhost JSON adapter; frontends must not create a parallel response ring.
`transportLedger(id)` exposes read-only diagnostic access to the bounded,
private in-memory game-socket ledger. Exact inbound/outbound payloads are not
included in control JSON or persisted by the adapter; session-key writes are
explicitly marked as authentication secrets.
Completed results are retained for at most five minutes and capped at 256 per
session, so adapters should consume or explicitly cancel each transaction.

This is an API boundary, not yet a replacement for the existing GrayDR
window/session widgets. The isolated GUI build compiles the adapter alongside
GrayDR, while the adapter test proves that a separate frontend can consume the
events and submit commands without reaching into parser or socket internals.
