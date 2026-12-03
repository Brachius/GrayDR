GrayDR - a DragonRealms client with built-in scripting
======================================================

Release: {{RELEASE}}

GrayDR is a free game window for DragonRealms with its own script engine.
It logs in to the game by itself: you do not need Lich, Ruby, Warlock or the
Simutronics launcher. Windows 10 or 11, 64-bit.


INSTALL
-------
1. Unzip the whole GrayDR folder somewhere you own, for example your
   Documents folder. Do not put it in Program Files.
2. Open the folder and double-click "Launch GrayDR.cmd".
3. The first time, Windows may say "Windows protected your PC" because the
   program is not signed by a company. Click "More info", then "Run anyway".


FIRST LOGIN
-----------
1. "Launch GrayDR" opens the GrayDR Sessions window. (Later you can
   reopen it from the Window menu of any game window.)
2. Click "Add Account...", type your Play.net account name and password and
   pick the server (Prime, Test or Fallen). GrayDR saves the login, locked to
   your Windows user, so you only type the password once.
3. Each character on the account shows as a row. Select one and click
   "Launch". Every character gets its own window.

You can also log in by hand from File > Connect.


THE FOUR LAUNCHERS
------------------
  Launch GrayDR                 the game window
  Launch Configuration Studio   settings for every script, per character
  Launch Data Editor            spells, hunting zones, crafting tools and
                                command answers
  Launch Account Board          one window that watches all your characters

Scripts start with a dot in the command line, for example .hunt or .healme.


WHERE YOUR THINGS ARE
---------------------
  profiles\   your settings, saved logins, window layout and logs. Created
              the first time you start GrayDR. Keep this folder.
  app\        the program. A new release replaces this folder.

To update: close every GrayDR window (check the system tray too), delete
the old app folder, and copy in the app folder from the new release. Your
profiles folder stays as it is. If you changed anything in the Data Editor,
those changes live in app\game-data: copy the files you changed before you
delete the old app folder.


PROBLEMS
--------
Report a problem on the GrayDR download page (the Issues tab). Say what you
did, what you expected, and what happened, and attach the log for that
character from profiles\default\logs (the newest file for that character).
Logs show your character's game text, so read one before you post it if you
are unsure.


RULES OF THE GAME
-----------------
You are responsible for following Simutronics' policies on scripting and
unattended play. GrayDR is a fan project and is not affiliated with or
endorsed by Simutronics.


LICENSE
-------
Free. The program is MIT; the scripts folder is GPL-2.0. See LICENSE.txt and
THIRD-PARTY-NOTICES.txt. Source code: the GrayDR page on GitHub.
