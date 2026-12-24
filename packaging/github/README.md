<!-- SPDX-License-Identifier: MPL-2.0 -->
# The GitHub edition's files

What goes into the GitHub Releases zip besides the build
(`tools\package-github.cmd`, docs/releasing.md):

| File | In the zip | What it is |
|---|---|---|
| `README-first.txt` | top folder | for the user: start, SmartScreen and the checksum, settings, moving, removing |
| `Restore-taskbar.cmd` | top folder | Windows' taskbar back: `ushellnt restore-taskbar`, or Windows' own tools when the program cannot run |
| `Uninstall.cmd` | top folder | `msg cleanup now` and `msg quit` while the shell runs, then stops what runs from the folder, the taskbar back, the Run value removed (only this copy's or a dead one), settings deleted only if asked |
| `RELEASE-NOTES-1.0.md` | no | the GitHub Release's notes for 1.0: editions compared, requirements, limits |

Also written into the stage by the packaging: `bin\THIRD-PARTY-NOTICES.txt`
(`tools\third-party-notices.ps1`) and `bin\edition` ("github").

## Unsigned, on purpose

The zip is never signed and has no updater (docs/store-compliance.md): the
Store edition is the signed one. SmartScreen warns at a new release's first
start because an unsigned download has no reputation yet; the user chooses
"More info", "Run anyway". What stands in for a signature is the SHA-256:
published beside the zip and in the release notes, and stable, because
`tools\zip-deterministic.ps1` packs the same stage into the same bytes.

## Rules for the scripts

- They must work when `bin\` is broken or gone, with what every Windows 10
  and 11 has: cmd, `reg`, `taskkill`, Windows PowerShell 5.1.
- Paths reach PowerShell through environment variables, never inside its
  command text: a user name with an apostrophe would end a quoted string.
- Nothing is deleted without asking, and another unpacked copy's Run value
  is never touched.
