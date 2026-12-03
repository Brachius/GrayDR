GrayDR 0.1.7 - Phase 11 plain Cinzel chrome
==============================================

This build uses compact, original StormFront-inspired dock framing with
blue-edged title capsules, recessed pane borders, dark tabs, scrollbars, and
splitters. It also restores the flat-black top chrome with a compact GrayDR
title bar that retains dragging, resizing, maximize/restore, and Windows snap.
Window Appearance settings continue to control game text, dock text,
command-line colors, fonts, roundtime, and cast-time colors.

The compact 9 point Consolas defaults and responsive Experience wrapping from
Phase 4 are retained. Saved font choices continue to override the defaults.
Command Line background-color selection, the ornate border treatment, and the
roundtime/cast-time graphics are retained.

Normal profile login remains the primary connection method. To use a fresh
Simutronics launch file as an optional fallback instead, choose:

  File > Connect from SAL (with Lich)...

Then select the downloaded .sal file. GrayDR reads its GAMEHOST, GAMEPORT, and
KEY values and starts the configured Lich connection with that authenticated
game session. The temporary login key is not displayed or saved by GrayDR.
Expired or malformed SAL files are rejected with an error message.

Phase 11 retains the five faceted bottom vitality jewels and removes the
experimental outlined/icy text renderer. Experience and all dock-window text
again use their normal configurable fonts and colors. Small dock titles and
dropdown menus use the readable Phase 9 typography. The user-supplied Cinzel
Decorative files are used plainly, without outline or texture effects, only
for the main GrayDR title and the top File/Settings/Window/Profile/Help bar.

GrayDR bundles Cinzel Decorative from Google Fonts. Copyright (c) 2012
Natanael Gama. The font is distributed under the SIL Open Font License 1.1;
the full license is embedded with the font resources and included as
LICENSE-CinzelDecorative.txt.

For normal use, double-click:

  Launch GrayDR.cmd

The GrayDR Launcher lists every saved DragonRealms character from Lich. Choose
any character and click Launch (or double-click the character). It logs that
saved entry in through Lich, starts an isolated matching GrayDR profile, and
shows currently active GrayDR sessions. Refresh reloads both lists.

No PowerShell window or typed command is required. The underlying profile-only
launcher can still be used directly when needed:

  powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "C:\path\to\GrayDR\launcher.ps1" -Profile Jang

Each profile stores its own client and window settings under:

  profiles\<profile name>\

Profile names may contain letters, numbers, underscores, and hyphens.

On the first launch of a profile, the launcher initializes these defaults:

  Ruby: C:\Ruby4Lich5\4.0.5\bin\ruby.exe
  Lich: C:\Ruby4Lich5\Lich5\lich.rbw
  Arguments: --no-gtk --dragonrealms --stormfront -g $host:$port

Existing client.ini files are never overwritten. If this installation uses
different Ruby or Lich paths, pass -Ruby and -Lich to the launcher when
creating that profile. GrayDR intentionally has no Frostbite scripting menu.
