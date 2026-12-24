# Lightness, measured

µShellNT says how light it is only with numbers measured the way this page
describes, on a machine this page names, next to the shells it is compared
with on that same machine. **What is not measured here is not claimed** -
not in the README, not on the Store page, not in a reply to anyone. A number
from another machine, another build or another method is not compared with
these.

## How we measure

One machine, one sitting, every shell measured the same way by
`tools/measure-windows.ps1` (the details are the sections below):

1. **A fresh boot**, signed in, then nothing opened: no other apps, no
   media, no download, Windows Update and the Store idle, the display on
   and not locking.
2. **On AC power**, the power plan written down (the script records it,
   and whether the machine is on battery).
3. **A fixed layout**: µShellNT starts from a fresh state folder with its
   default layout, or with one named preset (`-Preset <id>`); the result
   says which. Another shell runs with its own default look, said in
   `-Layout`.
4. **Ready, then left alone**: µShellNT is measured only once its services
   answer (`ushellnt msg startup` lists "services answer"); then **5
   minutes to settle** (`-Settle 300`).
5. **10 minutes sampled every second** (`-Minutes 10`), nobody touching the
   mouse or the keyboard; **3 runs** per shell, each from a fresh start.
6. **The same machine for every shell compared**, one after another, each
   alone: µShellNT quit before another shell is measured. The script only
   measures processes it is told about by name; it installs nothing, starts
   no other shell and stops only the µShellNT it started itself.
7. **Everything kept**: the JSON and CSV of each run, the machine (CPU,
   cores, RAM, Windows build, displays and their scale, graphics, power
   plan) and the method go with the numbers.

The development VM is never a published number: its CPU and graphics are
emulated.

## What is claimed

- Only numbers from a run whose JSON and CSV are published beside them,
  with the machine they came from. No published file, no number.
- Only the method on this page. A number taken another way (Task
  Manager, another tool, another settle or sample time) is not set beside
  these.
- A comparison only between shells measured on the same machine by the same
  script, and said for what it is: Windows' own taskbar lives in
  `explorer.exe`, which also runs the desktop, File Explorer windows and
  shell extensions - an upper bound for "the taskbar", never like for like.
  Another shell is measured by the program names the person measuring gives;
  its result says which.
- Per run, the median, the 95th percentile and the peak; a claim uses the
  worst of the three runs' medians. Nothing is averaged across machines.
- What is not measured (GPU time, the kernel's work, disk and network) is
  not claimed either way.

## What is measured

Memory and CPU **at rest**: the shell is running, nothing is asked of it.

- **Every process of the shell, together.** For µShellNT that is the guard,
  the host and every provider: every process whose program is in the
  shell's folder (the package's or the build's), and the `ushellnt*`
  processes they started, found again every 10 s, so a provider started or
  restarted while we measure counts. An app opened from the dock is a child
  of the host but not the shell: it is left out, and named in the result
  (`excludedChildren`). For another shell: the processes named, and with
  `-Children` the processes they started. Explorer is measured by name
  only: its children are the apps the user opened, not the taskbar.
- **Memory**: the working set (what is in RAM now), the private working
  set (the part of it no other process shares) and the private bytes (the
  commit: what the processes reserved for themselves, in RAM or in the page
  file), summed over the processes. Shared DLLs count in each process's
  working set: that sum is what Task Manager would show added up, not what
  the machine would gain back; the private working set is closer to that.
- **GDI and USER objects** (`GetGuiResources`), summed: like handles, flat
  at rest; one that climbs is a leak (`USHELLNT_DEBUG=1` also logs them
  hourly from inside the shell, `core/common/leakwatch.h`).
- **Wake-ups** (with `-Wakeups`): the context switches per second of the
  subject's threads, from Windows' "Thread" performance counters, read for
  about a second every 10 s (a read costs CPU of its own, so not every
  sample). A stand-in for how often the shell wakes, not a count of timer
  wake-ups. Where the counters cannot be read by their English names (a
  Windows in another language) the result says so and leaves them out.
- **CPU**: processor time used between two samples, as a share of the whole
  machine (all logical CPUs = 100 %) - its mean, median, 95th percentile and
  peak over the samples - and as CPU seconds per minute.
- **Handles and threads**, summed over the processes: at rest they stay
  flat; one that climbs is a leak long before the memory shows it.
- **Each process on its own** too (`perProcess`: working set, private bytes
  and CPU per program name), so a heavy provider is named, not averaged
  away.
- **GPU memory** (with `-Gpu`): the dedicated video memory of the processes,
  from Windows' "GPU Process Memory" counters where the driver has them;
  left out, and said so, where it does not. Not part of any claim yet.
- **The compositor beside it**: `dwm.exe` draws every window, ours too; its
  CPU is recorded next to the subject's and never added to it, since other
  windows cost it as well.
- Not counted: GPU time (and GPU memory unless `-Gpu`), the kernel's work
  for us, wake-ups unless `-Wakeups`, disk and network (at rest there
  should be none: µShellNT sends nothing unasked).

## At rest

- The machine: plugged in, the power plan written down, no other apps
  open, no media playing, no download or update running (check Windows
  Update and the Store), the display on and not locking.
- The shell: started fresh and left alone. µShellNT starts with a fresh
  state folder and its **default layout** (no welcome panel), or the preset
  `-Preset <id>` puts on once it is up (`ushellnt msg preset <id>`, then
  `preset keep`), unless the run says `-StateDir user`. Another shell runs
  with its own default look. A shell already running (`-Attach`, the
  Store package with the user's own layout) is measured as it is and never
  quit; its layout is whatever `-Layout` says, so it is a number for that
  layout only.
- **Ready**: the script asks `ushellnt msg startup` every second until the
  phases list "services answer" (every service the bars use answers), and
  gives up after 3 minutes (`-ReadyTimeout`): a shell whose services do not
  answer is not at rest. The start-up phases go into the result.
- **Settle**: 300 s after the services answered before the first sample -
  start-up work, caches, first paints and the first slow polls are over by
  then.
- **Sampling**: every second for 10 minutes. The shell's processes are
  looked for again every 10 s (`-TreeEvery`) and at once when one ended:
  reading the whole process list is what costs, and the sampler's own CPU
  is not the subject's but is still noise on the machine. Nobody touches the
  mouse or the keyboard; the clock may tick and the tray may change, as at
  any rest.
- **The clock with seconds**, if the layout has one, wakes the shell every
  second: a run says which (the default layout's clock shows minutes). A
  number with seconds on is given as such, never as the shell at rest.
- **Runs**: 3 per shell, each from a fresh start (`-Runs 3`). The numbers
  given are each run's median, 95th percentile and peak; a claim uses the
  worst of the three medians.

What the shell itself does at rest, so a number can be read against it
(`tst_idle` keeps the QML side honest: no repeating QML timer or running
animation in the default layout once it settled):

- The clock wakes once a minute, on the minute (once a second only with
  seconds shown); the next-meeting countdown likewise, and only with a
  calendar.
- A window asking for attention flashes seven times (taskbar style) or
  bounces five times (dock), then stays marked without drawing.
- Providers that poll do so slowly and skip the work while the session is
  locked (the input desktop is not the user's: the lock screen, a UAC
  prompt):

  | What | How often | While locked |
  |---|---|---|
  | The window list | every 2 s, a safety net beside Windows' events | skipped |
  | The apps' audio sessions | every second | skipped |
  | Microphone, camera and location dots | every 2 s | skipped |
  | Caps Lock, Num Lock, the layout | three times a second | skipped |
  | The tray: stay on top, drop icons of apps that ended | every second (which app owns each icon: every 5 s) | skipped, caught up on the first look after |
  | Time use ("where my day went") | a look every 5 s, written once a minute when it changed | skipped: locked time is nobody's app time |
  | Workspaces: komorebi | a `komorebic state` every second | skipped |
  | Workspaces: Windows' desktops | the registry's change event, and every 1.5 s for what it misses | the timer skips; the event still reads |
  | Offices' VPN, drives and printers | every 15 s | skipped |
  | Brightness | the laptop panel every 5 s, external monitors (DDC/CI) every 30 s | skipped |

  Caps Lock stays a poll: the low-level keyboard hook (Win+1…0, Win+T/B)
  lives in the host and is installed only while the shell takes those
  keys, the keyboard provider is another process, and the layout of the
  window in front has no event to listen to - a second hook to save three
  cheap reads a second is not worth it. Remote hosts (wsl, docker,
  Hyper-V) are asked only when the search opens. Files are found by
  Windows' own index: the provider (`ushellnt.win.files`) starts when the
  search is opened for the first time, and asks once typing has paused for
  60 ms, for the last text only - no folder is walked, nothing watched.
- An app's indeterminate progress (the sliding bar on its button) moves
  only while its bar's window is shown: not while a mode or a full-screen
  app hides the bar.
- Locked or disconnected: the CPU, memory and process samplers are told
  nobody looks and stop until the user is back.
- Each provider process waits on the host's process handle to end with it
  (no timer).

## How to reproduce

On the machine to measure, in Windows PowerShell, from the source folder.
µShellNT from a staged package (`tools/package-windows.cmd`) or a build:

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Stage $env:LOCALAPPDATA\ushellnt-package\stage -Out lightness
```

A build whose plugins are not next to the program needs them passed on:

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Stage $env:LOCALAPPDATA\ushellnt-build -HostArgs --plugins,<source>\plugins,--plugins,<source>\themes -Out lightness
```

Then, with µShellNT quit, the shells to compare, each already running
(the script starts and installs nothing of theirs):

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Process explorer -Label "Windows taskbar (explorer.exe)" -Out lightness
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Process <name>,<name> -Children -Label "<shell and version>" -Out lightness
```

µShellNT already running - the Store package, say - measured as it is
(never quit by the script), its layout said in words:

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Attach -Layout "default layout" -Out lightness
```

Add `-Preset <id>` to a `-Stage` run for a fixed preset instead of the
default layout, `-Wakeups` for the context switches, `-Gpu` for the video
memory. Paths can come from the environment instead of the command line:
`USHELLNT_MEASURE_OUT` for `-Out`, `USHELLNT_MSG` for the program that sends
`ushellnt msg` commands when it is neither next to the shell nor on the
PATH.

And one table from all of them:

```powershell
powershell -ExecutionPolicy Bypass -File tools\measure-windows.ps1 -Table lightness
```

Each run also writes `lightness.md` in the folder, the same table, and
each run writes `<label>-<run>.json`: what was measured, the Qt version,
the subject's version, Windows, the CPU, the machine (cores, RAM, displays
with their size and scale, graphics, power plan, on battery or not, an
elevated PowerShell or not), the method, the numbers and every sample - the
same shape as the tests' `menus.json` (menu open times, `tst_menus` with
`USHELLNT_TEST_NUMBERS`), so one page can show both - and
`<label>-<run>.csv`, every sample as a row for a spreadsheet.

Runs from several folders compared, and checked against the budget:

```
python3 -I tools/compare-measurements.py lightness
python3 -I tools/compare-measurements.py lightness --budget
```

It gives one row per shell, the median of the runs' medians with their
range, and refuses runs from different machines, or of one shell from
different builds (`--force` prints them anyway, marked as not comparable).
The host does not write down which renderer Qt picked; the graphics
adapter is in the machine section, and a run on the software renderer
(the VM) is never a published number.

Explorer runs the desktop and File Explorer too, so its numbers are an
upper bound for "the taskbar" - say so wherever they are shown (the
result's `subject.note` says it too).

The script itself is checked without measuring anything: `-DryRun` reads
a made-up process list (`tests/measure/fake-processes.json`), writes the
files a real run writes and checks every field and the numbers worked out
by hand. It is the manual test `measure-dry-run` (Windows), skipped unless
`USHELLNT_MEASURE=1`:

```
ctest --test-dir <build> -L manual --output-on-failure
```

with `USHELLNT_MEASURE=1` set in the environment.

## Cold start

How long from the start to the bars on screen, and to everything in them.
The host writes both into the guard's log (`guard.log` in the state
folder), timed from the start of its own start-up (the process was already
running and Qt loaded by then: the guard's "started" line before it gives
the whole):

- `bars built <n> ms after the start began`: the layout read, the theme
  and fonts in, every bar's QML made and shown;
- `first frame drawn <n> ms after the start began`: the first bar's first
  frame on screen (or `no bar drew a frame (all hidden?)` after a second,
  when a mode or a full-screen app hides every bar);
- `every service in use answers: <k> service(s), <n> ms after the
  registry began`: every provider the bars asked for answers - the
  window list, the tray, the volume are in.

The whole start in one line, logged at the first frame and again when the
services answer (`core/host/startuptimeline.h`): `startup: before main
<n> ms; main 0, application +<n>, host +<n>, plugins +<n>, layout +<n>,
theme +<n>, engine +<n>, bars +<n>, first frame +<n> = <n> ms` (then
`providers started` and `services answer`). "Before main" is the time
the process ran before `main()` - Windows' record of its creation
(`GetProcessTimes`), on Linux `/proc/self/stat`: loading the program and
Qt's libraries, which the host's own clock cannot see. `ushellnt msg
startup` answers the same as JSON (`{"beforeMainMs", "complete",
"phases": [{"phase", "ms", "step"}]}`, for a problem report), `ushellnt
msg startup line` the one line. Each phase is marked once: a reload does
not move it.

What waits for the first frame, so the bars do not wait for it: the OSD's
window and QML, the Store's
package catalogue (WinRT, read for an update ready
to install), the provider processes the bars asked for, and (a few
seconds later) the official plugins' QML
compiled ahead (below). What never happens at the start: a panel (each is made when it
is opened, `tst_startup`), a popover's window, the welcome before 1.5 s.
What is made when first wanted: a widget's card (a `Popover` given as
`content`) on its first opening - or, left alone, about six seconds after
its widget is on a bar, at low priority (`Loader.asynchronous`), so even a
first opening is instant; the bar's settings card, a slot's widget
settings and its catalogue on their first opening only (edit mode); the
edit toolbar, a window of its own per bar, when edit mode first starts
(`cardsMadeWhenWanted`, `cardsPrewarmed`). Still made with their widget:
the volume's, the tray's, the window list's and the workspace rename
cards, whose code outside the card reaches into it. The bar's layer for
its right-click menu and its keyboard stays with the bar: it is a tap
handler and a few bindings, its menu is made per opening.
Providers are never waited for: the bars draw with their calm "not
available" look and fill in (`tst_startup` makes the mock provider answer
seconds late). Those a bar asks for while it is made start once the first
frame is out, in the order they were asked for, 100 ms apart
(`ServiceRegistry::holdStarts`; `USHELLNT_PROVIDER_START_GAP_MS` changes
the gap): ten processes loading Qt at the same moment would compete with
the bars' own QML for the processor, on a four-core laptop most of all.
One asked for later (a panel opened, a card's service) starts at once; one
nobody asks for never starts (`tst_startup2`).

Measured as the rest of this page: a fresh start (sign out and in, or
`ushellnt msg quit` and the guard started again) after the machine
settled, five times, the median; a first start ever (the plugins' QML not
compiled yet: Qt's `qmlcache` folder in the shell's cache folder emptied)
said apart, as "first start".

### The plugins' QML, compiled ahead

The core's own QML is compiled when the shell is built (qmlcachegen, in
the program). The official plugins' QML is not: a plugin is a folder on
disk with its manifest, loaded by its file URL, and that path is how the
core tells one plugin from another (`core/host/caller.h`, the URL gate).
Qt compiles such a file the first time it is used and keeps the result in
its disk cache (`qmlcache` in the shell's cache folder - writable in the
Store's package too, whose install folder is read-only), so the cost is
paid once per file after an install or an update: the first opening of
the Control Center, the task manager, a widget added in edit mode
stutters.

`USHELLNT_PRECOMPILE_PLUGINS` (CMake; on for Release builds and packages)
has the shell compile them in the background instead
(`core/host/qmlprewarm.h`): once the bars drew, after three seconds, one
file at a time with a pause between, every official panel, then widget,
then bar the layout does not show already. Only compiled - no object is
made, no code of a plugin runs - so who a plugin is stays as it was; a
third party's plugin is never compiled ahead. A reload stops it (the
engine's cache is cleared). `USHELLNT_QML_PREWARM=0` turns it off for a
run, `=1` on. The log (`ushellnt.prewarm`) says how many files were
compiled and which would not compile.

Weighed and left (2026-12):

- **Cache files shipped beside the QML** (qmlcachegen's `.qmlc` next to
  each file): Qt 6 does not look beside the file - its disk cache lives in
  the cache folder, named after the file's full path, which is the user's
  and the package version's (`WindowsApps\<name>_<version>_...`). Nothing
  an install step could write there: the Store's package has none.
- **Each official plugin a compiled QML module** (`qt_add_qml_module`, in
  the program or a library, loaded through an import): the fastest, with
  ahead-of-time compiled bindings, but the plugin's code then runs from
  `qrc:/` instead of its folder, so every check of who calls (the stack's
  frames, the context walk, the URL gate, the watchdog's "which plugin ran
  too long") would need a second, mapped spelling for 60 plugins - a
  larger change to the part that keeps plugins apart than the stutter is
  worth. Worth looking at again with measurements (below).

What to measure in the VM: with Qt's `qmlcache` folder emptied, the time
to open the Control Center and the task manager the first time, with
`USHELLNT_QML_PREWARM=0` and with it on (after the log says "compiled
ahead"); the CPU while it compiles (it should stay under one core and end
within a minute); and that a second start compiles nothing new (the files
come from the disk cache: the log's count is the same, the time near
zero).

## On a low-end machine

The budget is checked where it is tightest: an older four-core laptop with
integrated graphics and 8 GB, one screen at 100 % and, if it has one, a
second at 150 %. Same script, same method, and also with a full-screen
video playing (the bars hidden, `docs/test-matrix.md`) and right after
waking from sleep (`ushellnt msg resync` is what waking does, to repeat it
by hand). The budget - targets to check, not claims - is
[perf/budget.json](../perf/budget.json), checked per run by
`compare-measurements.py --budget`:

- every menu opens in under 100 ms once warm and under 400 ms the first
  time (`tst_menus`, run on that machine, without `USHELLNT_SPEED_SLACK` or
  `USHELLNT_TEST_SLOW`, either of which widens the budgets);
- at rest, the CPU mean stays under 0.5 % of the machine and the 95th
  percentile under 2 %;
- memory does not grow at rest: over a run of 20 minutes or more
  (`-Minutes 60` for the check) the last ten minutes' median of the
  private bytes is within 5 % of the first ten's;
- the memory budget itself is set from the first measured run, not before
  (the file says "to be set" until then).

## Results

Not measured yet. The first numbers come from a real machine (not the
development VM, whose CPU and graphics are emulated), measured as "How we
measure" says, and go here with the JSON and CSV files they came from and
the machine line the script writes under its table. Nothing below is a
number until then.

Machine: not measured yet (CPU, cores, RAM, Windows build, displays and
scale, power plan - from the result files).

| Shell | Version | Layout | Working set MB (median / p95) | Private working set MB (median) | Private bytes MB (median) | CPU % at rest (median / p95) | Handles / GDI / USER | Wake-ups per s (median) | Files |
|---|---|---|---|---|---|---|---|---|---|
| µShellNT | - | default layout | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | - |
| Windows taskbar (`explorer.exe`, not like for like) | - | Windows' own | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | - |
| Another shell, by the program names measured | - | its own | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | not measured yet | - |

Menu open times: `tst_menus` holds every menu under 100 ms (the median of
five opens after the first) and the first, cold open under 400 ms; the
measured times go here too, from the same machine, as `menus.json` gives
them (`USHELLNT_TEST_NUMBERS=<folder>`):

```
ctest --test-dir <build> -R "^menus$" --output-on-failure
```

with `USHELLNT_TEST_NUMBERS` set in the environment. A run with
`USHELLNT_SPEED_SLACK` or `USHELLNT_TEST_SLOW` (a slow or loaded machine, the VM) records its
factor in the file and is never a published number.

| Menu | Warm median ms | Cold ms | Machine |
|---|---|---|---|
| bar menu, app menu, window list, popovers, Start, palette, Control Center | not measured yet | not measured yet | - |
