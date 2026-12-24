# Getting started with µShellNT

µShellNT puts a dock, a menu bar, a tray and widgets on your desktop.
This page covers installing it, the first start, replacing Windows'
taskbar, and what to do when something goes wrong.

## Installing

- **Microsoft Store** (the main edition): search for µShellNT in the Store,
  or in a terminal run
  `winget install --id <product id> --source msstore`.
  - x64: Windows 10 version 1809 or later, or Windows 11.
  - ARM64: Windows 11.
- **GitHub edition**: a zip on the project's Releases page. It is not
  signed, so SmartScreen warns at the first start, and it adds a few
  features the Store does not allow (`docs/store-compliance.md` lists
  them). Its `README-first.txt` explains how to start it, where its
  settings go and how to remove it.

Neither edition needs administrator rights.

## The first start

Start µShellNT from the Start menu.

- **Bars:** a bar appears on your main screen. Windows' taskbar stays
  where it is: µShellNT never hides it unless you ask it to.
- **Welcome window:** it opens once. It is an ordinary window: close it
  (Esc) and the bars work as they are. It has five pages:
  - **Look**: try a preset (a whole desktop in one click). It is on trial
    for 15 seconds and goes back by itself unless you choose Keep.
  - **Start**:
    - whether to replace Windows' taskbar (below);
    - whether to show the bars on your other screens;
    - whether to start at sign-in;
    - whether to show Windows' notifications in µShellNT's notification
      centre.
  - **Missing**: what a plugin needs that this computer lacks.
  - **Keys**: the keyboard shortcuts.
  - **About**: the version and the licences.
- **Opening it again:** right-click an empty part of a bar and choose
  "Welcome and keys…", press Ctrl+Alt+Shift+H (the default key), or run
  `ushellnt msg welcome`.

### Replacing Windows' taskbar

On the welcome's Start page, under "Windows' taskbar", choose **Hide
Windows' taskbar**. It is on trial: unless you choose Keep, the taskbar
comes back by itself after 15 seconds. **Show Windows' taskbar again**
brings it back at once.

While µShellNT replaces the taskbar, Windows' taskbar is hidden and set
to hide automatically. µShellNT puts both back when it quits, and its
guard puts them back if it crashes.

### Searching

**Alt+Space** opens the search; so does the lens on the bar. Type a few
letters of an app, an open window, a file, a page of Windows' Settings or
a command, and press Enter. The first line is the best answer; the rest
comes in groups under it.

- Start with `?` for files only, `=` for a sum, `>` for commands only.
- Tab goes to what else can be done: show in folder, copy the path, run as
  administrator, close the window. The right arrow shows a file's preview.
- With nothing typed it shows what you opened last; "Clear" forgets it.
- "Search the web" is the last line. It opens your own browser, and only
  when you choose it.

Settings, "Start & search": the keys, what it finds, and whether the Start
button opens it. If another program already has Alt+Space, a notice says
so and the search opens with Ctrl+Alt+Shift+Space.

### Other screens

With more than one screen connected, µShellNT asks once whether its bars
should be on the other screens too:
- on the welcome's Start page ("Other screens");
- or, if you closed the welcome without answering, in one notice.

**Yes** is on trial like a preset. **No** is final: you are not asked
again, even when you plug in a monitor later. To change it afterwards,
right-click a bar and use "Show this bar on".

### Starting at sign-in

Turn it on from the welcome's Start page or with
`ushellnt msg autostart on`.

The Store edition uses Windows' own startup setting for apps. If you
turned µShellNT off in Settings > Apps > Startup, only that page can turn
it back on; the welcome then shows a button that opens it.

## The way back

There is always a way back to Windows' own taskbar:

- **Win+R, then `ushellnt restore-taskbar`**: this works whether µShellNT
  is running, frozen or not running at all. With the GitHub edition you
  can also double-click `Restore-taskbar.cmd` in its folder.
- **Quit µShellNT**: open the Control Center (Ctrl+Alt+Shift+Q by default) and
  choose "Quit µShellNT", or run `ushellnt msg quit`. The taskbar comes
  back when it quits.
- **Safe mode on request**: Ctrl+Alt+Shift+F11 or
  `ushellnt msg safe-mode` starts it again with
  official plugins only, the default layout and the plain look
  (docs/support.md).
- **If µShellNT crashes**: its guard brings the taskbar back and starts it
  again.
  - After repeated quick crashes it starts in safe mode: official plugins
    only, the default dock, and a banner naming the plugin that was
    loading.
  - If even safe mode keeps crashing, the guard gives up. It gives back
    everything µShellNT changed and shows a message saying how to start
    it again.
- **No bar on screen** (all bars removed, or their plugins stopped): after
  3 seconds Windows' taskbar comes back by itself until a bar returns.
- **Always available:** Ctrl+Alt+Del and Ctrl+Shift+Esc (Task Manager).
  Win+L, Win+R and Win+X always stay Windows'.

## Troubleshooting

### A widget shows "This widget stopped"

µShellNT stops a widget when it:
- freezes the shell;
- floods it with errors;
- fails while starting.

The tile shows why. Choose **Try again** on the tile to load it again.
- **Third-party plugins:** a stopped one stays stopped after a restart,
  until you choose Try again or the plugin is updated.
- **Built-in widgets:** stopped only until µShellNT restarts.

### Safe mode

Safe mode means the last starts crashed. To leave it, restart µShellNT:
Control Center > "Restart µShellNT", or `ushellnt msg restart`. If the
same plugin brings it down again, safe mode comes back. In that case
remove the plugin with `ushellnt remove <id>`; it is kept aside, so you
can put it back later.

### Reporting a problem

Choose **Report a problem…** in a bar's right-click menu, on an error
tile or in the command palette, or run `ushellnt msg bug`. It saves a
folder in `Documents\uShellNT reports\`, and nothing is sent anywhere.
You decide whether to share it.

The folder holds:
- the versions and screens;
- the plugin list;
- your layout, with secrets, addresses, monitor serial numbers and network
  names removed;
- the last log lines and crash records;
- screenshots of each bar and of your screens. Check the screen pictures
  before sharing: they show whatever was on screen.

Every text file is cleaned: your home folder reads `%USERPROFILE%`, your
user and computer names `<user>` and `<machine>`, and keys, tokens,
e-mail and IP addresses are removed.

The logs have no debug lines unless µShellNT was started with the
environment variable `USHELLNT_DEBUG=1`.

### Settings that were damaged

µShellNT saves its files whole or not at all, and keeps a backup of the
layout (`layout.json.bak`).

- **A damaged file** (for example after a power cut): it is kept as
  `.broken`, the backup is read instead, and a "Settings restored" notice
  says so.
- **A layout from a newer version of µShellNT:** a copy is kept as
  `layout.json.newer`.

### Resetting the layout

Every change to the layout can be undone: Undo in a bar's right-click
menu or in edit mode's toolbar, or `ushellnt msg undo`. To start from the
default layout:
1. Quit µShellNT.
2. Rename `layout.json` in the settings folder (below).
3. Start µShellNT again.

### Where µShellNT keeps things

| What | GitHub edition (and developer builds) | Store edition |
|---|---|---|
| State: history, records, `guard.log` | `%LOCALAPPDATA%\uShellNT` | `%LOCALAPPDATA%\Packages\<package>\LocalCache\Local\uShellNT` |
| Settings: `layout.json`, presets | `%LOCALAPPDATA%\uShellNT\uShellNT` | the same inside the package folder |
| A portable copy (a file named `portable` in `bin`) | `bin\data\state`, `bin\data\config` | not available |
| Keys and passwords of plugins | Windows Credential Manager, `uShellNT/<plugin>/<key>` | the same |
| Problem reports | `Documents\uShellNT reports` | the same |

Uninstalling the Store edition removes its package folder. Credential
Manager entries and problem reports stay until you delete them.
`docs/privacy.md` explains how to remove everything, and
`docs/system-changes.md` lists every change µShellNT makes in Windows.

### Battery and contrast themes

- **On battery or with energy saver on:** µShellNT checks things half as
  often, and while the screen is locked or off it pauses animations and
  most polling (`docs/power.md`).
- **Contrast themes:** with a Windows contrast theme on (Settings >
  Accessibility > Contrast themes), the bars use its colours, turn their
  glass solid and show a thick focus ring.
