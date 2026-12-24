# The files µShellNT keeps

Everything the shell keeps between runs lives in two per-user folders:

- **settings** (`ShellState::configDir()`, Qt's AppConfigLocation): the
  layout, presets, colours, icons;
- **state** (`ShellState::dir()`, `%LOCALAPPDATA%\uShellNT`): records,
  history, caches, the guard's log.

In the Store package Windows redirects both into the package's own folders
(removed with it); the program's folder is read-only there, and a
`portable` file next to the program is ignored (`ShellState::usePortable`).
Nothing is written next to the program in any edition except the GitHub
zip with a `portable` file, which keeps both folders in `<program>\data`.

## How a file is written and read (`core/common/statefile.h`)

| Risk | What happens |
|---|---|
| Power cut or crash during a write | The write is whole or not at all (QSaveFile, no direct-write fallback): the old file stays. |
| A file broken anyway (cut short, emptied, a sync tool, by hand) | Kept as `<file>.broken`. Where losing it would cost the user work there is a last good copy, `<file>.bak`, which is read and written back. |
| A file too big to be ours | Not read whole (16 MiB unless the store says less). |
| A file written by a newer version (going back a version, a Store rollback) | Its `"format"` is higher than this version knows: a copy is kept as `<file>.newer` before this version writes; its unknown keys stay. |
| An older file | No `"format"` means format 1, which every 0.x file is. A store that changes its shape raises its format and adds a migration step. |
| Several processes changing one file | Read, change and write under `StateFile::Lock` (`<file>.lock`). |
| Anything restored or reset | Said once in one notice, "Settings restored" (`Host::postStateNotes`). |

## The stores

| File | Folder | Written | Broken file | Newer / older | Size | Writers |
|---|---|---|---|---|---|---|
| `layout.json` | settings | atomic + `.bak` (LayoutEditor) | last good copy, `.broken`, notice | format 1; newer kept as `.newer`, unknown keys kept; `Layout::migrate` | outside changes read up to 8 MiB | the shell (and `msg`, through it); outside edits watched |
| `presets/*.json` | settings | atomic (StateFile) | that preset is left out | read leniently | 1 MiB per preset, 500 listed | the shell |
| notification rules (`notifications.json`) | settings | atomic + `.bak` (StateFile) | last good copy, notice | unknown keys kept | 16 MiB | the shell |
| notification history | state | atomic | starts empty | read leniently | capped items, 16 MiB | the shell |
| `stopped-plugins.json` | state | atomic | starts empty (records only) | unknown plugins ignored | 256 KiB | the shell |
| mode records | state | atomic (StateFile) | nothing to put back | read leniently | small | the shell |
| `kiosk-policies.json` (GitHub edition) | state | atomic | values put back as "not set" | n/a | small | the shell |
| `secrets.json` (off Windows; tests) | state | atomic, owner only, under a lock | **never written over**: writes refused until it reads again | n/a | 16 MiB | the shell and its providers |
| Windows secrets | Credential Manager | one entry per secret | n/a | n/a | n/a | the shell and its providers |
| plugin settings (`*.ini`) | state | QSettings (atomic, locked) | Qt reads what it can | keys kept | n/a | the shell and providers |
| hidden-windows record | state | atomic (StateFile) | nothing to show again | n/a | small | the windows provider |
| taskbar state, fonts | state / settings | atomic | defaults | n/a | small | the shell; the guard reads |
| `version.json`, `update.json` (Store edition) | state | atomic (StateFile) | treated as a first start: nothing said | read leniently | small | the shell (core/host/packageupdate.h) |
| `guard.log` | state | appended, rotated at 2 MiB | n/a | n/a | 2 MiB | the guard |

Still on plain writes (not records anyone relies on): test fakes and dry-run
files, the provider logs, `activity.txt` (deliberately: one write per widget
before the first frame, read only after the host ended).
