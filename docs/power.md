# Power: what wakes the shell up

A shell runs all day, often on a laptop's battery. At rest - nothing on the
screen changes - it should cost close to nothing: no timer firing faster
than what it shows changes, nothing at all while nobody sees the screen, and
less still on battery.

## The rules

1. **For the eye, only while seen.** A timer whose output only shows
   something runs while that is visible (its bar shown, its card open) and
   while someone can see the screen: not with the session locked or
   disconnected or the displays dark (`Shell.unseen`, `SystemEvents::unseen`).
   When the user is back it reads the time or the value once at once.
2. **Aligned, not free-running.** The clock wakes on the next minute (on the
   next second only when seconds are shown) with a one-shot timer that
   restarts itself; a countdown likewise.
3. **Meters at 1 s or slower, only while asked.** Sampling providers take
   `setInterest`: nobody asked, or nobody sees the screen, and they stop.
4. **On battery, half as often.** On battery, or with battery saver /
   energy saver on (`Shell.powerSaving`, `SystemEvents::powerSaving`,
   `UShellNT::Pace::saving()`), polling intervals double and endless
   animations that only decorate stop.
5. **Only what changed crosses the pipe.** A provider's property set to the
   value it has sends nothing (the generated setters compare); list rows
   are written in place and only when they differ
   (`ushellnt/modelrows.h`); bursts of events are coalesced into one
   publish.
6. **Endless animations stop when not visible:** `running: … && visible &&
   !Shell.unseen`, and `&& !Shell.powerSaving` when they only decorate.

`tests/tst_idle.cpp` holds the default layout to this at rest (no QML timer
repeating, no animation running, one allowed C++ timer off Windows), and
checks the clock, a locked session and power saving.
`tests/tst_power.cpp` checks the pace helper, change-only rows and the
counter below.

## Seeing it

With `USHELLNT_DEBUG=1` the shell and every provider process count their
timer events per source and the frames each Qt Quick window draws, and once
a minute log the busiest under `ushellnt.wakeups`:

    shell wakeups/min: 64
       60 Host/QTimer 1000ms
        4 QUnifiedTimer

A QTimer counts under its owner's class and interval; Qt's animation driver
(`QUnifiedTimer`, `QAnimationTimer`) runs while a QML Timer or an animation
does; `frames …` lines are a window drawing. Off, nothing is installed.

The same switch logs, once an hour under `ushellnt.leakwatch`, what each
process holds (core/common/leakwatch.h): its GDI and USER objects and their
peak, its kernel handles, the QObjects under the application, and in the
shell the objects under each bar. In the shell the counts take in the QML
item tree too (a list's delegates are child items, not QObject children,
on Qt 6.8), each object once. The shell runs for weeks: a number that
only goes up is a leak.

    shell resources: gdi 412 (peak 430) user 220 (peak 236) handles 611 qobjects 9120
       surfaces: ushellnt.dock@left 2140 objects; ushellnt.menubar@left 880 objects

## Every periodic source

"Paced" means `UShellNT::pace()`: doubled on battery, the work skipped and
the timer slowed (four times the base, at most 5 s) while nobody sees the
session.

### Shell process

| Source | Interval | Runs when |
|---|---|---|
| Taskbar kept hidden (`Host`) | 1 s | the layout replaces the taskbar; stopped while unseen, once at once when seen again |
| Auto-hide edge (`AutoHide`) | 100 ms | only over a full-screen app with auto-hide on |
| Trial bar | 1 s | only while a change is on trial |
| Kiosk | 3 s | only in kiosk mode |
| Provider heartbeat (`ServiceRegistry`, per provider) | 3 s (was 300 ms) | a provider runs; an ended one is noticed at once by its pipe |
| Install job | 250 ms | only while a plugin installs |
| Watchdog | its own thread | always; forgives sleep and a wake grace |
| Clock (`Clock.qml`) | one-shot to the next minute (second) | not while unseen |
| Clock's calendars | 30 min, 60 on battery | with calendars |
| Next meeting countdown | one-shot to the next minute | with calendars, not while unseen |
| Next meeting's calendars | 15 min, 30 on battery | with calendars |
| Weather | 15 min, 30 on battery | with a place |
| Script widget | the user's interval, doubled on battery | with a command, not while unseen |
| Now playing position | 1 s | playing, shown, seen |
| Mode pill | 1 s | a timed mode, seen |
| Machine (uptime) | 60 s | seen |
| App button strip | 400 ms | while its strip is open |
| Indeterminate progress slide | animation | shown, seen, not on battery |
| Tray icon blinking | animation | an icon blinks, seen |

### Providers

| Provider | Interval | Runs when |
|---|---|---|
| sysstats (CPU, memory, network) | 1 s; 2 s on battery; 5 s in game mode; disks every 10th | only with interest; none while away |
| processes | 2 s; 4 s on battery | only while the list is asked for; none while away |
| keyboard (Caps Lock, layout) | 300 ms, paced | always (no event for Caps Lock) |
| privacy (camera, microphone in use) | 2 s, paced | always |
| win.tray (stay first, end blinking) | 1 s, paced | always |
| audio (app sessions, microphone) | 1 s, paced | always; endpoints by event |
| win.windows (titles some apps never announce) | 2 s, paced | always; events refresh at once |
| workspaces (Windows' desktops) | 1.5 s, paced | always; the registry's event reads at once |
| brightness (laptop panel; DDC/CI every 6th) | 5 s, paced | Windows |
| power (battery figures) | 10 s, paced | always |
| office (printers, mapped drives) | 15 s, paced | always |
| aiusage (logs; a keyed service's API at most every 15 min) | 5 min, paced | while a widget uses it; no API request on battery unless the card asks |
| machine | 60 s | always |
| security | 10 min; updates every 4 h | always |
| notifications | 60 s safety net with events, 5 s without | always |
| timeuse | 5 s look, 60 s write | only while it records (off by default) |
| every provider process: is the shell still there | 5 s | always |

A new periodic source belongs in this table, with its reason.
