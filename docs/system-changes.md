# What µShellNT changes in Windows, and how it is undone (December 2026)

µShellNT is meant to leave the user's Windows as it found it. This page
lists every change the shell makes outside its own windows and its own
folders, and says how each one is undone on every way the shell can end.
It is the reference for the Store's 10.2.8 condition "undone when the shell
quits" ([store-compliance.md](store-compliance.md), #4) and for anyone who
wants to know what an uninstall leaves behind.

The code that does the undoing:

- the host itself, when it quits or restarts;
- the guard (`core/guard/main.cpp`), which outlives the host: it gives the
  taskbar back after a crash, and gives back everything in
  `core/common/leftovers.h` when it ends with no shell (it gives up after
  repeated crashes, cannot start the host, or the host ends with a bad
  layout);
- the next start: the guard and the host both look for records an earlier
  run left and undo them (the taskbar, a mode's power plan, hidden
  windows, kiosk policies);
- `ushellnt msg cleanup` lists what would stay after the shell, and
  `ushellnt msg cleanup now` undoes it. It is for the GitHub edition's
  zip, before its folder is deleted. The Store package does not need it.

Records live in the state folder (`ShellState::dir()`): `%LOCALAPPDATA%\uShellNT`
for the GitHub edition, the package's own copy of that folder for the
Store package. Windows deletes the package's copy on uninstall.

## How the shell can end

| Way | What runs |
|---|---|
| Quit (menu, `msg quit`) | The host's `aboutToQuit` and destructors. The guard sees exit code 0, unregisters from Windows' restart after an update (`UnregisterApplicationRestart`: an update never brings back a shell the user closed) and ends. |
| Started again while running (the Start menu entry, the sign-in task and Windows' restart at once) | Nothing: the second guard finds the first one's mutex (`Local\uShellNT-guard-<session>`) and ends before it touches anything. A host started beside a running one exits with 73 and the guard leaves the running shell be (`core/common/singleinstance.h`). |
| Restart (`msg restart`) | As quit, and then the guard starts the host again at once (exit code 75). |
| Crash or freeze (watchdog, exit code 76) | Nothing in the host. The guard restores the taskbar and starts the host again after a second (in safe mode after repeated quick crashes). |
| `taskkill /f` of the host | As a crash: the guard sees an abnormal exit. |
| `taskkill /f` (or Task Manager's End task) of the guard alone | The host notices (it waits on its guard's process, `core/common/guardwatch.h`, new) and 1.5 s later starts a new guard in adopt mode, which starts no shell and watches the running one: a later crash of the host gives the taskbar back and starts it again as before. At most 3 new guards in 10 minutes; past that, or with no guard at all (the host started by hand), the host's own crash handler gives the taskbar back as it dies (best effort). |
| `taskkill /f` of the host and the guard | Nothing can run then. Undone at the next start (sign-in, or by hand), or at once by `ushellnt restore-taskbar` (below, "The way back"); the Windows key shows Explorer's taskbar meanwhile. |
| The guard gives up (safe mode crashes too), cannot start the host, or the host cannot use the layout (exit code 78) | Everything given back (`Leftovers::giveBack`), and a plain message box (English: the guard has no translations) says what happened and the way back - start µShellNT from the Start menu, or `ushellnt restore-taskbar` in Win+R. Never in tests (hermetic, offscreen, `USHELLNT_GUARD_QUIET`): `GuardPolicy::mayShowMessage`. |
| No bar left on screen while the host runs (every surface plugin gone or stopped, a layout edit, monitors in flux) | After 3 s (`Host::kNoBarsMs`) Explorer's taskbar is given back for as long as that lasts; the first bar back hides it again (`Host::checkBarsShown`). Not within 10 s (`Host::kTopologyGraceMs`) of the screens changing - a monitor added or removed, the main screen switched, sleep, a Remote Desktop (dis)connect, the displays changed - and not while there is no screen at all (a KVM switch): the screens are still coming back. Bars are laid out again once per burst of screen changes, 0.5 s after its last event (`Host::kScreenSettleMs`, at most 3 s after its first); a bar on a screen that left goes at once. A mirrored screen (the same rectangle as the main screen) gets no bars of its own from `"screens": "all"` or `"others"`. |
| Sign-out or shutdown (`WM_QUERYENDSESSION`, `WM_ENDSESSION`) | Windows ends the processes about 5 seconds after `WM_ENDSESSION`. Qt's `quit()` there does not return to the event loop, so neither `aboutToQuit` nor the destructors run. So the host does it in the messages themselves (new, `core/common/sessionend.h`): `WM_QUERYENDSESSION` writes the layout's held-back change and says yes at once (saves are synchronous, so none is ever in flight and the sign-out is never held up); `WM_ENDSESSION` gives back the taskbar, a mode's power plan and presentation settings and scratchpad-hidden windows (`Leftovers::giveBack`), clearing each record as it goes, on a thread waited for at most 0.8 s so that an Explorer busy ending itself cannot keep us. Each AppBar removes its registration in `WM_ENDSESSION` (`core/host/appbar.cpp`). The guard hears both messages on a hidden window of its own and checks `SM_SHUTTINGDOWN`: the host ending then is not a crash, it is not started again, and what is left is given back the same way. What there was no time for is undone at the next sign-in. |
| Store update or repair | Windows ends the guard and the host. The guard is registered with `RegisterApplicationRestart` (`RESTART_NO_CRASH | RESTART_NO_HANG | RESTART_NO_REBOOT`, with the user's own arguments, never `--safe-mode`) while it looks after a shell, so Windows should start it again after the update (to be checked in the VM), and it gives the taskbar back first. |
| MSIX uninstall | Windows ends both, then deletes the package with its private AppData, its virtualised HKCU and its startup task. No code of ours runs afterwards. |
| Safe mode (after crashes, `--safe-mode`) | A restart with official plugins only and the default dock, in the plain look (solid glass, no blur, no motion: `core/host/plainlook.h`). The taskbar is not hidden: a taskbar left hidden is given back. Restart (menu, `msg restart`) leaves it: the next start is a normal one (crashes go on being counted, so a plugin that still brings the shell down brings safe mode back). |
| Safe mode asked for (`msg safe-mode`, the guard's way-out key Ctrl+Alt+Shift+F11, `ushellnt-guard --safe-mode`, the GitHub zip's `Safe-mode.cmd`) | A running shell leaves as on a restart, with exit code 77; the guard starts it again in safe mode, no crash counted. With no shell running, the first start is in safe mode. Kiosk mode refuses it (its code is the way out). The key is the guard's own (`RegisterHotKey`), so neither the shell's keys nor its layout can take it away; never registered in tests. |

## The changes

Abbreviations in the table: **back** means undone, **next start** means
undone when the guard or the host starts again, **n/a** means the change
cannot outlive that way of ending.

| Change | Edition | Quit, restart | Crash, host killed | Host and guard killed | Sign-out, shutdown | Store update | Uninstall | How it is undone |
|---|---|---|---|---|---|---|---|---|
| Explorer's taskbar hidden (`ShowWindow SW_HIDE` on Explorer's own `Shell_TrayWnd` - never the tray provider's window of that class, `Taskbar::explorersWindow` - and `Shell_SecondaryTrayWnd`), only with "replace the taskbar" | both | back | back (guard; the guard started again by the host if it was killed, new; with no guard, the host's crash handler, new) | shown again when Explorer restarts or the Start key is pressed; the setting below stays until the next start | back (`WM_ENDSESSION`, new; shown without waiting on Explorer) | back (guard restarted by Windows) | Explorer shows it at the next sign-in | `Taskbar::restore` (`core/common/taskbar.cpp`) |
| Explorer's taskbar set to hide automatically (`ABM_SETSTATE ABS_AUTOHIDE`; Explorer keeps this in the registry). The previous state is kept once in `taskbar.txt` | both | back | back (guard) | next start | back (`WM_ENDSESSION`, new); with Explorer gone or hung the record stays and the next start puts it back | back (guard restarted by Windows) | **stays**: the record went with the package. The user turns it off in Settings > Personalisation > Taskbar | `Taskbar::restore` puts the saved state back |
| The taskbar given back when the layout stops replacing it (an edit, `msg reload`, safe mode) | both | – | – | – | – | – | – | `Host::syncTaskbar` (new): it also gives back a taskbar left hidden by a run that was killed |
| AppBar room for our bars (`ABM_NEW`, `ABM_SETPOS`) | both | back (`ABM_REMOVE`) | Explorer frees a dead bar's room by itself | as crash | back (`WM_ENDSESSION`) | as crash | as crash | `AppBar::remove`; Explorer drops AppBars whose window is gone |
| Work area (`SPI_SETWORKAREA`), only while no Explorer runs: AppBars are Explorer's (below, "Without Explorer"). For the session only (no `SPIF_UPDATEINIFILE`), kept in `work-area.txt` | both | back | next start, or the guard when it gives up; Explorer sets its own when it starts | as crash | gone with the session | as crash | gone with the session, or when Explorer starts | `AppBar::remove`, `Leftovers::giveBack`. With Explorer running it is never called |
| Minimised windows moved out of sight (`SetWindowPos` to -32000, -32000, where Windows keeps them itself), only while no Explorer runs | both | stay there | stay | stay | gone with the session | stay | stay | Nothing to undo: Alt+Tab, the dock and Explorer's taskbar bring them back as always |
| Keyboard hooks (`WH_KEYBOARD_LL`: Win+1…0, kiosk mode; without Explorer the Windows key alone and Win+arrows) and global shortcuts (`RegisterHotKey`) | both | back | Windows removes them with the process | as crash | as crash | as crash | as crash | Windows owns them per process |
| The bundled fonts installed for the account (file, HKCU Fonts value), what was done kept in `fonts-installed.json` | GitHub | stays, on purpose | stays | stays | stays | – | – | the font panel's Uninstall, `msg cleanup now` |
| Kiosk policies (HKCU `Policies\…`: no Task Manager, Run box, Control Panel), the values before kept in a record | GitHub | back when kiosk mode is turned off | **stay**, on purpose: a crash must not open the kiosk | stay | stay | – | – | turning kiosk mode off; the host's next start with kiosk mode off (`Kiosk::setConfig`) |
| A mode's power plan (`PowerSetActiveScheme`) and Windows' presentation settings (`PresentationSettings /start`; only on a PC with a battery, and not when the user has them on already), the plan before kept in `mode.json` | both | back (`Modes::end`) | next start (seconds later, `Modes::restoreAfterCrash`); **back (guard) when it gives up** (new) | next start | back (`WM_ENDSESSION`, new; the mode ends as at quit) | next start | **stays** (the power plan is the user's machine setting; the record went with the package) | `Modes::restoreAfterCrash`, `Leftovers::giveBack`. Not if the user picked another plan meanwhile |
| Keep awake (`SetThreadExecutionState`) | both | back | Windows ends it with the thread | as crash | as crash | as crash | as crash | Windows owns it per thread |
| Windows hidden by scratchpads (`SW_HIDE` on another app's window), kept in `hidden-windows.txt` as handle and process id | both | back (`~Windows`) | back when the windows provider starts again | next start, and **by the guard when it gives up** (new) | shown again (`WM_ENDSESSION`, new), so an app that asks to save at sign-out can be seen | next start | **stay hidden** until the app is closed (Task Manager) | `Leftovers::showHiddenWindows`: only a handle that is still a window of the same process, from a record written since Windows started (new; before, a reused handle number could show another app's window) |
| Windows halfway through a slide | both | put back where they were | stay where the slide left them | as crash | as crash | as crash | as crash | `~Windows`; harmless (the window is on screen) |
| Hosted tray icons (our own `Shell_TrayWnd`, every message passed on to Explorer) | both | back: the window goes and apps find Explorer's again | as quit (Windows destroys the window) | as crash | as crash | as crash | as crash | nothing to undo: Explorer always had every icon |
| `TaskbandHWND` on Explorer's taskbar window | GitHub | put back | Explorer's property stays pointing at a dead window until Explorer restarts (apps' progress and badges then reach nobody) | as crash | the session ends | – | – | `~Windows` puts it back; see the list below |
| Starts at sign-in: the package's `StartupTask` (Store), the HKCU `Run` value `uShellNT` (GitHub and unpackaged) | both | stays, on purpose (the user turned it on) | stays | stays | stays | stays | Store: Windows removes the task. GitHub: `Uninstall.cmd` removes the `Run` value when it starts this copy or a program that is gone; deleting the folder alone leaves it pointing at a deleted file (Windows ignores it). A folder moved or unpacked anew points the value at itself at its first start when the old program is gone (`Autostart::runEntry`); another copy's value is only reported (`msg autostart`) | `msg autostart off`, Settings > Apps > Startup, `msg cleanup now`, `Uninstall.cmd` |
| Bug report folders (`Documents\uShellNT reports`) | both | stay (the user made them to send) | – | – | – | – | stay | the user deletes them |
| Scheduled tasks | – | – | – | – | – | – | – | None are made |
| Files outside `%LOCALAPPDATA%\Packages` (Store) | – | – | – | – | – | – | – | Only those above: bug reports in Documents. AppData, `%TEMP%` (crash files, elevated commands' temporary files) and HKCU are the package's own |

## Without Explorer

µShellNT never ends Explorer and never sets another shell in Windows. When
somebody else did - `taskkill /f /im explorer.exe` (Explorer does not come
back by itself after that), a crash, another shell set in Windows - it
notices 3 s later (`core/host/noexplorer.h`) and gives back what documented
calls can, until Explorer is there again. Tried in Windows 11 on 2026-12-23:

| What goes with Explorer | Here |
|---|---|
| The room of the bars (AppBars): a maximised window lies under them | The bars share the edges and set the work area (`AppBar::strips`) |
| The wallpaper: a plain dark screen | Painted by the shell, the user's own picture, position and colour (`core/host/wallpaper.h`) |
| Minimised windows out of sight: small title bars in the corner | Moved where Windows keeps them. Not a window that runs as administrator |
| Bars hiding for a full-screen app (`ABN_FULLSCREENAPP`) | From the windows provider |
| Windows' messages about windows (`RegisterShellHookWindow`): the list, the dock and the title in the bar up to 2 s behind | The windows provider hears windows' own events (`SetWinEventHook`), only then. A window asking for attention is not told of |
| Start, the Windows key, Win+S, Win+Q, Win+R | The shell's search |
| Win+E; Win+D, Win+M; Win+arrows; Win+Shift+S | The home folder (its window needs no Explorer that has the desktop); every window down and back; halves, maximised, minimised; the Snipping Tool |
| Apps from the Store | Those with a command of their own (Notepad, Paint, Snipping Tool, Terminal) are started by it. Windows starts the others only while Explorer runs: a notice says so and offers to start it |
| Windows' Settings (`ms-settings:`) | The same notice |
| Desktop icons, Win+Tab, Win+V, Win+X and the Run box | Not there. "Start Explorer" in the search, or `ushellnt msg explorer start` |

It works without Explorer by itself: the bars, the dock, the search with
files, the panels, the tray, folders, desktop programs, Task Manager,
Alt+Tab (without pictures), Win+A.

What it saves: Explorer's own memory, about 70 MB with the Start menu's
process on the test machine. Windows' Widgets and search keep their
processes with or without Explorer (there about 160 MB in twelve
`msedgewebview2.exe`); Widgets can be turned off in Windows' own taskbar
settings.

## The way back

Whatever state the shell is in, the user can always get Windows' own
taskbar back:

- **`ushellnt restore-taskbar`** - in Win+R (the Run box needs no taskbar;
  the Store package's `ushellnt` alias), a command prompt, or the GitHub
  zip's `Restore-taskbar.cmd`. Answered by the console client, not only by
  the shell (`core/host/rescue.h`): a shell that answers gives the taskbar
  back until it restarts (`msg taskbar give-back`; refused in kiosk mode,
  whose way out is its code); a frozen one is passed by - the client shows
  the taskbar and clears its record, so the shell does not hide it again
  if it wakes; with no shell, everything a crashed shell left comes back
  (`Leftovers::giveBack`), and the taskbar is asked to show even with no
  record (one that went with an uninstalled package).
- **The Windows key** shows Explorer's taskbar while nothing of ours keeps
  it hidden; **restarting Windows Explorer** in Task Manager (Ctrl+Shift+Esc)
  does too.
- **Win+L, Win+R and Win+X are never taken** by the shell's keyboard hook,
  whatever a widget asks (`WinNumbers::kNeverTaken`): lock, the Run box and
  the menu with Task Manager stay Windows'. Kiosk mode swallows the Windows
  key on purpose; Ctrl+Alt+Del and Ctrl+Shift+Esc are never touched (no
  hook can take Ctrl+Alt+Del anyway), and the kiosk's code ends it.
- **Starting µShellNT** (Start menu, sign-in) gives back a taskbar an
  earlier run left hidden before anything else.

## What is still open

- **Uninstall with the taskbar hidden.** The record goes with the package,
  so nothing can put auto-hide back: the taskbar comes back at the next
  sign-in (Explorer shows it), but stays set to hide automatically until
  the user turns that off in Settings > Personalisation > Taskbar >
  Taskbar behaviours (or quits the shell before uninstalling).
  `ushellnt restore-taskbar` cannot help once the package is gone. Keeping
  a copy of the record outside the package would need unvirtualised
  resources, which the Store edition does not ask for. A GitHub-edition
  user can run `msg cleanup now` first (it names the folders), and
  quitting the shell is enough.
- **Uninstall with scratchpads put away.** Windows ends the package with
  no notice, so the windows provider cannot show them; their apps keep
  running with no window until they are closed. Quitting the shell first
  shows them.
- **`TaskbandHWND` after a crash (GitHub edition).** Explorer's property
  points at a dead window. The windows provider takes the property again
  at its next start; with no next start, apps' progress and badges are lost
  until Explorer restarts. A guard-side undo would need the provider's
  window handle in a record.
- **A mode's power plan after uninstall** stays as the mode set it.
  Turning the mode off before uninstalling avoids it.

## Checking it in the VM

1. "Replace the taskbar" on. `taskkill /f /im ushellnt.exe`: the taskbar
   comes back within a second, then hides again when the host restarts.
2. `taskkill /f /im ushellnt-guard.exe /im ushellnt.exe`: the taskbar stays
   hidden. Start the guard: the taskbar comes back, then hides again. Turn
   "replace the taskbar" off in the layout and start only the host after a
   kill of both: the taskbar comes back (`syncTaskbar`).
3. "Replace the taskbar" on; make the host crash four times quickly (a
   faulty plugin, `tests/faulty`) until the guard gives up: the guard's log
   says "given back: taskbar" and the taskbar is on screen.
4. Focus mode with its power plan; kill both; start the guard and let the
   host fail with a bad layout (exit code 78): "given back: … power plan".
5. A scratchpad put away; kill both; start again: the window comes back.
   Reboot with a stale `hidden-windows.txt` in the state folder: nothing is
   shown, the record is gone.
6. A Store update with the shell running (sideload a higher version with
   `Add-AppxPackage`): the taskbar comes back and the shell starts again.
7. Sign out with the taskbar hidden, sign in with autostart off: auto-hide
   is off again, the taskbar on screen; `guard.log` says "the session ends -
   given back: layout, taskbar" (from the host) and "the session is ending -
   not starting the shell again". The same with focus mode with its power
   plan and a scratchpad put away: all back after sign-in,
   and the next start of the shell gives nothing back twice. A sign-out
   cancelled by another app (Notepad with unsaved text, Cancel): the shell
   goes on, the taskbar stays hidden.
8. `ushellnt msg cleanup` and `ushellnt msg cleanup now` in the GitHub
   edition with autostart and installed fonts.
9. The guard killed: "replace the taskbar" on, `taskkill /f /im
   ushellnt-guard.exe`. About 1.5 s later a new `ushellnt-guard.exe` runs
   (Task Manager) and `guard.log` says "watching the shell (process N) its
   last guard left running". Then `taskkill /f /im ushellnt.exe`: the
   taskbar comes back and the shell starts again. Kill the guard four
   times in a row: the fourth time no new guard comes (the host logs "the
   guard keeps ending"); then crash the host (`taskkill /f` does not run a
   crash handler - use `--crash-after` or the faulty plugin): the taskbar
   comes back from the host's own crash handler. Quit from the menu and
   sign out with the shell running: no new guard is started either time.
10. The way back: "replace the taskbar" on. Win+R `ushellnt restore-taskbar`
    with the shell running: the taskbar shows and stays until a restart
    (`ushellnt msg taskbar` says "given back"). `taskkill /f` of the guard
    and the host, then the same: "Given back: taskbar". Freeze the host
    (a test widget with an endless loop, before the watchdog ends it), then
    the same: "not answering", the taskbar shows and is not hidden again
    when the watchdog's restart comes. Win+L, Win+R and Win+X while the
    apps widget takes Win+letters: all three still Windows'.
11. No bar left: a layout whose only bar is a third-party surface plugin;
    remove the plugin while the shell runs: after 3 s the taskbar shows;
    put it back (`ushellnt msg plugins rescan`): hidden again.
12. Make the guard give up (safe mode crashes too) and give it a bad
    layout (exit code 78): a message box says what happened and the way
    back; `guard.log` has "told the user:".
