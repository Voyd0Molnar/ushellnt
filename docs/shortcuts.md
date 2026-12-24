# Keyboard shortcuts

Every key µShellNT takes or answers. The table they come from is
`core/host/shortcuts.cpp`; `tools/check-sources.py` reports an error for
a shortcut there with no row here. `ushellnt msg keys` (and the welcome's
Keys page, Ctrl+Alt+Shift+H) lists them as they are now, with the user's
own keys and the scratchpads' (the page in the shell's language, the
terminal in English); `ushellnt msg shortcuts
tsv` gives the table itself.

## Changing them

The system-wide ones marked "yes" are changed in **Keyboard shortcuts**
(right-click a bar, *Keyboard shortcuts…*, or `ushellnt msg shortcuts
edit`): choose *Change* and press the new keys - Esc leaves it as it was,
Backspace takes the key away; *Default* and *None* do what they say. The
new key works at once, without a restart, and is one undo step. From a
command line: `ushellnt msg shortcut <id> <keys>|default|none`, and
`ushellnt msg shortcut check <id> <keys>` to ask first.

They are kept in the layout:

```json
"shortcuts": { "palette": "Ctrl+Alt+Shift+P", "keySheet": "" }
```

`""` is no key. The older top-level `"paletteKey"` and
`"controlCenterKey"` are still read when `"shortcuts"` does not name the
id; a change made in the panel replaces them. An administrator's policy
may fix `"shortcuts"`; the panel then says so.

A system-wide key must be:

- **one key with Ctrl+Alt** (Shift may be added), or F13 … F24. A key with
  Ctrl alone or Alt alone belongs to the apps (Ctrl+C, Alt+F), and only a
  letter, a digit, Space or F1 … F24 can be registered. The one exception
  is the search's own default, Alt+Space (below);
- **not one of Windows' own**: Alt+Tab, Ctrl+Esc, Ctrl+Shift+Esc,
  Ctrl+Alt+Del, Ctrl+Space (the input method), anything with the Windows
  key, and the Magnifier's Ctrl+Alt+Space, Ctrl+Alt+arrows and
  Ctrl+Alt+D, F, I, L, M, R - kept while the Magnifier runs, which is when
  someone who needs it would lose them;
- **not a key AltGr types with**: Windows sends AltGr as Ctrl+Alt, so
  Ctrl+Alt+Q is the German "@", Ctrl+Alt+E the "€" of most European
  keyboards, Ctrl+Alt+A the Polish "ą", Ctrl+Alt+7 … 0 the German and
  Danish brackets. The keyboards checked are those of the shell's
  languages: Polish (programmers'), German, Danish, British and Russian;
- **not another of the shell's keys**, a scratchpad's included.

That is why the defaults are Ctrl+Alt+Shift+(a key) (until 0.8 the
search was Ctrl+Alt+Space, the Magnifier's, and the Control Center
Ctrl+Alt+Q, the German "@").

**Alt+Space opens the search**, as in other launchers. It is Windows' key
for the menu of the window in front (move, size, close), which a right
click on the window's title bar opens too. When another program has
Alt+Space already, the search listens for Ctrl+Alt+Shift+Space instead, and
the notice about taken keys says so (`Shortcuts::spare`); keys you chose
yourself are never swapped for others. In the Keyboard shortcuts panel
Alt+Space itself cannot be pressed - Windows opens the panel's own menu -
so "Default" brings it back.

A key another program registered first is not the shell's: it is said
once, in one notice listing every such key, with the way to choose others.
While the panel waits for a key the shell lets its own system-wide keys go
(`ushellnt msg shortcuts pause|resume`, back by themselves after 30 s), so
pressing the search's key there reaches the panel.

Elsewhere than Windows nothing is registered: the desktop's own shortcut
settings run `ushellnt msg palette`, `ushellnt msg control`,
`ushellnt msg welcome keys`, `ushellnt msg microphone toggle` and
`ushellnt msg bug show`.

### The microphone and a problem report

**Ctrl+Alt+Shift+M** mutes the default recording device for every app at
once - the same switch as the next-meeting widget's microphone button
(audio/1.2: Core Audio on Windows) - and presses again to unmute. The
on-screen display says "Microphone muted" or "Microphone on", and Narrator
says it with it (an announcement: the card never takes the focus). With
the layout's `"osd": "off"` nothing shows; the widget's button still turns
red. A first press while the audio provider is still starting waits for it
(up to 10 s) and counts once. From a command line: `ushellnt msg
microphone toggle|mute|unmute`; `ushellnt msg microphone` alone answers
`muted` or `on`. In kiosk mode only the question is answered.

**Ctrl+Alt+Shift+B** saves a problem report - what the bar menu's *Report
a problem…* saves (docs/getting-started.md) - and opens its folder; in
kiosk mode the folder is saved but not opened. Nothing is sent anywhere.

### Safe mode

**Ctrl+Alt+Shift+F11** starts the shell again in safe mode (official
plugins only, the default layout, the plain look). The guard holds this key,
not the shell, so it works when the shell's own keys or layout are broken;
it cannot be changed in the Keys panel and is not in a preset. The same as
`ushellnt msg safe-mode` (docs/support.md). Not in kiosk mode.

### In a preset

The keys are a preset part like the bars and the look. *Save as preset*
in the presets panel takes your changed keys along (*My keys too*, ticked
by default when you changed any); `ushellnt msg preset save <name>
--parts bars,look,shortcuts` does the same, and `ushellnt msg preset <id>
shortcuts` tries only a preset's keys. Trying them is on trial like any
preset: without *Keep* your own keys come back. A key from a preset that
the shell would refuse here (one of Windows' own, an AltGr character on
this keyboard set, a key a scratchpad already has) is left out
and named in the answer; a key another program holds is said in the same
notice as above. While an administrator's policy sets `"shortcuts"`, a
preset's keys are left out and the answer says so.

## Never taken

Win+L (lock), Win+R (the Run box: `ushellnt restore-taskbar` is typed
there when nothing else is left) and Win+X (the menu with Task Manager and
sign-out) stay Windows', whatever a widget asks for (Win+R only while
Explorer runs: see "Without Explorer"); Ctrl+Alt+Del and
Ctrl+Shift+Esc cannot be taken at all. See docs/system-changes.md, "The
way back".

## Without Explorer

Many Win+ keys are Explorer's, not Windows': while it does not run
([system-changes.md](system-changes.md), "Without Explorer") nobody answers
them. The shell does then, and gives them back as soon as Explorer is there;
never in kiosk mode, and a key another program has taken stays that
program's:

- the Windows key alone, Win+S, Win+Q and Win+R: the search;
- Win+E: the home folder;
- Win+D and Win+M: every window down, and back again;
- Win+Left, Right: the window in front on that half of the screen; Win+Up:
  maximised; Win+Down: restored, then minimised;
- Win+Shift+S: the Snipping Tool.

They cannot be changed. Win+Tab, Win+V and Win+X do nothing then.

## System-wide

| id | keys | owner | can be changed | what |
|---|---|---|---|---|
| `palette` | Alt+Space | shell | yes; older layout key paletteKey | search: apps, windows, files, settings and commands; Ctrl+Alt+Shift+Space while another program has Alt+Space |
| `controlCenter` | Ctrl+Alt+Shift+Q | shell | yes; older layout key controlCenterKey | the Control Center |
| `keySheet` | Ctrl+Alt+Shift+H | shell | yes | these keys (the welcome's Keys page) |
| `microphoneMute` | Ctrl+Alt+Shift+M | shell | yes | mute or unmute the microphone for every app (the on-screen display says which) |
| `bugReport` | Ctrl+Alt+Shift+B | shell | yes | save a problem report (logs, versions, settings) and open its folder |
| `kioskExit` | Ctrl+Alt+Shift+K | kiosk | no | leave kiosk mode (asks for the administrator's code; only in kiosk mode) |

## In a bar

| id | keys | owner | can be changed | what |
|---|---|---|---|---|
| `appByNumber` | Win+1 … Win+0 | ushellnt.widget.apps | no; taken from Windows only while the shell replaces the taskbar | the 1st … 10th app on the bar: its window to the front, or the app started |
| `newWindowByNumber` | Win+Shift+1 … Win+Shift+0 | ushellnt.widget.apps | no; taken from Windows only while the shell replaces the taskbar | a new window of the 1st … 10th app on the bar |
| `barApps` | Win+T | shell | no; taken from Windows only while the shell replaces the taskbar | the keyboard into the bar's apps |
| `barTray` | Win+B | shell | no; taken from Windows only while the shell replaces the taskbar | the keyboard into the bar's tray |
| `barNext` | Tab / Shift+Tab | shell | no | the next / previous widget on the bar |
| `barMove` | Left / Right / Up / Down | shell | no | between the apps or the tray's icons |
| `barOpen` | Enter / Space | shell | no | what a click does: the app, the widget's card |
| `barMenu` | Shift+F10 / Menu | shell | no | the menu a right click opens |
| `barLeave` | Esc | shell | no | the keyboard back to the window that had it |
| `gridMove` | Ctrl+Win+Left / Right / Up / Down | ushellnt.widget.workspaces | no; taken from Windows only when the grid's keys are turned on | the desktop beside, above or below in the workspace grid (experimental, when its keys are turned on) |

## In the shell's panels

| id | keys | owner | can be changed | what |
|---|---|---|---|---|
| `panelClose` | Esc | shell | no | close the panel |
| `panelNext` | Tab / Shift+Tab | shell | no | the next / previous control |
| `panelPage` | PgUp / PgDown | shell | no | a page up / down in a long panel |
| `panelEnds` | Ctrl+Home / Ctrl+End | shell | no | to the top / bottom of a long panel |
| `tasksFilter` | Ctrl+F | ushellnt.panel.tasks | no | the filter field |
| `tasksGroup` | Ctrl+G | ushellnt.panel.tasks | no | group the processes by app, or not |
| `tasksEnd` | Del | ushellnt.panel.tasks | no | end the chosen process |
| `tasksKill` | Shift+Del | ushellnt.panel.tasks | no | end the chosen process at once |
| `paletteMove` | Up / Down | ushellnt.panel.palette | no | the result before / after |
| `paletteRun` | Enter | ushellnt.panel.palette | no | run the chosen result |

## In cards and menus

| id | keys | owner | can be changed | what |
|---|---|---|---|---|
| `popoverClose` | Esc | shell | no | close the card or menu; the keyboard back where it was |
| `popoverNext` | Tab / Shift+Tab | shell | no | the next / previous control |
| `popoverChoose` | Enter / Space | shell | no | press the control or choose the item |
| `overviewMove` | Left / Right / Up / Down, Enter | ushellnt.widget.workspaces | no | move in the desktops' overview and show the chosen one |
