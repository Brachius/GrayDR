GrayDR - a DragonRealms client with built-in scripting
======================================================

Release: {{RELEASE}}

GrayDR is a free DragonRealms client for Windows 10 and 11 (64-bit). It is
written in C++ with Lua scripting built in, so everything it needs is in
this one folder: no installer, nothing else to download, and no separate
launcher. It logs in to the game by itself.


GETTING STARTED
---------------
1. Unzip the whole GrayDR folder somewhere you own, for example Documents.
   Do not put it in Program Files.
2. Double-click GrayDR.exe. The first time, Windows may say "Windows
   protected your PC" because the program is not signed by a company:
   click "More info", then "Run anyway".
3. The GrayDR Sessions window opens. Click "Add Account...", type your
   Play.net account name and password, and pick the server. The login is
   saved and locked to your Windows user, so you type the password once.
4. Every character on the account shows as a row. Pick one and click
   "Launch". Each character plays in its own window, and you can run
   several at once.

To open the Sessions window again later: Window > Sessions Launcher.


WHAT IS IN THE FOLDER
---------------------
  GrayDR.exe        The game window. Each character gets its own.
                    Settings > Configuration Studio sets up every script
                    for each character: weapons, armor, spells, where to
                    hunt, what to train, what to keep and sell.
  AccountBoard.exe  One window that watches all your characters at once:
                    who is logged in, what each one is doing, and any
                    problems.
  DataEditor.exe    Edits the game facts the scripts use: spells, hunting
                    zones, crafting tools, and the game's answers to
                    commands. Most players never need it.


SCRIPTS
-------
Type a script name with a dot in front of it in the command line. A few of
the main ones:

  .master-train        trains your skills in a loop: hunting, crafting,
                       magic, lore and more, as set in Configuration Studio
  .hunt                hunts in the zone you set
  .go2 <place>         walks you anywhere on the map, for example .go2 bank
  .healme              gets your wounds healed
  .sell-loot           sells your loot
  .repair-dropoff      takes your gear to be repaired
  .repair-pickup       collects it again
  .forge  .sew  .alchemy  .enchant  .workorders   crafting

Set a character up in Configuration Studio before running its scripts.
If GrayDR loses the connection, it logs back in by itself.


YOUR SETTINGS
-------------
The first time you start GrayDR it makes a "profiles" folder next to
GrayDR.exe. It holds your saved logins, settings, window layout and logs.

To update to a new release: close every GrayDR window, then copy the new
release's files over the old ones. Your profiles folder is not in the zip,
so it stays as it is.


PROBLEMS
--------
Report a problem on the GrayDR GitHub page, under the Issues tab. Say what
you did, what you expected, and what happened. Attach the newest log for
that character from profiles\default\logs. Logs contain your character's
game text, so look one over before you post it.


THE FINE PRINT
--------------
You are responsible for following Simutronics' policies on scripting.
GrayDR is a free fan project and is not affiliated with or endorsed by
Simutronics. The program is MIT licensed and the scripts are GPL-2.0: see
LICENSE.txt and THIRD-PARTY-NOTICES.txt. The source code is on GitHub.
