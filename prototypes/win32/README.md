# Win32 prototypes (roadmap stage 0.0)

Throw-away programs, each answering questions the architecture depends on.
Plain Win32 and C++, no Qt, so they build fast and can be copied into a
Windows VM as single `.exe` files. Every program writes its log to the console
and to `<name>.log` next to the `.exe` — bring the logs back for the
findings.

> **Status:** all six programs compile with MSVC 2022 (Build Tools 17.14,
> `/W4`, no warnings) and were **run on Windows 11** on 2026-11-27 — see
> [Findings](#findings). Windows 10 and multi-monitor runs are still to do.

## Build

On Windows (Visual Studio 2022 or Build Tools, with "Desktop development with
C++"):

```
build-msvc.cmd
```

On Linux with MinGW-w64 (`sudo pacman -S mingw-w64-gcc`):

```
./build-cross.sh
```

## What to run and what to look for

Test on **Windows 11 and Windows 10** if possible, with **two monitors at
different scales** (a VM can add a second display) for the monitor questions.

### 1. `appbar-probe` + `guard` — a bar on every monitor

| Run | Check |
|---|---|
| `appbar-probe` | A dark bar on the top edge of **every** monitor; maximised windows stop below it on each. The log's work areas shrink by the bar's height. |
| change a monitor's scale in Settings | `WM_DPICHANGED`, the bar keeps 40 px × scale and its place. |
| add/remove a display, change resolution | `WM_DISPLAYCHANGE`, bars rebuilt on the right monitors. |
| play a video fullscreen / a game | `ABN_FULLSCREENAPP`: only the bar on that monitor hides, and comes back. |
| restart Explorer (Task Manager → Windows Explorer → Restart) | `TaskbarCreated`, bars registered again. |
| sleep and wake | resume logged; bars still in place 2 s later. |
| `appbar-probe --hide-taskbar` | Taskbar gone on all monitors. **Does its work area come back to apps?** (log: work areas) Does it reappear on its own (Win key, Start, notifications)? |
| `appbar-probe --hide-taskbar --autohide` | Same, with the taskbar switched to auto-hide: does the work area come back now? Is auto-hide restored after Ctrl+C? |
| `guard -- appbar-probe.exe --hide-taskbar --autohide --crash-after 5` | Crash after 5 s → guard shows the taskbar, restores auto-hide, restarts; after 3 quick crashes it stops ("safe mode"). **Does Explorer release a dead bar's space by itself?** (guard log: work areas right after and 1 s after the crash) |

If the taskbar ever stays hidden: `appbar-probe --restore`.

### 2. `tray-host` and `tray-uia` — the tray

| Run | Check |
|---|---|
| `tray-host` | The window lists the tray icons with pictures and tooltips. **Are all icons there** — compare with Explorer's tray and overflow, including apps started as administrator? Explorer's own tray must still work normally (AppBar too: run `appbar-probe` at the same time). |
| left / right click on a row | The app reacts like a click on its tray icon; **the right-click menu opens and can be used**, its position is sensible. |
| an app that blinks (a chat app with a new message) | "BLINKING" in the list and log. |
| `tray-uia` (open the tray overflow first) | Which tray buttons UI Automation sees and with which names; `tray-uia --invoke "<name>"` clicks one. |

Decision: if `tray-host` gets every icon with working menus on Windows 10 and
11, µShellNT hosts the tray this way (`tray/1` provider); UI Automation is the
fallback (no icon images, no right click).

### 3. `foreground-probe` — activating windows from another process

Open a few apps, minimise one, then run it and click rows.

| Click | Expected |
|---|---|
| left (agent, no permission) | probably fails: the taskbar button flashes instead |
| right (`AllowSetForegroundWindow` first) | **should bring the window to the front** — this is what µShellNT relies on |
| middle (host itself) | baseline |
| the automatic try 3 s after start | fails without a click — confirms the rule |

Also run `foreground-probe --normal-host` to see whether the non-activating
bar window changes anything.

### 5. `hotkey-probe` — Win+1 … Win+0

Run it with a few windows open and press Win+1 … Win+0 (and with
`--trace`, to see every key the hook gets). Expected: `RegisterHotKey` fails
(Explorer holds the keys); the hook takes them, Explorer's taskbar does not
react, the Start menu stays closed, and the bottom-most window comes to the
front.

### 4. `icon-probe` — crisp icons

Run it with a few apps open, at 100 % and at 150 % or 175 % scale. Open
`icon-probe-out\index.html` (on Linux too). Expected: `shell` and `extract`
are sharp at every size; `window` and `fileinfo` are blurry above their native
size. Check Store apps (Settings, Calculator) — only `shell` should get them.

## Findings

First run 2026-11-27/28 in a Windows 11 VM (WinBoat, build 26200, one
1280×800 screen at 100 % and 125 % — the most this resolution allows). The
user account runs everything elevated, so the "elevated app" questions are
still open. Not tested yet: Windows 10, two monitors and mixed DPI,
sleep/wake, a blinking app.

### AppBar and guard

- ✅ A 40 px bar on the top edge; the work area shrinks to it and maximised
  windows stop below it.
- ✅ Restarting Explorer: `TaskbarCreated` arrives, the bar registers again.
- ✅ A fullscreen window (F11 in Windows Terminal) sends `ABN_FULLSCREENAPP`
  opened/closed; the bar hides and comes back.
- ❌ **Hiding the taskbar alone does not give its space back**: the work
  area still ends at 752 of 800. The taskbar stays hidden through Start and
  Esc.
- ✅ **With auto-hide switched on** (`--autohide`) the work area reaches the
  bottom edge; auto-hide is restored on quit. → µShellNT's taskbar mode must
  switch the taskbar to auto-hide and restore it (the guard too).
- ⚠️ Each `ABM_SETPOS` causes another `ABN_POSCHANGED`: about 10 round trips
  within 40 ms before it settles. → Only set the position again when the
  rectangle really changed.
- ✅ **Explorer frees a dead bar's space by itself**, at once (the work area
  is back to the full screen right after the crash). The guard shows the
  taskbar, restores auto-hide, restarts the bar and stops after 3 quick
  crashes ("safe mode").
- ✅ Scale 100 % → 125 %: `WM_DPICHANGED`, the bar grows from 40 to 50 px and
  keeps its place; `WM_DISPLAYCHANGE` rebuilds it.
- ❌→✅ `taskkill` without `/f` sends `WM_CLOSE`: the bar window was destroyed
  without `ABM_REMOVE` while the process kept running. Its space stayed
  reserved until the next AppBar message, and the leftover process later
  built a second bar after a display change. Fixed: `WM_CLOSE` quits the
  normal way, removing the bars. → µShellNT: every surface removes its
  AppBar on `WM_CLOSE`/`WM_ENDSESSION`, never only on `WM_DESTROY`.

### Tray

- ✅ **`tray-host` works next to Explorer**: icons with pictures, tooltips and
  versions; AppBar messages are passed on (the bar kept working). A left
  click opened Explorer's "Safely Remove Hardware" menu at the pointer; a
  right click opened OneDrive's flyout and menu.
- ❌→✅ After `TaskbarCreated` some apps (Windows Security, and Explorer's
  volume icon) send **`NIM_MODIFY` for an icon the host has never seen**.
  Fixed: such a `NIM_MODIFY` with an icon now counts as `NIM_ADD` — then all
  4 icons appeared.
- Explorer's own icons are white, made for a dark taskbar; one was
  invisible on the probe's white window. → The tray widget needs a dark
  backing or must tint icons.
- Network, volume and clock on Windows 11 are part of the taskbar, not
  tray icons — µShellNT needs its own widgets for them (planned anyway).
- Tooltips can contain line breaks ("OneDrive - Personal⏎Not signed in").
- `tray-uia` sees taskbar buttons and the tray, and the Windows 11 overflow
  while it is open — names and positions only, as expected. It sometimes
  hung on exit after `Invoke()` in an STA; fixed by using the MTA (3 of 3
  runs exit).

**Decision:** host the tray the `tray-host` way (`tray/1` provider); keep UI
Automation only as a fallback.

- (2026-12-03, the real provider `ushellnt.win.tray`) Windows Security's
  NIM_MODIFY after TaskbarCreated carries no callback message: recorded as
  an add, its icon showed but no click reached it. Answering that
  NIM_MODIFY with FALSE (and not passing it to Explorer) makes the app send
  a full NIM_ADD; then its menu opens like from Explorer's tray.

### Foreground rights

- ✅ Confirmed: without permission the agent's `SetForegroundWindow` fails
  and the window's taskbar button flashes instead.
- ✅ With `AllowSetForegroundWindow(agent)` from the host first, the window
  comes to the front. The permission is good for one activation — the next
  unpermitted click failed again.
- Careful when testing: an agent **started by** the foreground process may
  activate once without permission (the first click worked for that reason).
  The real provider starts at login, so it never has that right.
- Not tested: the middle click (noVNC cannot send it), `--normal-host`.

### Icons

- ✅ `shell` (`IShellItemImageFactory`) and `extract` are sharp at every size
  up to 256 px; `window` and `fileinfo` are blurry above their native size.
- ✅ Store apps (Calculator): the window belongs to `ApplicationFrameHost.exe`;
  only `shell` with `shell:AppsFolder\<AUMID>` gives the right icon,
  `fileinfo` gives a generic one. → Resolve windows to an AUMID first.
- At 125 % the probe asks for 20/30/40/60 px and `shell` and `extract`
  deliver those sizes. (Sharpness is hard to judge in the VM: Edge scales
  the page by 125 % too.) 150 %/175 % need a larger screen.

### Win+1 … Win+0 (2026-12-02)

- ❌ `RegisterHotKey(MOD_WIN, '0'…'9')` fails with 1409 (already registered):
  Explorer holds them while its taskbar runs.
- ✅ A `WH_KEYBOARD_LL` hook sees Win and the digit and can swallow the digit:
  Explorer's taskbar does not react. Sending an unassigned key (0xE8) at that
  moment keeps the Start menu from opening on the Win key's release.
- ✅ The hooking process may bring another app's window to the front right
  after (Notepad or Terminal in the foreground, a different window brought
  up: `SetForegroundWindow` succeeded every time). → The host takes the keys
  and passes the right on to the provider like after a click.
- ⚠️ In the very first run Win+1 reached Explorer although the hook was
  installed; it never happened again in any later run. Not explained.
- Not checked: a non-elevated hooking process with an elevated app in front
  (the VM runs everything elevated).

### Build

- Building from the Samba share: file times there were 8 hours off, so ninja
  skipped changed sources. `build-msvc.cmd` now always rebuilds
  (`--clean-first`) and stops when a running prototype blocks the copy.
