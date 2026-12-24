# Touch

µShellNT works with a finger on a touch screen the way Windows' own
taskbar does: a tap is a click, and a finger held still is a right click.
Nobody on the project has a touch screen. What is said here is checked
two ways. The offscreen tests (`tests/tst_touch.cpp`) use a made-up touch
screen. In the Windows VM, Windows' own touch injection runs
(`tools/winvm/touch`, `tools/winvm/touch-tour.ps1`). Neither is a real
panel with a real finger. Read "Not checked" at the end before you call
touch supported for a release.

## What a finger does

| Where | Tap | Held (press and hold) |
|---|---|---|
| A widget | what a click does (its card, its panel, its action) | the widget's own menu, if it has one (the clock). If it has only a tooltip, the tooltip shows for 4 s, since a finger cannot hover. Held again while the tooltip shows, or without one: the widget's menu from the bar (what it offers, Widget settings…, Edit bars, Remove from the bar) |
| An app's button (dock, taskbar) | what a click does | the app's menu, opened at the button. "Window buttons" in that menu shows the thumbnail buttons that hovering shows (play/pause and so on) and keeps them until a tap outside |
| Between app buttons, an empty part of a bar | nothing | the bar's menu |
| A tray icon | the app's own click | the app's own menu. Windows puts the pointer where the finger is, so the app opens its menu there |
| A workspace | goes there | its menu |
| A drive (disks widget) | opens it | its tooltip (free space) for 4 s |
| An error tile | its menu | its menu, at the finger |
| The Control Center's quick tiles | on or off | more about it, as a right click |
| Edit mode: a tile | - | the tile's menu (Settings..., Move to, Remove) |
| Edit mode: a tile, dragged | moves it along the bar | - |
| A long popover, a panel | - | a swipe scrolls it |

The mouse, the pen and the keyboard do what they did before. The hold is
only for a touch screen (`TouchHold`, `acceptedDevices: TouchScreen`). A
hold is never followed by a click: Qt's TapHandler gives no tap after a
hold, and a MouseArea next to one checks `fired`.

Windows also makes mouse clicks of a finger, for programs that know only
the mouse: a left click after a tap, a right click after a hold. They come
after the shell has answered the finger itself, and Qt takes them for a
click outside whatever just opened. The shell leaves them out
(`PointerWatch`, `core/theme/pointerwatch.cpp`); the right click stays where
no `TouchHold` answered the hold, as in a panel's lists. Until 0.1.0.13 they
closed every menu of a hold and every card of a tap at once; the offscreen
test had no such clicks then.

The finger that opened a menu chooses nothing in it: Qt tells its lifting to
the menu first, and a menu clicks the entry the finger is over - holding an
empty part of a bar could open the settings. `PointerWatch` keeps that from
the menu as well; the next finger chooses.

For a plugin author: [writing-widgets.md](writing-widgets.md), "Touch",
and `TouchHold` in [plugin-api.md](plugin-api.md).

## Checking it without a touch screen

**Offscreen** (`ctest -R '^touch$'`, Linux and Windows alike).
`tests/tst_touch.cpp` presses a made-up touch screen on a real dock with the
mock provider. It checks the tap, the clock's menu, the tooltip and the
widget's menu after it, the bar's menu on an empty part, an app's menu, an edit-mode
tile's menu, a swipe through a 32-row mixer, and that a held mouse opens
nothing. It also checks `msg geometry`.

**In the VM** (Windows' real pointer input; the VM has no touch screen):

```
tools\build-windows.cmd
pwsh -NoProfile -File tools\winvm\touch-tour.ps1
```

`tools\build-windows.cmd` also builds `ushellnt-touch.exe`
(`-DUSHELLNT_BUILD_DEVTOOLS=ON`; never installed, never in a package). It
injects touch through a synthetic pointer device (Windows 10 1809 and later),
or through `InjectTouchInput` with `--legacy`. The shell gets real
`WM_POINTER` touch:

```
ushellnt-touch screens                      the monitors, numbered as --screen takes them
ushellnt-touch tap 640 1050                 a tap (physical pixels, whole desktop)
ushellnt-touch --screen 2 longpress 40 20   held 1.2 s, from monitor 2's corner
ushellnt-touch swipe 100 1050 900 1050 300  in 300 ms
ushellnt-touch twofinger-tap 640 1050 60
ushellnt-touch pinch 640 600 300 80 400     two fingers, 300 px apart to 80
```

The tour starts its own shell, with its own state, instance and pipe and a
layout that leaves Windows' taskbar alone. It finds every tile with
`ushellnt msg geometry`, the shell's bars, items and open windows in
logical and physical pixels. It taps and holds each tile, taps inside and
outside what opens (one tap opens one thing), taps and holds the bars, holds
the app buttons, swipes the dock and the mixer, taps another tile past an
open card, and taps and pinches with two fingers. It minimises the open
windows first and closes the folder windows it opened. After each step it
asks `msg geometry` what opened or closed. The report goes to
`%LOCALAPPDATA%\ushellnt-build\touch-tour\touch-tour.txt`, with a screenshot
for each step that failed. The paths come from the environment:
`USHELLNT_BUILD`, `USHELLNT_SOURCE`, `USHELLNT_QTDIR`, `USHELLNT_TOUCH`,
`USHELLNT_TOUR_OUT`.

## Small targets

Windows asks for about 40 px (7 mm) for a finger. These are smaller and
stay as they are for 1.0: no redesign, only listed.

| What | Size | Where |
|---|---|---|
| Edit mode's remove (x) on a tile | 16 px | `core/host/qml/WidgetSlot.qml` |
| A workspace in a grid of tiny pills | 10-14 x 5-9 px | `plugins/ushellnt.widget.workspaces` |
| The menu bar's widgets and tray icons (`compact`) | about 18 px pictures, 28 px rows | `plugins/ushellnt.menubar` |
| A tray icon | picture + 10 px (28 px by default) | `plugins/ushellnt.widget.tray` |
| The overflow (») | 22 px (menu bar), 28 px (dock) | `WidgetSlot.qml`, `moreSize` |
| A window list row's close (x) | 28 px | `plugins/ushellnt.widget.apps` |
| A thumbnail button | 32 x 28 px | `plugins/ushellnt.widget.apps` |

With "Icon size" on the dock (its settings) set to 32 or more, the dock's
targets are large enough. The menu bar stays slim on purpose.

## Not checked

These need a real device and are not claimed for 1.0:

- A real touch panel (digitizer timing, palm rejection, Windows'
  feedback circles). Injection is not a finger.
- Edge swipes. Windows takes those itself (Action Center, Task View), and
  a bar that hides automatically shows again only where the pointer goes.
  On a touch-only device, keep "Hide automatically" off.
- Two monitors with touch on one of them, and touch across monitors with
  different scales. `ushellnt-touch --screen` and the "physical"
  numbers make the injection right, but there is no second touch panel
  to try.
- The touch keyboard over the bars, and the pen's barrel button as a
  right click.
- Magnify on the dock follows the pointer only. A finger sees no
  magnification, which is fine.
