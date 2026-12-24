# Known limits of 1.0

What µShellNT 1.0 was tested on, and what it was not. This is a plain
list, not a promise: where the shell was never seen running, it may work,
or it may not. (For whoever releases: keep it true - a test added, dropped
or not run before the release changes this page.)

## What it was tested on

All of 1.0's testing on Windows ran in one virtual machine:

- Windows 11 (x64) in a virtual machine, with no graphics card of its own:
  everything is drawn by the CPU (Windows' "Microsoft Basic Render Driver").
- One screen, and two virtual screens from a virtual display driver, at
  100 % and 150 % scale.
- Touch from synthetic input (Windows' pointer injection), not from a real
  touch screen.
- The automatic tests (`ctest`), offscreen, on the same machine; the same
  tests on Linux for the parts that are not Windows-only.

The numbers in [lightness.md](lightness.md) say which machine they come
from. None come from the virtual machine.

## What was not verified on real hardware

- **Graphics cards and their drivers** (Intel, AMD, NVIDIA, Qualcomm): the
  glass, the blur behind popovers and the animations were only ever drawn
  in software. A driver that draws badly or resets is what the shell's
  graphics recovery is for, but it was not seen happening on a real one.
- **Laptops on battery**: the energy saver, the power plans, sleep and wake
  on a real battery, lid close.
- **Real touch screens and pens**: tapping, holding and swiping were checked
  with synthetic touch only; pens not at all.
- **Physical monitors plugged in and out**: docks, KVM switches,
  DisplayPort chains, a monitor that wakes slowly, a laptop's own screen
  turned off.
- **Mixed scales on physical monitors** (a 150 % laptop screen beside a
  100 % monitor): tested only with virtual screens.
- **HDR**, and the colours of the glass on an HDR desktop.
- **High refresh rates** (120 Hz and more) and variable refresh.
- **ARM64 devices** (Windows on ARM): built for, never run.
- **Windows 10**: the package allows 1809 and later; 1.0 ran on Windows 11
  only.
- **Windows in another display language** than the virtual machine's
  English, right-to-left languages, and screen readers other than Narrator.

## What the shell does about it

On hardware nobody saw, it keeps to what draws well anywhere:

- **The plain look by itself**: solid glass, no blur, no motion when it
  draws in software, on a CPU device, or when its frames take too long to
  draw (`core/host/plainlook.h`; the layout's `"effects": "always"` keeps
  the effects on a slow or CPU device).
- **Safe mode after crashes**: three quick crashes in a row (or five in ten
  minutes), and the shell starts with its own plugins only, the default
  dock and the plain look. Windows' taskbar comes back after every crash.
- **Safe mode when asked**: Ctrl+Alt+Shift+F11 or
  `ushellnt msg safe-mode` while it runs (the GitHub zip: `Safe-mode.cmd`,
  also when it does not run).
- **Bars kept on a screen**: after monitors change, a bar left on no screen
  is placed at its edge again, or moved to the main screen.
- **Windows' taskbar back** whenever the shell quits, crashes or cannot
  start; `ushellnt restore-taskbar` in Win+R if it is still missing.

If something goes wrong on your machine, [support.md](support.md) says how
to report it.
