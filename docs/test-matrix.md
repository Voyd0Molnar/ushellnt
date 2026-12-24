# Test matrix: sleep, sessions, displays, full screen, z-order

What a shell meets every day and a test on one machine rarely sees. The
part that can be driven without Windows is `tst_matrix` (offscreen, two
screens at 1x and 1.5x); the rest is this list, ticked by hand on Windows
before a release - first in the development VM, then on a real laptop with
a second monitor (the VM has no sleep worth the name and one virtual
display).

## How the shell handles them

- **SystemEvents** (`core/host/systemevents.*`) hears sleep and resume
  (`WM_POWERBROADCAST`, also modern standby), lock, unlock and remote or
  console connects (`WM_WTSSESSION_CHANGE`), the desktop resized
  (`WM_DISPLAYCHANGE`), the clock set (`WM_TIMECHANGE`) and the displays
  going dark or lit (`GUID_CONSOLE_DISPLAY_STATE`) on a hidden window of
  its own. After a burst it waits until the system settles (1.5 s;
  `USHELLNT_RESYNC_SETTLE_MS`) and resyncs once; the displays lit again
  count as such a burst (monitors that slept deeply may come back
  re-enumerated). `SystemEvents::fromNative` maps Windows' message numbers,
  so the tests feed the same ones without Windows.
- **Unseen**: locked, disconnected or the displays dark - providers that
  sample for the bars pause (as before for a lock), and `Shell.unseen` stops
  endless animations (the tray's blinking, the apps' sliding progress) and
  timers only for the eye (the playing position, the uptime, the
  presentation's timer). Back, they read the time at once.
- **Watchdog**: back from sleep, unlocked, reconnected or the displays lit,
  the shell may be slow for 30 s without being stopped (memory paged back
  in after hibernation, every bar drawn again); a gap the watchdog's own
  thread slept through was forgiven already.
- **Guard**: its crash window runs on the wall clock, so a crash before a
  long sleep is out of it after the sleep; a crash recorded "later" than
  now (the clock set back) no longer counts.
- **Graphics** (`core/host/graphicsrecovery.*`): a scene graph that cannot
  start (a remote session without a GPU, a driver being updated) is
  listened to on every Qt Quick window - no Qt message box: the shell
  restarts through the guard (exit code 75) and draws in software while
  the failure is under 10 minutes old; a first frame drawn on the GPU
  forgets it.
- **Resync** (`Host::resync`, also `ushellnt msg resync`): the bars are
  matched to the monitors again (one per entry per screen, a missing one
  built), each is shown at its edge at its size and topmost, unless a mode
  or a full-screen app keeps it hidden; the system's settings are read
  again; after a resume, providers that stopped while the system went down
  start again with a clean crash count.
- **Clocks**: `Shell.woke` at once on resume, unlock, reconnect and a set
  clock - the clock reads the time (a timer that slept shows the old
  minute), its calendars if their half hour passed, the weather after a
  resume; a mode whose end passed meanwhile ends then. A set clock also
  tells QML's `Date` the time zone may have changed
  (`Date.timeZoneUpdated()`).
- **Monitors and scale**: Qt's screens (added, removed, a new main one) sync
  the bars; a bar follows the size and scale of the screen it is on now,
  also when Qt moved it to another one.
- **Full screen**: every bar is a registered AppBar - a reserving one with a
  position, an overlay or auto-hide one without (it reserves nothing) - so
  each hears `ABN_FULLSCREENAPP`; only the bar on the app's monitor hides,
  and comes back placed for the screen as it is then.
- **Explorer restarts** (`TaskbarCreated`): a bar that held its edge
  registers and takes it again; one a mode hid stays hidden.

## Manual list (Windows)

Before each: `ushellnt msg missing` lists nothing, a dock reserving the bottom
and a menu bar at the top of every screen, a maximised window on each.
"Right" means: every bar on its own monitor at its edge, at its size, on
top of normal windows, maximised windows stop at it, the clock shows the
current minute, `ushellnt msg missing` lists nothing.

| # | Do | Expect | VM | Laptop |
|---|---|---|---|---|
| 1 | Sleep (Start → Power → Sleep), wake after 2 min | Right within 2 s of the desktop showing; the log has `resync after resumed` | [ ] | [ ] |
| 2 | Hibernate, wake | As 1 | [ ] | [ ] |
| 3 | Sleep for 30+ min with a calendar in the clock | As 1; events re-read once (one request for all clocks) | [ ] | [ ] |
| 4 | Lock (Win+L), unlock | Right; nothing flickers or rebuilds; `resync after unlocked` | [ ] | [ ] |
| 5 | Connect by RDP from another machine (another resolution), disconnect, reconnect at the console | Right at each step, at the session's resolution; no bar left in the middle of a screen | [ ] | [ ] |
| 6 | Switch user and back | As 4 | [ ] | [ ] |
| 7 | Unplug the second monitor | Its bars wait (or go to the main screen with `"otherwise": "primary"`); maximised windows on the main one stop at its bars | — | [ ] |
| 8 | Plug it back (also into another port) | Its bars come back to it, not to the other one | — | [ ] |
| 9 | Change the main display in Settings | `"primary"` bars move with it | — | [ ] |
| 10 | Scale 100 → 125 → 150 → 200 % live (Settings → Display) | Each step: bars at their edge, thickness in DIP kept (thicker in pixels), icons sharp, reserved area matches | [ ] | [ ] |
| 11 | Two monitors at different scales, drag a window across | Bars stay put; the dock's menus open at the right scale on each | — | [ ] |
| 12 | Change the resolution (Settings → Display) | Right after the change | [ ] | [ ] |
| 13 | A full-screen video (a browser's F11 or a player) on one monitor | That monitor's bars hide, the others stay; Esc brings them back at their edges | [ ] | [ ] |
| 14 | A full-screen game that changes the resolution, then quit | Bars hidden while it runs; back at the restored resolution's edges | — | [ ] |
| 15 | A presentation (PowerPoint F5 or a PDF viewer's presentation mode) | As 13 | [ ] | [ ] |
| 16 | An overlay menu bar (`"mode": "overlay"`) and a full-screen video | It hides too (it hears the full-screen notice as a registered AppBar), and maximised windows still go under it (it reserves nothing) | [ ] | [ ] |
| 17 | Restart Explorer (`taskkill /f /im explorer.exe`, then `start explorer`) | Bars stay on top and take their edges again; the tray's icons come back; a dock hidden by Cinema stays hidden; no "Application Error" of explorer.exe in the event log | [ ] | [ ] |
| 17a | End Explorer and leave it ended for a minute, then `ushellnt msg explorer start` | After 3 s: the wallpaper is there, a maximised window ends at the bars, a minimised one leaves nothing in the corner, the Windows key opens the search, Win+E, D and the arrows work, Settings offers to start Explorer. After the start: all of it is Explorer's again, no strip of the work area lost | [ ] | [ ] |
| 18 | Restart Explorer while a full-screen video plays, then end the video | The bar comes back (it still hears the notice) | [ ] | [ ] |
| 19 | Set the clock (or the time zone) in Settings | The clock shows the new time at once | [ ] | [ ] |
| 20 | `ushellnt msg resync` with a bar dragged off its edge by hand | It goes back | [ ] | [ ] |
| 21 | Let the displays turn off (Settings → Power: screen off after 1 min), wake them | The log has `display off`, then `resync after display on`; a blinking tray icon stops while dark (Task Manager: GPU 0 % for the shell) | [ ] | [ ] |
| 22 | Hibernate with many apps open, wake | No "has not answered" in the log from the watchdog in the first 30 s | [ ] | [ ] |
| 23 | Change the time zone (Settings → Time) | The clock shows the new zone's time at once | [ ] | [ ] |
| 24 | Start the shell with `USHELLNT_GRAPHICS=software` | It draws (slower); the log says `drawing in software` | [ ] | [ ] |
| 25 | Update or reset the graphics driver while the shell runs (Win+Ctrl+Shift+B resets it) | The bars draw again, or the shell restarts once and draws in software; never a message box | [ ] | [ ] |
| 26 | Install the Store package on a fresh user account, offline (network off), start it | The bar is there at once next to Windows' taskbar; the welcome opens as an ordinary window after a moment; About says the Store "could not be asked" after 15 s and nothing waits for it; Esc closes the welcome and it does not come back at the next start | [ ] | [ ] |
| 27 | On the welcome's Start page: "Hide Windows' taskbar", then let the trial run out; again, Keep; then "Show Windows' taskbar again" | Hidden on trial and back by itself after 15 s; kept after Keep; shown again at once | [ ] | [ ] |
| 28 | Turn µShellNT off in Settings → Apps → Startup, open the welcome's Start page | "You turned this off in Windows' settings…" and an "Open Startup settings…" button that opens that page | [ ] | [ ] |
| 29 | A fresh user with two monitors: start, read the welcome's Start page | The bar is on the main screen only; "Other screens" offers every screen. "Show the bars on every screen" puts them on both on trial (Back returns them); "Only this screen" ends the question | — | [ ] |
| 29a | Two monitors: a bar's menu "Show this bar on" → the other monitor (or `ushellnt msg bar 0 screens screen:2`); let it run out; again, Keep; again, then unplug the monitor it came from while it counts | Keep / Back shows on the new monitor; back by itself after 15 s; kept after Keep; unplugged: back, the bar on the main screen until that monitor returns, a notice "A screen was disconnected" | — | [ ] |
| 30 | As 29, but close the welcome without answering | One "Show µShellNT's bars on the other screens too?" notice a few seconds later, never again after Yes, No or letting it go; a monitor plugged in later follows the answer | — | [ ] |

## Z-order (Windows)

Every bar, panel, toast and the OSD is a topmost tool window that does not
take focus (`core/host/surface.cpp`, `panels.cpp`, `notices.cpp`,
`osd.cpp`); a bar is put back on top at its edge each time it is placed
(`core/host/appbar.cpp`, `SetWindowPos(HWND_TOPMOST)` with
`SWP_NOACTIVATE`, so placing it never shows one hidden for a full-screen
app). What Windows keeps above every topmost window - Start, the search and
Task View flyouts, Alt+Tab, the UAC prompt on the secure desktop, the lock
screen - stays above ours; that is right, not a bug.

| # | Do | Expect | VM | Laptop |
|---|---|---|---|---|
| 21 | Open Task Manager with "Always on top", drag it over the dock | It and the dock share the topmost band: the one clicked last is above; the dock never takes focus from it | [ ] | [ ] |
| 22 | Alt+Tab, Win+Tab, Win (Start) with the shell's bars shown | Windows' own views come above the bars and go away cleanly; the bars are on top again afterwards, without a click | [ ] | [ ] |
| 23 | A UAC prompt (run something as administrator) | The secure desktop dims everything, ours too; after it the bars are where they were | [ ] | [ ] |
| 24 | Open a bar's menu or popover, then a panel, then a toast arrives | Menu over the bar, the panel over the menu's bar, the toast over both; closing each leaves the others in place; focus stays with the app that had it while a toast shows | [ ] | [ ] |
| 25 | Drag a normal window over a bar and let go | The window goes under the bar; a maximised one stops at a reserving bar's edge | [ ] | [ ] |
| 26 | An app that sets itself topmost and full screen without being "full-screen" to Windows (a borderless game window, a video player's always-on-top mini player) | Bars stay; if the app covers the whole monitor and Windows sends the full-screen notice, the bar on that monitor hides (row 13) | [ ] | [ ] |
| 27 | Restart Explorer (row 17) while a panel is open | The panel stays above the bars; the bars take their edges and stay above normal windows | [ ] | [ ] |

## On a low-end machine

The same list on the tightest machine the budget is set for (an older
four-core laptop with integrated graphics, 8 GB; `docs/lightness.md`), and
the measured part of it:

| # | Do | Expect | Laptop |
|---|---|---|---|
| 28 | `tools\measure-windows.ps1 -Stage <stage> -Out lightness` (3 runs), then `python3 -I tools/compare-measurements.py lightness --budget` | "within the budget"; every run's CPU mean under 0.5 %, p95 under 2 % | [ ] |
| 29 | The same with `-Minutes 60 -Runs 1` | Private memory grows less than 5 % between the first and the last ten minutes | [ ] |
| 30 | Row 28 with a full-screen video playing on the main monitor (bars hidden) | CPU no higher than at rest: a hidden bar draws nothing | [ ] |
| 31 | Sleep and wake (row 1), then row 28 at once | Numbers as before the sleep; handles and threads back to their level, not one step higher per wake | [ ] |
| 32 | `tst_menus` with `USHELLNT_TEST_NUMBERS` on that machine, no `USHELLNT_SPEED_SLACK` | Every menu opens in under 100 ms warm, under 400 ms cold | [ ] |
| 33 | Sign out and in five times; read `guard.log` ("bars built", "first frame drawn", "every service in use answers") | The medians written into docs/lightness.md, "Cold start"; the first frame before every service answers | [ ] |

When one fails: `ushellnt msg bug` right after, with what was done, and the
row's number.

## Kinds of test, and how many at once

Every CTest gets a label beside its own (`cmake/UShellNTTests.cmake`):
`unit` (a Qt Test program without a window, seconds), `host` (it starts a
shell host offscreen: a QML engine, providers as processes) or `binary`
(the shipped programs themselves, or a tool such as lupdate).
`ctest -L unit` runs the quick ones. The tests that start a host offscreen
also take one slot of the resource `heavy`. With
`ctest --resource-spec-file <build>/ctest-resources.json`, at most
`USHELLNT_HEAVY_TESTS` (2, a CMake cache value) of them run at once and the
light ones fill the rest of `-j`. Without that option ctest ignores it.
`tools\build-windows.cmd` passes it, writes `<build>\ctest.xml`
(`--output-junit`) and ends with `tools/test-summary.py`:
`<build>\failures.txt` holds the first failure line, the Actual/Expected
lines and the location of every failed test, and the run prints it with the
ten slowest tests.

## Smoke run (Windows)

The CTests run offscreen; `tools\smoke-windows.cmd` (a wrapper of
`tools\smoke-windows.ps1`, Windows PowerShell 5.1) starts the built shell for
real, through the guard, and clicks through it. Run it in the VM after
`tools\build-windows.cmd`, or have go.cmd run it before it starts the shell:

    set SMOKE=1 & \\20.20.20.1\Data\<folder>\go.cmd

It never touches the user's own shell: a state and settings folder under
`%TEMP%\ushellnt-smoke-<time>` (`USHELLNT_STATE_DIR`, `USHELLNT_CONFIG_DIR`),
its own `USHELLNT_INSTANCE` and control pipe (`USHELLNT_CONTROL`), and a
layout of its own - a menu bar with every widget and a dock - that leaves
Windows' taskbar alone (`replaceTaskbar: false`). It is not hermetic: the
providers are the real ones. The clicks are real mouse input, so nobody
should use the machine while it runs (about ten minutes).

What it does, in order:

1. Starts the guard with that layout and waits for `msg ping`.
2. Finds the widget tiles through UI Automation (Qt gives each element its
   objectName as the AutomationId: `tile:<id>`, `more:<slot>`) and clicks
   each one that is on screen. A new window of the shell is the popover:
   its time to show (against the 100 ms budget, `-BudgetMs`), a screenshot,
   then Esc - it must go, and the keyboard must come back. The apps, tray
   and workspaces widgets are not clicked (`-Skip`): they would start
   programs or move the desktop. Then each slot's overflow button.
3. A right click at each bar's inner edge (the bar's menu).
4. Through `ushellnt msg`: the Control Center, the palette, the start menu,
   every panel (`msg panels`) and every welcome page - each shown,
   photographed and closed.
5. Stress: every popover opened and closed `-Repeat` (20) times, edit mode
   on and off, every theme, three colour schemes, Polish and back, `resync`
   and a QML `reload`. Text scale has no msg command and is left to the
   offscreen tests.
6. A provider process killed: a new one must take its place within 60 s.
   The shell killed: the guard must start it again (not with `-NoGuard`).
7. `ushellnt restore-taskbar`, and Windows' taskbar must be shown.
8. `msg quit`, and only this run's processes are ended.

After every step it checks that the shell is still there and reads the new
log lines (`guard.log` of the run's state folder) for
`TypeError|ReferenceError|Binding loop|QML.*Error|failed to load`. New crash
files in `%TEMP%` count too. The summary goes to
`%LOCALAPPDATA%\ushellnt-build\smoke-summary.txt` (go.cmd prints it; the
VM's share is read-only); every step, the screenshots and the log go to
`%LOCALAPPDATA%\ushellnt-build\smoke`. Exit code 1 on a crash or a QML
problem; a slow popover, an Esc that did not close one, or a widget with no
popover is a warning.

`tools/check-sources.py` reads every `tools\*.ps1` for PowerShell 7 syntax
(`??`, `?.`, the ternary, `&&`/`||`, `-Parallel`, `utf8NoBOM`) and for
characters past ASCII without a BOM: Windows PowerShell 5.1 runs them.

## Screens tour (Windows VM)

The rows about monitors above (7-12) need a second monitor, which neither
the development VM nor the people who test µShellNT have. In the VM a
virtual one stands in: the Virtual Display Driver
(github.com/VirtualDrivers/Virtual-Display-Driver, MIT, release-signed),
installed once with `tools\winvm\vdd-install.ps1`, test VM only:

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\winvm\vdd-install.ps1 -Driver <folder with MttVDD.inf> -Count 1

The same script plugs and unplugs it (`-Plug`, `-Unplug`: its device turned
on or off), changes how many there are (`-Count n`) and takes it away
(`-Remove`). Its resolutions come from `C:\VirtualDisplayDriver\vdd_settings.xml`.

`tools\winvm\screens-tour.ps1`, in an elevated prompt after
`tools\build-windows.cmd`, starts the built shell through its guard (its own
state, settings, instance and pipe; Windows' taskbar left alone) with a
menu bar on every screen, a dock on the main one, a bar on the second
monitor only and one there with `"otherwise": "primary"`, and goes through:

| Step | Does | Checks (with `ushellnt msg geometry`) |
|---|---|---|
| 1 | The virtual monitor unplugged | One screen; the second-monitor bar not shown, the "otherwise" bar on the main screen |
| 2 | Plugged in (`-Count 1`, `-Plug`) | Two screens, a menu bar on each; both second-monitor bars on it (row 8) |
| 3 | It at 150 % (`-ScaleMode Manual`: you set it in Settings and press Enter; `Api`: set through DisplayConfig, undocumented; `Skip`) | Its device pixel ratio 1.5; every bar on it 1.5 px per DIP thick; the clock's card, opened by a click there, inside that monitor (rows 10, 11) |
| 4 | Unplugged | One screen; the second-monitor bar gone, the "otherwise" bar on the main screen; the shell not restarted by its guard (row 7) |
| 5 | Plugged back | Both bars home again (row 8) |
| 6 | It made the main display, then the old one again | The dock goes with the main display and back (row 9) |
| 7 | Its resolution 2560x1440, then 1920x1080 | The shell sees the new size, the bars at its edges (row 12) |

After every step: the shell is still the same process, Windows and the
shell count the same screens, no shown bar is outside every screen, one menu
bar per screen and the dock on the main one. Each step waits for the shell
to settle (`msg geometry` the same for 2 s, at most 15 s) and photographs
the desktop. The report is `<build>\screens-tour\screens-tour.txt`, with the
pictures and the run's `guard.log`; exit code 1 when a step failed. At the
end, also after a failure, the displays are put back: the main display, the
virtual monitor's resolution and scale, its count, and plugged or unplugged
as it was.

What it cannot show: real monitors' own timing and EDID quirks, a monitor
on another graphics adapter, and docking stations - the laptop column.

## Hermetic by default

Only `USHELLNT_HERMETIC=1` turns it on ("0", "true" or empty leave the real
machine), and a switch set to an empty value counts as not set, so a test
that "clears" one with `qputenv(name, "")` gets the stand-in back. Global
hotkeys and the Win-key hook stay off in a hermetic run too, also where a
CTest starts the shipped binaries on the real platform. The switch is in
every build, the Store's included: it is not a security boundary (whoever
sets a process's environment can already load code into it through
`QT_PLUGIN_PATH` or `QML_IMPORT_PATH`), but it is never silent - a process
that has it logs one warning saying so at its first question, in
`guard.log` and so in a problem report.

Every CTest leaves the machine it runs on alone - the development VM, a
build host, the user's own PC beside their running shell. The suite now
runs on a real Windows 11, where a switch a test forgot (or unset in a
cleanup, for the next case of the same process) used to reach the real
thing. So the test-wide environment is set once, after all tests are
added (`ushellnt_finish_tests` in `cmake/UShellNTTests.cmake`, deferred by
every CMakeLists.txt that has an `add_test`; `tools/check-sources.py`
refuses one that is not), on top of each test's own `ENVIRONMENT`:

| Variable | Value | Why |
| --- | --- | --- |
| `USHELLNT_HERMETIC` | `1`, always | The master switch below (`core/common/hermetic.h`, read once). A test cannot set or unset it (`check-sources.py` refuses `qputenv`/`qunsetenv` of it). |
| `USHELLNT_STATE_DIR`, `_CONFIG_DIR`, `_REPORT_DIR`, `_SECRETS_FAKE` | under `test-data/<test>` | Never the user's folders, Credential Manager, never another test's. |
| `USHELLNT_CONTROL` | `ushellnt-test-<build>-<test>` unless set | Its own control pipe. |
| `USHELLNT_INSTANCE` | `ushellnt-test-<build>-<test>` unless set | Its own single-instance name for the guard and the host (`core/common/singleinstance.h`): a test never meets the shell running in the same session, and never refuses to start because of it. The guard CTests and `tst_guardpolicy`/`tst_guardwatch` set fixed names of their own. |
| `USHELLNT_LANGUAGE` | `en` unless set | Tests compare the shell's words. |
| `USHELLNT_TEXT_SCALE` | `1` unless set | Windows' text size never reaches the tests' measurements. |
| `USHELLNT_LAUNCH_FAKE` | `1` unless set | Links are recorded (`Caller::launched()`), apps started through WinShell go to the launch log. |
| `USHELLNT_TEST_SLOW` | the timeout scale, when above 1 | Slow machines. |

Not test-wide on purpose: `USHELLNT_QUIT_DRYRUN` (a test process quitting
touches nothing, and the CTests that run the real binaries need them to
end), `USHELLNT_STORE_FAKE` (an unpackaged build never calls the Store;
`tst_welcome` checks the unlicensed answers), `USHELLNT_SESSION_ENDING`
(only the guard test that pretends a sign-out).

### What `USHELLNT_HERMETIC=1` does

A switch a test sets still wins, with the test's own file. Without one,
the stand-in lives under `<state folder>/hermetic/`:

| Real thing | Switch of its own | Hermetic stand-in |
| --- | --- | --- |
| Shutdown leftovers (power plan, presentation settings) | `USHELLNT_LEFTOVERS_DRYRUN` | dry run |
| Kiosk: Explorer's taskbar, the keyboard hook, policies | `USHELLNT_KIOSK_DRYRUN` | dry run (policies stay out of the registry) |
| Fonts installed for the user | `USHELLNT_FONTS_DRYRUN` | `windows/Fonts` |
| Focus assist, night light, power plan, Settings pages of modes | `USHELLNT_MODES_DRYRUN` | `modes.log` |
| Explorer's taskbar hidden / auto-hide (`core/common/taskbar.cpp`) | `USHELLNT_TASKBAR_DRYRUN` (new) | the record kept, Explorer untouched |
| Autostart (StartupTask, Run key) | `USHELLNT_AUTOSTART_FAKE` | the fake, starting `disabled` |
| Settings pages (`Shell.openSettingsPage`) | `USHELLNT_PERMISSIONS_FAKE` / `_AUTOSTART_FAKE` | not opened, answered true |
| Links (`Qt.openUrlExternally`, `QDesktopServices::openUrl`) | `USHELLNT_LAUNCH_FAKE` | recorded |
| Apps started by `ushellnt.win.windows` (ShellExecute, run as administrator, with files) | `USHELLNT_LAUNCH_FAKE` + `_LAUNCH_LOG` | `launch.log`, no UAC prompt |
| Network (`NetGate`, the aiusage provider) | `USHELLNT_NET_ALLOW` | only the test's own servers; `NetGate::allows` (what the tests check) is unchanged, `NetGate::reaches` refuses the rest |
| Start menu (the Windows key pressed) | - | not pressed |
| Elevated commands (`Command`, UAC) | - | refused, as if the user said no |
| Tray icons (`ushellnt.win.tray`'s `Shell_TrayWnd`) | - | no tray window, an empty tray |
| Real windows (`ushellnt.win.windows`: activate, minimize, close, end, place, slide, hide, thumbnail buttons) and Explorer's `TaskbandHWND` | the mock provider | listed only, never acted on |
| Volume, mute, default device, microphone, app volumes (`ushellnt.audio`) | - | published, never set |
| Brightness (`ushellnt.brightness`) | `USHELLNT_BACKLIGHT` (Linux) | read, never set |
| Media sessions (`ushellnt.win.media`, `ushellnt.linux.mpris`) | the mock provider | no play, pause, skip or seek |
| Virtual desktops, tiling managers (`ushellnt.workspaces`) | `USHELLNT_WORKSPACES_BACKEND` / `_FAKE` | no backend unless the test names one |
| Keyboard layout, the Windows Security screen (`ushellnt.keyboard`) | `USHELLNT_KEYBOARD_FAKE` | neither |
| A domain controller's password answer (`ushellnt.keyboard`) | `USHELLNT_KEYBOARD_DIRECTORY_FAKE` (a file; the kept answer in `USHELLNT_STATE_DIR`) | neither |
| VPNs, drives, print jobs, Settings (`ushellnt.office`) | `USHELLNT_OFFICE_FAKE` | nothing |
| Settings pages of `ushellnt.security`, `ushellnt.privacy` | `USHELLNT_SECURITY_FAKE`, `_PRIVACY_FAKE` | not opened |
| Remote hosts (`ushellnt.remotes`: ssh, wsl, mstsc, docker) | `USHELLNT_REMOTES_FAKE` | not started |
| Files in the search (`ushellnt.win.files`: Windows' index, opening) | `USHELLNT_FILES_FAKE` (a folder instead of the index, or `off`), `USHELLNT_FILES_OPENED` (a log instead of opening) | the index is not asked, nothing is found or opened |
| Recent files and jump-list tasks (`ushellnt.recent`) | `USHELLNT_RECENT_OPENED` | not opened |
| Processes (`ushellnt.processes`: end, kill, priority, show) | - | listed only |

Read only, left as they are: the Store licence of an unpackaged build
(never asks the Store), Windows' text size, accent, wallpaper and other
preferences (`systemprefs.cpp`; offscreen they are not read at all), the
processes, power, machine and system-stats providers. Already kept away
offscreen without a switch: app bars, global hotkeys, the Win-key hook
(`winnumbers.cpp`), auto-hide, panels' native windows.

A new path that changes the machine gets a switch of its own for the tests
that check it, and `Hermetic::file()` / `Hermetic::on()` (or, in a
provider that does not link `ushellnt_common`, a `hermetic()` reading
`USHELLNT_HERMETIC` once) so that no other test reaches it.
