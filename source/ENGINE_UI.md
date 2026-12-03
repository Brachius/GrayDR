# Isolated GrayDR frontend

The normal launch path is the isolated frontend used to exercise the engine.
It retains the copied GrayDR game window, command line, connection wizard,
profiles, and display behavior while the session parser also feeds the new
engine state and Lua runtime. The existing primary GrayDR window remains a
useful single-session baseline; the added multi-session controls are not yet a
production gameplay frontend.

For ordinary testing, launch:

```text
D:\GrayDR-EngineLab\Launch Engine Lab.cmd
```

The launcher points at the current isolated package and keeps the stable
GrayDR/Lich installation separate.

## Primary GrayDR session

The File menu includes **Run Engine Lua...** and **Stop Engine Lua**. The
selected script runs in the current primary GrayDR session and uses the same
command queue as the engine runtime; script errors and lifecycle messages
appear in the normal game output.

The copied connection wizard can remember the password using Windows account
protected storage. **Auto-login next time** can then advance through the
wizard automatically. This is local convenience for the isolated copy; it does
not modify the stable GrayDR credentials or profiles.

## Engine Sessions development dock

The **Engine Sessions** dock is a development/control surface for exercising
independent engine sessions. It is intentionally useful for authentication,
commands, Lua lifecycle checks, structured-state inspection, and offline/live
validation, but its small shared output area is not suitable for normal
multi-character DragonRealms gameplay. It must not be described as the
finished multi-character client.

Enter a local ID and click **Add** to create an independent engine row. Select
a row to use its command field, **Send**, Lua controls, or **Configure** for
that character's Configuration Studio scope. A row can connect through
**Open** or authenticate through the EAccess fields.

The dock can remember engine-session profiles, including encrypted passwords,
and can auto-authenticate saved rows on startup. The current test target is six
characters, but the UI is row-based rather than limited to six.

The Lua controls are:

- **Run Lua** — run the selected script for the selected row;
- **Stop Lua** — stop the selected row’s script;
- **Run Lua All** — run the selected script for every engine row;
- **Stop Lua All** — stop scripts for every engine row.

Each row keeps its own captured output history. Selecting a row restores that
history instead of clearing it. When the output view is already at the bottom,
new output keeps it pinned to the newest text; scrolling upward manually is
preserved so older output can be read.

The engine dock is optional in the copied frontend and does not alter the
stable GrayDR installation.

## Required gameplay frontend

Before the isolated frontend is considered usable for real multi-character
play, every active character needs a full-size gameplay surface: its own game
text, command entry, room/state views, script status and controls, and clear
session identity. These surfaces may be full-window tabs, detachable windows,
or an equivalent workspace, but switching characters must not squeeze all
gameplay through the current dock output box. Each character remains an
independent session and may run different commands and workflows
simultaneously.

This is frontend construction over the existing `EngineSession`/
`RuntimeAdapter` contracts. The engine core must remain unaware of windows,
tabs, docks, or Qt Widgets, and the eventual gameplay surfaces must use the
same command and state interfaces as EngineCtl, Lua, and the development dock.
Configuration Studio is a separate first-class settings interface; completing
it does not imply that this gameplay workspace is complete.

## Developer diagnostic window

The `--engine-lab` flag remains available for low-level coordinator testing:

```text
GrayDR.exe --engine-lab
```

It opens the prototype diagnostic surface instead of the normal GrayDR
window. It does not provide DragonRealms login. The output is fed by the
frontend-neutral `RuntimeAdapter`, which remains the reference boundary for a
tighter GrayDR panel or another frontend later.
