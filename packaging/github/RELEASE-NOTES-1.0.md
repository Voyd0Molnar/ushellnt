<!-- SPDX-License-Identifier: MPL-2.0 -->
<!-- The GitHub Release's notes for v1.0 (docs/releasing.md, step 3). For a
     later release: copy, replace "What's new", keep the rest current. -->

# µShellNT 1.0

µShellNT is a shell for Windows: bars, a dock, a menu bar, a Control Center,
a search and widgets, drawn by Qt Quick, that sit beside Windows'
own taskbar or replace it, and give it back whenever they quit or fail. It
is open source (MPL-2.0) and extended by plugins.

This release is the **GitHub edition**: a zip you unpack and run, nothing
installed. The same program is in the **Microsoft Store**, signed and
updated by the Store.

## What's new

The first stable release. <!-- the highlights, in a few lines -->

## Download and check

| File | What it is |
|---|---|
| `uShellNT-1.0.0-github-x64.zip` | the program, for 64-bit Intel and AMD PCs |
| `uShellNT-1.0.0-github-x64.zip.sha256` | its SHA-256 checksum |

SHA-256 of the x64 zip: `<paste the hash from the .sha256 file>`

The zip is **not signed** (signing is left to the Store edition), so Windows
SmartScreen warns at its first start: "More info", then "Run anyway".
Check the download first - the hash shown must equal the one above:

    Get-FileHash .\uShellNT-1.0.0-github-x64.zip -Algorithm SHA256

or `certutil -hashfile uShellNT-1.0.0-github-x64.zip SHA256` in a command
prompt. The zip is packed the same way every time, so the hash is stable.

## Start, move, remove

- **Start**: unpack anywhere, run `bin\ushellnt-guard.exe`. A welcome
  window explains the rest (Ctrl+Alt+Shift+H opens it again).
- **Portable**: an empty file named `portable` in `bin` keeps all settings
  in `bin\data` instead of `%LOCALAPPDATA%\uShellNT`.
- **Taskbar gone?** `Restore-taskbar.cmd` in the folder, or Win+R
  `ushellnt restore-taskbar`. It works even when the program cannot run.
- **Remove**: `Uninstall.cmd` undoes what µShellNT set up in Windows, gives
  the taskbar back and asks before deleting your settings; then delete the
  folder.
- **Updates**: none built in. Unpack the next zip over this folder (your
  settings are not in it) or into a new one.

## Requirements

- Windows 11, or Windows 10 version 22H2, on a 64-bit (x64) PC. Windows 10
  from version 1809 starts it, but only 22H2 is still updated by Microsoft
  and tested.
- Nothing else: the Visual C++ runtime and Qt come inside the zip.
- Blur behind menus and cards needs Windows 11 22H2 or later with
  transparency effects on; elsewhere they are drawn glass.
- An ARM64 zip follows once it has been tested on Windows on ARM.

## Store edition and GitHub edition

Both are built from the same sources (docs/store-compliance.md).

| | Microsoft Store | GitHub zip |
|---|---|---|
| Install | from the Store, removed like any app | unpack a folder; Uninstall.cmd, then delete it |
| Signed | yes, by the Store | no (SmartScreen warns once) |
| Updates | by the Store, when the session is idle or locked if you allow it | download the next zip |
| Start at sign-in | the package's startup task (Settings - Apps - Startup) | an HKCU Run value, which follows a moved folder |
| Notifications of other apps in the centre | yes, after Windows asks you | no: Windows gives them only to packaged apps |
| Progress, badges and thumbnail buttons with Explorer's taskbar showing | no (while µShellNT replaces the taskbar: yes) | yes |
| Bundled fonts installed for other programs | while the app is installed | yes, if you ask (fonts panel) |
| Kiosk mode writing Task Manager / Run / Control Panel policies | no (IT sets them) | yes, if you ask |
| Portable mode | no | yes |
| Settings folder | the package's own | `%LOCALAPPDATA%\uShellNT`, or `bin\data` |

Everything else is the same: bars, dock, widgets, plugins, themes, presets,
the Control Center, modes, shortcuts, policies for administrators,
languages (English, Polish, German, Danish, Russian).

## Known limits

- A window running as administrator cannot be moved, hidden or given
  thumbnail buttons by a shell that is not; run µShellNT as the same user
  without elevation, as intended.
- Windows' Start menu, Action Center and Widgets stay Windows' own.
- Focus Assist / Do not disturb can be read and linked to, not set: Windows
  gives no public way.
- Text in German, Danish and Russian is complete but has not yet been read
  by native speakers; corrections are welcome.
- On a Windows that blocks unsigned programs (Smart App Control, S mode,
  WDAC policies) the zip does not start: use the Store edition.

## Licences

µShellNT is MPL-2.0. Qt (LGPL-3.0), the Visual C++ runtime and the fonts
(SIL OFL 1.1) keep their licences:
`bin\THIRD-PARTY-NOTICES.txt` in the zip lists each one.
