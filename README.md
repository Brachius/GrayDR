# GrayDR

A free DragonRealms client for Windows 10 and 11 (64-bit), written in C++
with Lua scripting built in. Everything it needs is in one folder: no
installer, nothing else to download, and no separate launcher. It logs in to
the game by itself. It was almost entirely written by Claude and Codex. I am
not a developer.

## Download and play

1. Download the newest **GrayDR zip** from the **Releases** section on the
   right side of this page.
2. Unzip the whole folder somewhere you own (Documents is fine, not Program
   Files).
3. Double-click **GrayDR.exe**. If Windows says "Windows protected your PC",
   click **More info**, then **Run anyway**. The program is not signed by a
   company, which is why the warning appears.
4. In the GrayDR Sessions window, click **Add Account...**, enter your
   Play.net login once, pick a character and click **Launch**.

## What you get

- **GrayDR.exe**: the game window. Each character gets its own, and you can
  run several at once. **Settings > Configuration Studio** sets up every
  script for each character: weapons, armor, spells, where to hunt, what to
  train.
- **Scripts**: type them with a dot, for example `.master-train` (trains
  your skills in a loop), `.hunt`, `.go2 bank` (walks you anywhere on the
  map), `.healme`, `.sell-loot`, plus crafting scripts (`.forge`, `.sew`,
  `.alchemy`, `.enchant`, `.workorders`).
- **AccountBoard.exe**: one window that watches all your characters at
  once.
- **DataEditor.exe**: edits the game facts the scripts use (spells, hunting
  zones, crafting tools). Most players never need it.

The README.txt in the zip has more detail, including how to update.

## Problems and ideas

Use the **Issues** tab. Say what you did, what you expected, and what
happened. Attach the character's newest log from `profiles\default\logs`.

## The code

`source` holds the C++/Qt program and the Lua scripts
(`source/deploy/common/scripts`). `data` holds the game data and the map.
It builds with Qt 5.12.12 and MinGW 7.3 from `source/FrostBite.pro`. You're welcome to download the code and change it on your own computer.
Only the owner makes changes to this repository.

The program is MIT licensed; the scripts are GPL-2.0, many of them ported
from [dr-scripts](https://github.com/elanthia-online/dr-scripts). See
`LICENSE` and `THIRD-PARTY-NOTICES.txt`. GrayDR is a free fan project and is
not affiliated with or endorsed by Simutronics.
