# GrayDR

A free DragonRealms game client with its own built-in script engine. It logs
in to the game by itself: no Lich, Ruby, Warlock or Simutronics launcher
needed. Windows 10/11, 64-bit.

## Download and play

Get the newest zip from the **Releases** page (right side of this page),
unzip the whole GrayDR folder somewhere you own (Documents is fine, not
Program Files) and double-click **Launch GrayDR.cmd**. The README.txt inside
the zip covers first login, the four launchers and updating.

Windows may warn "Windows protected your PC" the first time because the
program is not signed by a company: click **More info**, then **Run anyway**.

## Problems and ideas

Use the **Issues** tab. Say what you did, what you expected and what
happened, and attach the character's log from `profiles\default\logs`.

## What is in this repository

| Folder | What |
|---|---|
| `source` | The C++/Qt program (GrayDR window, Account Board, Data Editor, engine) and the Lua scripts (`source/deploy/common/scripts`). The window began as a fork of [Frostbite](https://github.com/matoom/frostbite). |
| `data` | Game data: spells, hunting zones, command answers, the travel map and map images. |
| `tooling` | The build and test tool (`engine_lab_tool.rb`). It assumes the original developer's folder layout and Qt 5.12.12 with MinGW 7.3; expect to adjust paths to build it yourself. |

You are welcome to download the code and change it on your own computer.
Changes to this repository are made only by its owner.

## License

The program is MIT; the scripts folder is GPL-2.0 (many scripts are Lua ports
of the GPL-2.0 [dr-scripts](https://github.com/elanthia-online/dr-scripts)).
See `LICENSE` and `THIRD-PARTY-NOTICES.txt`.

DragonRealms is a trademark of Simutronics Corporation. GrayDR is a fan
project and is not affiliated with or endorsed by Simutronics. You are
responsible for following the game's policies on scripting.
