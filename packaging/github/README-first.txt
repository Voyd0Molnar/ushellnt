µShellNT - the GitHub edition
=============================

This folder is the whole program. Nothing is installed: unpack it anywhere
you like (your own folder, a USB stick) and run it from there.

Start it
--------
  bin\ushellnt-guard.exe

The guard starts the shell and brings it back if it crashes. A welcome
window opens at the first start (Esc closes it; Ctrl+Alt+Shift+H opens it
again). To start the shell at sign-in, use its welcome window's Start page,
or in a command prompt in the bin folder: ushellnt msg autostart on

Windows warns the first time ("Windows protected your PC")
-----------------------------------------------------------
This edition is not signed: signing is left to the Microsoft Store edition,
which the Store signs. SmartScreen warns about programs that are unsigned or
not yet downloaded by many people ("reputation"), so it warns here at the
first start; choose "More info", then "Run anyway". It asks once per copy.

Before you do, check that the zip is the one that was published: next to it
on the release page is a .sha256 file with its checksum. In PowerShell:

  Get-FileHash .\uShellNT-<version>-github-x64.zip -Algorithm SHA256

or in a command prompt:

  certutil -hashfile uShellNT-<version>-github-x64.zip SHA256

The hash shown must equal the one in the .sha256 file (case does not
matter). The same zip always has the same hash: it is packed the same way
every time. If they differ, do not run it - download it again from the
project's GitHub Releases page only.

Where your settings live
------------------------
  %LOCALAPPDATA%\uShellNT

An empty file named "portable" in the bin folder keeps everything in
bin\data instead, beside the program.

What this edition changes in Windows
------------------------------------
Only what you turn on: starting at sign-in (an HKCU "Run" value), the
bundled fonts installed for your account.
Explorer's taskbar stays unless you choose to replace it (the welcome
window's Start page, on trial first); the shell gives it back when it
quits.
The full list: docs/system-changes.md in the source.

If Windows' taskbar is gone
---------------------------
µShellNT gives it back when it quits or crashes. Should it still be missing
(the shell and its guard both ended in Task Manager, say):

  double-click Restore-taskbar.cmd in this folder

It asks a running shell to give the taskbar back until it restarts; with no
shell running (or a frozen one) it shows the taskbar itself. Should the
program not start at all (files missing), it puts the taskbar's auto-hide
setting back with Windows' own tools and restarts Explorer. Pressing the
Windows key also shows it, and so does restarting Windows Explorer in Task
Manager (Ctrl+Shift+Esc). Ctrl+Alt+Del always works, kiosk mode included.

If the shell looks wrong or keeps crashing
------------------------------------------
Press Ctrl+Alt+Shift+F11, or double-click Safe-mode.cmd in this folder:
µShellNT starts again with its own plugins only, the default dock and no
effects. Restarting it from its menu goes back to the normal start. After
three quick crashes it starts in safe mode by itself. Then write a problem
report (the bar's menu, "Report a problem...") - docs/support.md in the
source says where to send it. What 1.0 was and was not tested on:
docs/known-limits.md.

Before you delete this folder
-----------------------------
Double-click Uninstall.cmd in this folder. With the shell still running it:
undoes what µShellNT set up in Windows (start at sign-in, fonts installed
for your account, kiosk policies), quits
the shell, gives Windows' taskbar back, removes the start-at-sign-in value
when it starts this copy, and asks before deleting your settings. Then
delete the folder.

By hand instead, in a command prompt in the bin folder, while it runs:

  ushellnt msg cleanup        lists what would stay behind in Windows
  ushellnt msg cleanup now    undoes it

then quit it (ushellnt msg quit) and delete the folder and
%LOCALAPPDATA%\uShellNT.

Moved the folder?
-----------------
If µShellNT starts at sign-in and you move or re-unpack the folder, start
it once from the new place: it points the start-at-sign-in value at itself
when the old place is gone. With another copy still unpacked elsewhere it
only says so (ushellnt msg autostart); "ushellnt msg autostart on" moves it.

Updates
-------
None built in: download the next zip and unpack it over this folder (your
settings are not in it), or into a new one.

Licences
--------
bin\LICENSE, bin\LICENSING.md and bin\LICENSES\ (µShellNT is MPL-2.0; Qt
and the other parts keep their own licences, listed there).
bin\THIRD-PARTY-NOTICES.txt lists every part in this folder that is not
µShellNT's own - Qt, the Visual C++ runtime, the fonts - with
its licence; it is written from the files when the zip is packed.
