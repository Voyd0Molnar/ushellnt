# core/

The small core of µShellNT, per [ARCHITECTURE.md](../ARCHITECTURE.md).
Anything that can be a plugin does not belong here.

| Folder | What | State |
|---|---|---|
| `host/` | `ushellnt` — plugin discovery and validation, layout, surfaces, AppBar, QML module `UShellNT` (`Shell`, `WidgetSlot`) | 0.1 skeleton |
| `theme/` | QML module `UShellNT.Theme` — `Theme` tokens, `GlassSurface`, `Capsule`, `Popover`, `Glow`, `TextHalo` | 0.3 |
| `provider-host/` | `ushellnt-provider` — runs one native provider plugin out of process | 0.1 |
| `common/` | code the host, guard and provider host share: crash log, taskbar, state files | 0.1 |
| `guard/` | `ushellnt-guard` — restores the taskbar, restarts the host, safe mode | 0.1 |

## What works (0.1 skeleton, 2026-11-28)

- Plugins are found in the plugin folders and checked (format, id, kind,
  core API range, entry files inside the plugin folder, platform, duplicate
  ids). Rejected plugins are logged with the reason.
- The layout (`layout.json` in the user's config folder, or the built-in
  default) places surface plugins on screen edges — one instance per screen
  — and widget instances in their slots, with settings defaults filled in
  from the manifest.
- A widget that cannot load shows as an error tile; the surface stays.
- The theme plugin's `tokens.json` drives `Theme`; light/dark follows the
  system. A colour scheme (`"colors"` in the layout, `--colors`) lays a JSON
  palette over it - six built in (`core/theme/colors`), your own in
  `<config>/colors`, or any KDE Plasma `.colors` scheme (converted on
  load; on Linux found by name in Plasma's own folders) - and a scheme
  file on disk applies again when saved.
  The panels and the Qt controls (menus, fields, dialogs: light/dark and
  accent) use the scheme too. Checked in the Windows VM 2026-12-03 with
  Catppuccin Mocha (dock, menus, task manager); the live reload
  of a scheme file is tested on Linux only.
- On Windows (checked in a Windows 11 VM, Qt 6.8.3, MSVC 2022) the dock is
  an AppBar: maximised windows stop above it; closing the host (also with a
  plain `taskkill`) removes it and gives the space back.
- **Services**: `Services.get("sysstats", 1, ["cpu", "memory"])` in QML.
  The registry picks the provider, starts it in `ushellnt-provider` on the
  first request, hands QML the replica's properties plus `available`, passes
  the widget's interest on, and restarts a crashed provider (1, 2, 4 … 60 s;
  disabled after 5 crashes in 10 minutes). First provider: `ushellnt.sysstats`
  (CPU, memory, network, disks); first widget using it: `ushellnt.widget.sysmon`.
- **Apps widget** (`ushellnt.widget.apps`) with the `ushellnt.win.windows`
  provider (`windows/1`): Start, and the open windows with their apps' icons
  (Store apps by AUMID). Dock style: one icon per app, dots per window;
  click brings it up, again minimises it, an app with several windows
  cycles through them; middle click opens a new window. Taskbar style: one
  button per window with its title and a line under it, pins without
  windows as icons, a pinned app's windows in its pin's place (as on the
  Windows taskbar); windows of one app combined never, when they do not
  fit, or always - a combined button shows how many and lists them on a
  click (bring one up, close one); titles off for all or per app (right
  click) - all off is the icons-only taskbar, still a button per window;
  a window asking for attention flashes its button. On a vertical
  bar no titles (the dock's thickness), the tooltip has them. Buttons are
  dragged to a new place: pins move (apps/1), a running app dropped among
  the pins is pinned, running apps keep the new order. Windows from this
  monitor only or from all. Checked in the Windows VM 2026-12-03 (8/8
  tests there): titles, Explorer's two windows in its pin's place, a
  dragged pin (Edge to the front and back), combined "Windows Explorer 2" /
  "Terminal 2" and the list that brings one up, icons only. A drag leaves
  the dock focused, so no button is active until the next click (as on the
  Windows taskbar). Not checked there: the flashing button.
- **Menu bar** (`ushellnt.menubar`): a slim glass strip on the top edge
  (26/30/36 px, or floating: rounded, off the edge) with start, center and
  end slots; its widgets get `compact: true` (the clock on one line, the
  apps' icons at 18 px). With the dock at the bottom of the same screen
  both reserve their edge. Checked in the Windows VM 2026-12-03: both bars,
  windows kept off both, the volume popover below the menu bar.
- **Popovers** (`Popover` in `UShellNT.Theme`): a card in its own window,
  `openNear(item)` places it away from the nearest screen edge - above a
  dock at the bottom, below the menu bar, beside a vertical bar - and keeps
  it on the screen. Volume, tray and the taskbar's window list use it.
- **Gloss** (`ushellnt.theme.gloss`): besides its tinted glass and gloss,
  `glass.glow` (the `Glow` light under the pointer on the apps' buttons),
  `glass.reflection` (a lit band along a bar's lower edge) and
  `shapes.startButton: "orb"` (a round glossy Start). High contrast turns
  glow and reflection off.
- **Deckle, Jig, Tallow** (`ushellnt.theme.deckle`, `.jig`, `.tallow`, with
  colour schemes and presets of the same names): Deckle and Jig are solid
  (blur, gloss and reflection 0, their surface opaque at the theme's own
  tint); Jig keeps its text at 7:1 and draws the keyboard focus
  `metrics.focusWidth` wide (3; the default 2); Tallow keeps blue below red
  in every colour it is seen in. All three take the wallpaper's hue through
  "tinting" and keep their text (tst_glass `newLooks`).
- **Now Playing** (`ushellnt.widget.nowplaying`, `media/1`): cover, title
  and artist (one line in the menu bar), play / pause, a progress line; a
  click opens the card - big cover, seek bar with the times, previous /
  play / next, the other players to switch to; a middle click plays or
  pauses. No room taken when nothing plays (unless "showIdle"). The
  position is the provider's position plus the time since its stamp, so
  nothing ticks across the process boundary. Providers:
  `ushellnt.linux.mpris` (every MPRIS player on the session bus; the
  picked one, else the playing one, else the last that played; position
  read on Seeked and on every change of song or state; file: covers) and
  `ushellnt.win.media` (Windows' media sessions, GSMTC, through C++/WinRT
  on a worker thread in the multithreaded apartment; covers saved as PNG
  in the cache by their content; app names from the AUMID).
- **Net gate** (`NetGate`, the QML engine's network factory): HTTPS only,
  and only to hosts some installed plugin names in `permissions.network`
  ("*.example.com" for subdomains); anything else fails before a DNS lookup
  and is logged once per host. `USHELLNT_NET_ALLOW` lets test servers on
  127.0.0.1 through.
- **Tray on Linux** (`ushellnt.linux.sni`, `tray/1` from StatusNotifierItem
  on the session bus - KDE's protocol, also libappindicator's, Electron's,
  Qt's and GTK's): with the desktop's own watcher (Plasma) it registers as
  a host and reads the list; without one it becomes
  org.kde.StatusNotifierWatcher itself. Each item is read with GetAll and
  again on its New* signals; its pixels (ARGB32, network order) become a
  PNG in the cache, else its icon name is looked up (its own theme path,
  the icon themes, /usr/share/pixmaps). Left / middle / right click and the
  wheel call Activate (ContextMenu for menu-only items) /
  SecondaryActivate / ContextMenu / Scroll; NeedsAttention blinks, Passive
  hides; HTML in tooltips is dropped. Not yet: dbusmenu menus for apps that
  have no ContextMenu of their own.
- **Search** (`ushellnt.panel.palette` - it was the command palette, and is
  still called so in layouts and scripts; a frameless panel that closes
  when it loses the focus). Alt+Space on Windows (docs/shortcuts.md: its
  spare key, and how to change it), the lens on the bar
  (`ushellnt.widget.activeapp`, `showSearch`; the dock's apps widget has
  one too, off by default), the Start button when the user chose so
  (`Shell.startPressed`), `ushellnt msg palette`. Type, pick, Enter. One
  best result, then groups that never change places: installed apps
  (apps/1), open windows (windows/1), files (files/1:
  `ushellnt.win.files` asks Windows' index, names only), pages of Windows'
  Settings, remote hosts (remotes/1), panels and the shell's commands
  through `Shell.command` - the same as `ushellnt msg`: edit the bars,
  undo, colour schemes (`schemes`: built in, the user's, KDE's), themes
  (`themes`), a problem report, reload; last the web (`Shell.searchWeb`,
  core/host/websearch.h: the user's own browser, on Enter only). A first
  sign narrows it: `?` files, `=` sums, `>` commands. Files come a moment
  later and never take the first place, nor move the choice. Beside the
  chosen result its actions (Tab), at the end of the text → a file's
  preview. Its switches (Settings, "Start & search") are in the state dir,
  `<state>/search.ini`: `startButton`, `files`, `recent`, `web`.
  Letters in order rank it (start, word starts and runs first), those that
  matched are bold; what the user picks often and lately counts
  too ("frecency", `rank.js`: each use fades smoothly, half after 30 days,
  never below 5 %), and with nothing typed it shows what was used last. The uses are
  kept in the state dir (`<state>/palette.ini`) and stay small: what was
  not picked for 180 days is forgotten, past 1000 uses together all of
  them age (x 0.9, under 1 goes) so a new habit overtakes an old one, and
  at most 250 are remembered. Nothing is worked out on open beyond the
  list it already had: ranking is a pass over it as the user types.
  **Command plugins** (kind `command`, an `entry.qml` whose root is a
  `QtObject`) add entries: `commands`, a list of `{ id, title, subtitle,
  keywords, iconUrl }` with either `run` (a function) or `job` (`{ program,
  arguments }` or `{ script }`, `elevated` to ask first), and if they like
  `search(query)` for entries made from what is typed (quick and local;
  they match whatever their letters). They are made once, just after the
  search, so no open waits for them. `ushellnt.command.system` is the
  official one: free space on the drives, flushing the DNS cache.
  A `job` is a **background job**: the search hides at once, the core
  runs it (`Shell.startJob`, the `processes` permission of the plugin it
  is for; at most 8 at once, refused in kiosk mode) and its end is one of
  the shell's own notifications - "done" with its last line of output,
  "failed" with the exit code and the last line. A running job shows in
  the search as "Stop: ..." even with nothing typed; `ushellnt msg jobs
  [stop <id>]` lists and stops them. `{ timer: <seconds> }` is a job that
  runs nothing (no permission, at most 8 more, a day at most): only the
  notification at its end, at its hour also after a sleep. A global key on
  Linux is the desktop's own shortcut running `ushellnt msg palette`.
  Its window is kept between uses (`"keep"` in the manifest's `panel`):
  closing hides it, the next open shows it again at once, emptied and
  with its list rebuilt (`reopened()`); while hidden it does not rebuild.
  A QML reload (`msg reload`) drops a kept window - a hidden one at once,
  an open one when it closes - so the next open runs the new QML.
  Checked in the Windows VM (2026-12-03): the key opens it over another
  app's window and typing goes straight into it.
- **Notifications of the shell's own** (`Notices`, "Notify" in
  ARCHITECTURE.md): a themed card in the top right corner of the screen
  under the pointer for six seconds - a background job that ended,
  `Shell.notify(title, body, kind)` from QML, `ushellnt msg notify <title>
  [<text>]` from a script. Drawn by the shell, so it needs no package
  identity and none of Windows' toasts; it never takes the focus and a
  click puts it away. A new one replaces the one showing; the last 30 are
  kept in memory (`Shell.notices()`). In cinema, game and presentation
  mode they are only kept, not shown. With shell sounds on: "complete",
  "dialog-warning", "dialog-error" or "message-new-instant" (Sounds), one
  per second at most. An offer (`Notices::offer`) is
  the same card with buttons (the first in the accent colour); it says
  which one was clicked, or that it went away unanswered, and stays at
  least 15 s.
- **Store updates while the shell runs** (`PackageUpdate`,
  core/host/packageupdate.h, the Store edition from its package only): when
  Windows says the Store staged an update (`PackageCatalog`
  `PackageStaging`), an offer once per version, "An update is ready" -
  Restart now / Later; nothing is ever closed by force. Restart now, or
  with the layout's `"updateWhenLocked"` (on unless false, never in kiosk
  mode) the session locked for two minutes: `update.json` in the state
  folder notes the version, the providers are ended (`ServiceRegistry::
  endAll`), the host exits with 74 (`ShellState::kExitUpdate`) and the
  guard asks the Store to install (core/guard/storeupdate.h); Windows
  restarts the guard from the new version. The next start compares the
  version with `version.json`: "Updated to X.Y.Z" once (What's new opens
  the Store's page when the Store id is known), or, when the update was
  asked for and nothing changed, that Windows installs it after the next
  sign-out. No update code at all in the GitHub edition. Tests:
  `USHELLNT_UPDATE_LOCKED_MS`, `USHELLNT_UPDATE_FAKE_STAGED=<version>`
  (a manual check without the Store), `USHELLNT_STORE_UPDATE_FAKE`
  (the guard: installing, nothing, failed).
- **Progress next to Explorer's taskbar** (layout `"progressNextToExplorer":
  true`, off by default; `Shell.progressNextToExplorer`,
  `setProgressNextToExplorer`, one undo step, refused while locked): apps
  send their progress and badges to one receiver. Off, while Explorer's
  taskbar shows that is Explorer's, and our buttons have none. On, the
  windows provider (windows/1.5) stays the receiver and passes each call on
  to Explorer's taskbar, so both show them. The core hands the switch to
  every provider whose interface has the slot
  (`ServiceRegistry::setProviderSwitch`), again after each reconnect.
  The Store edition has no such switch, and none is possible there: the
  calls go to whichever window the first `Shell_TrayWnd`'s `TaskbandHWND`
  names, so seeing them while Explorer's taskbar shows means taking them
  from Explorer. No public API lets another program watch a copy
  (`ITaskbarList3` has no listener; global hooks and DLL injection are
  out), so in the Store edition apps' progress shows on our buttons only
  while we replace the taskbar.
- **The shell's own work** (`ShellWork`, `Shell.work`): the background
  jobs, an unpacking (InstallJob) and any other long work that reports
  itself (`ShellWork::begin` / `progress` / `end`) put together as
  `{ busy, count, title, progress }`. The apps widget draws it on its
  Start button the way an app's progress is drawn on the app's button
  (the one furthest from done leads; "working" when none can say how
  far), and screen readers hear it in the button's description. Without
  a Start button (Linux, `"showStart": false`) a button of its own
  shows while something runs; a click opens the palette, which lists the
  jobs and stops them.
- **Brightness** (`brightness/1`, provider `ushellnt.brightness`, widget
  `ushellnt.widget.brightness`): a drawn sun whose rays grow with the
  level, the wheel turns this screen's display up and down (notches add
  up), a click shows a slider for every display; no room taken when
  nothing can be dimmed. Windows: external monitors over DDC/CI (dxva2)
  and a laptop's panel through WMI (`WmiMonitorBrightness` /
  `WmiSetBrightness`), on a worker thread, every 5 s. Linux:
  `/sys/class/backlight`, set through logind's `SetBrightness` (no root),
  never below 1 % so a panel cannot go black; `USHELLNT_BACKLIGHT` points
  at a made-up folder for tests and the files are then written directly.
- **Network** (`network/1`, provider `ushellnt.win.network`, widget
  `ushellnt.widget.network`, in the default layout next to the volume):
  four rising bars for Wi-Fi and mobile (filled as the signal), a small
  screen for a wired connection, struck through without one, a "!" when it
  reaches only the local network or a sign-in page; the tooltip names the
  network and says when it is metered. A click opens the quick settings:
  the connection, the Wi-Fi and Bluetooth switches, the Wi-Fi networks in
  reach (scanned only while the card is open, again every 20 s, five
  minutes at most), Connect / Disconnect, links to Windows' network,
  Bluetooth and Wi-Fi pages. A network Windows has a profile for is joined
  at once, an open one after a warning ("Connect anyway"); a secured new
  one opens Windows' own list (`ms-availablenetworks:`) - the shell never
  asks for a key. Windows: `NetworkInformation` on its
  `NetworkStatusChanged` (the bar's name is the connection profile's, so
  nothing at sign-in counts as location), the Native Wifi API for the
  list, joining and its notifications, `Windows.Devices.Radios` for the
  switches (the Store's `radios` capability); on Windows 11 24H2 the
  networks' names need the location permission (the `location` capability;
  the card links to its settings when it is off). Nothing polls. No
  provider on Linux yet: the widget takes no room there. Hermetic test
  runs never scan, join, leave or switch a radio. Tests: `network-widget`
  (the mock `tests/plugins/test.network`).
- **Fonts** (the layout's `"fonts": { "ui", "mono" }` over the theme's
  tokens; `Shell.setFont` / `ushellnt msg font ui|mono <family|theme>`,
  kept in the layout and undoable; the panel `ushellnt.panel.fonts`): every
  installed family, or only the fixed-pitch ones, filtered as you type, a
  preview at three sizes with Polish letters and a code line, "Use for the
  interface" / "Use for code" / back to the theme's. Inter (variable,
  "Inter Variable") and Symbols Nerd Font come with the shell
  (`assets/fonts`, both SIL OFL 1.1, their licences beside them; staged in
  `bin/fonts`): the Store's package shares them with every app while it
  is installed (`uap4:SharedFonts` in the manifest), and the shell loads
  them itself at start (`Fonts::loadBundled`, so a build folder works the
  same), with Symbols Nerd Font as the fallback for icon glyphs (Qt 6.8's
  application fallback families). The panel marks them "comes with
  µShellNT". The Store's build installs no font files into Windows: from
  its package those writes stay inside the package - a font the user
  installs in Windows shows up in the panel anyway. The GitHub edition
  (core/common/edition.h, "fonts-install") has "Install in Windows" in
  the panel (`Shell.installBundledFonts`, `Fonts::installBundled`): the
  two files copied into %LOCALAPPDATA%\Microsoft\Windows\Fonts with
  their HKCU Fonts values, AddFontResource and WM_FONTCHANGE, as Windows'
  own per-user Install; "Remove from Windows" takes out the files it
  copied and puts back a value it replaced (`<state>/fonts-installed.json`).
  `USHELLNT_FONTS_DRYRUN` names a folder standing for Windows (tests). Checked in
  the Windows VM 2026-12-03 (before the change): the panel lists
  Windows' fonts, "Use for the interface" turned the bars' text to Inter
  at once and "Theme's fonts" back. (The offscreen platform lists no
  system fonts on Windows, so the font tests skip there after checking
  the bundled ones.)
- **Get apps** (`ushellnt.panel.getapps`, `ushellnt msg panel
  ushellnt.panel.getapps`): winget, simply - search (`winget search
  --source winget`), pick an app to read its publisher, description,
  homepage and licence (`winget show`), Install with winget's progress
  line. Only the winget source; when winget asks for a source's terms the
  panel says so and opens a terminal for the user to answer - the shell
  never accepts them. Installing passes `--accept-package-agreements`
  because the user pressed Install next to the app's licence. winget has no
  JSON for search / show: `winget.js` reads the text (column starts from
  the header above the dashes, so any language; the spinner's carriage
  returns dropped; ids cut with "…" left out). On Linux it says to use the distribution's software
  centre. (2026-12-11) What is installed is read once per open (`winget
  list --source winget`, at the first search or pick, again after an
  install or update): results say "Installed" or "Update: <version>", and
  the button becomes Open (the app found by name in `Get-StartApps`) or
  "Update to <version>" (`winget upgrade --id … --exact`). Categories
  (Browsers, Communication, Development, Games, Graphics, Media, Office,
  Security, Utilities): a start page of well-known winget ids per category
  before any search, and a filter on the results; an app's category comes
  from the tags in its manifest (`winget show`, learned for the session),
  else from words in its name and id, through a local word table in
  `winget.js`. Icons: the installed app's own; without one a letter tile
  in the theme's accent. winget carries no pictures or screenshots, and the panel
  fetches nothing from publishers' sites (the shell goes nowhere online
  unasked), so there are no screenshots. Tests run the panel against a
  made-up winget (`root.winget`, a script answering from files).
  Checked in the Windows VM 2026-12-03 with the real winget: "7zip" found
  9 apps (no terms asked for the winget source), 7-Zip's card showed Igor
  Pavlov, the description, the homepage and LGPL-2.1 with its link next to
  Install (not pressed: installing is the user's yes to that licence).
- **Script widget** (`ushellnt.widget.script`, `processes` permission):
  a command's output, again every "interval" seconds, through the core's
  `Command` (PowerShell on Windows, sh elsewhere; every run logged). Plain
  text (the first line; the rest in the tooltip) or Waybar-style JSON
  (`text`, `tooltip`, `class` warning / critical colours it, `percentage`
  draws a bar). A click runs "onClick", then the command again; runs never
  overlap and are stopped after 30 s; a failure shows "!" with the exit
  code and output in the tooltip.
- **`ushellnt msg …`** (`Control`): the running shell answers scripts,
  hotkey tools and Stream Decks on a local socket (a named pipe on Windows)
  only the same user can open; one JSON line each way. Commands: `ping`,
  `version`, `edit [on|off|toggle]`, `undo`, `redo`,
  `panel <id> [open|close|toggle]`, `colors [<scheme>|theme]`,
  `theme [<id>]`, `reload` (the layout file again - mostly not needed:
  the layout file is watched (`LayoutEditor::setWatching`), and a change
  another program makes - a text editor, a sync tool - is read 400 ms
  after it settles: the bars follow, undo starts again, one notice "Layout
  reloaded from the file"; our own writes are told apart by their digest;
  a file half written is left alone, it and its last good copy, until the
  next change; a write of ours held back for a burst gives way to it; the
  lock does not stop it (it keeps the bars' own editing away, not the
  user's editor), kiosk mode does, safe mode watches nothing), `widgets` (every
  instance: surface, slot, id, plugin), `start`, `quit`, `restart`
  (`Host::leave`, the same way out as "Quit µShellNT" / "Restart µShellNT"
  in Start's right-click menu and the Control Center's footer: exit code 0
  and the guard ends, or 75 and the guard starts the shell again; neither
  in kiosk mode). Exit code 0 done,
  1 failed, 2 not running. The client is `ushellnt-msg`; on Linux
  `ushellnt msg` also works, and on Windows the client is copied next to
  the GUI `ushellnt.exe` as `ushellnt.com`, which a command prompt runs
  first - so `ushellnt msg edit` prints its answer and sets the exit code
  there too. `USHELLNT_CONTROL` names another socket (tests). Checked in
  the Windows VM: `ushellnt msg ping` / `colors nord` / `widgets` / an
  unknown command from cmd, through ushellnt.com.
- **Mixer and devices** (`audio/1.1`, the first minor version: the
  provider publishes 1.0 and 1.1, the registry hands a widget the highest
  both know): the volume popover lists the output devices to switch when
  there are several, and every app playing sound with its own slider and
  mute. Linux: `pactl` sinks and sink inputs (set-default-sink,
  set-sink-input-volume / -mute). Windows: the devices from
  `EnumAudioEndpoints`, the default switched with the undocumented
  `IPolicyConfig` (as the Sound panel, EarTrumpet and SoundSwitch do -
  stable since Vista) for every role, the apps from the default device's
  audio sessions (`IAudioSessionManager2`, read once a second; names from
  the exe, "System sounds", icons from the shell). The rows go by index, so
  a new list does not drop a slider being dragged. Checked in the Windows
  VM 2026-12-03: "System sounds" and Media Player (named and with its icon
  from its AUMID) with their own sliders, a change goes to Core Audio and
  back; the VM has one output device, so switching was not tried there.
- **Calendar** (a click on the clock): the month with weeks starting as
  the regional settings say (or "weekStart"), ISO week numbers if asked,
  today in the accent, a dot under days with events; the picked day's
  events below (time or "All day", place). Events from iCalendar
  addresses in the clock's "calendars" setting - Google's, Outlook's and
  iCloud's "secret address" (their hosts are in the manifest, the net gate
  holds it to them), read every 30 minutes. `ical.js` reads VEVENTs:
  folded lines, escapes, all-day, UTC and floating times, TZID times in
  their zone (IANA ids, Windows' names and vendor-prefixed ids through
  `Shell.zoneOffset` - core/host/timezones.h, QML has no time zone
  database; otherwise the file's VTIMEZONE; otherwise local time, logged),
  repeats worked out in the event's own zone, DURATION, RRULE (daily, weekly
  with BYDAY, monthly by day or "last Friday", yearly; INTERVAL, COUNT -
  counted without stepping where it can, so an old rule still reaches
  today - UNTIL), EXDATE, RECURRENCE-ID, cancelled events, alarms ignored.
  Not yet: OAuth sign-in (Google / Microsoft accounts), local .ics files
  (QML may not read files outside its folder). Checked in the Windows VM 2026-12-03:
  the card opens from the clock, weeks start on Sunday as the VM's en-US
  regional settings say (Monday on the Polish Linux desktop); no real
  calendar account was used.
- **Weather** (`ushellnt.widget.weather`, Open-Meteo, no account or key):
  a drawn symbol and the temperature on the bar; the card has now (feels
  like, wind, humidity), the next 8 hours and 5 days. The city is looked up
  once with Open-Meteo's geocoding and kept (`Shell.state`), or given as
  latitude / longitude; every 15 minutes; when the network fails the last
  forecast stays, marked old.
- **Accent colour** (the layout's `"accent"`): "theme" (default),
  "system" (Windows' accent, `DWM\AccentColor`; the desktop's palette
  elsewhere), "wallpaper" (`Accent::fromImage`: the strongest vivid hue of
  the wallpaper - `SPI_GETDESKWALLPAPER` - grey, black and white not
  counting, made mid-bright and saturated; read again when the file
  changes, which Windows announces with WM_SETTINGCHANGE) or "#rrggbb". It
  goes over the theme and the colour scheme; high contrast still wins.
  `USHELLNT_WALLPAPER` / `USHELLNT_SYSTEM_ACCENT` set them for tests. An
  accent from outside ("system", "wallpaper") is fitted: its lightness moves
  until it stands 3:1 off the surface, its hue stays; a colour the user
  typed is theirs and is not moved. `colors.onAccent` is white or black,
  whichever reads better on the accent.
- **Colours from the wallpaper** (2026-12-11, code, not yet built on
  Windows; the layout's `"glassColour"`, the preset "From the wallpaper"):
  "theme" (default), "wallpaper" (`Accent::paletteOf`: the hue most of the
  picture is, softer colours counting, at its own saturation; none from a
  grey picture) or "accent" (the accent in use, the system's included). A
  theme takes it only where its tokens say how much - Liquid's `"tinting":
  { "surface": 0.14, "surfaceBorder": 0.3, "highlight": 0.22 }`; Gloss
  takes none. The surface's lightness then moves, if it must, until text
  keeps 4.5:1 and secondary text 3:1 on it - never its hue - and the glass
  plan keeps it readable over anything behind. The wallpaper is read once
  per file and time (64 px); a change of the picture, or a new one under
  the same name (a slideshow), comes with Windows' WM_SETTINGCHANGE; nothing
  is done per frame. High contrast takes no hue.
- **Dock shapes** (`ushellnt.dock` setting "style"): "dock" - one glass
  shelf in the middle (default), "bar" - one shelf along the whole edge with
  start, center and end at their places, "islands" - a floating capsule per
  slot with widgets. Only the chosen shape is built, so each widget runs
  once.
- **Edit mode** (`Shell.editMode`; a right click on an empty part of any
  bar → "Edit bars…"): every widget becomes a tile - drag it along its
  slot, × removes it, a right click moves it to any slot of any bar - and
  a + at the end of each slot adds one from the catalogue of installed
  widgets. A small toolbar next to the bar has Undo, Redo and Done (a
  plain window, not a popup: a popup window grabs the mouse). Every change
  is written at once (`LayoutEditor`: the layout's JSON, unknown keys kept,
  missing widget ids filled in, 100 undo steps); the bars keep their
  windows and only the slots that changed load their widgets again
  (`Shell.layoutRevision`), and only a change to the bars themselves builds
  them anew. (Rebuilding every window on each edit crashed the shell in the
  Windows VM when Undo was clicked in the toolbar, 2026-12-03.) Saved to the layout the shell
  was started with, or to the user's `layout.json` when it started from
  the built-in one; off in safe mode.
- **Terminal colours**: removed for 1.0 (2026-12-16, the user's decision;
  docs/research/2026-12-cut-candidates.md). The shell no longer writes a
  Windows Terminal fragment, PowerShell colours, a `$PROFILE` line or
  prompt themes; a layout's old `"terminal"` / `"terminalFollows"` keys are
  ignored.
- **Workspaces** (`workspaces/1.0`, provider `ushellnt.workspaces`, widget
  `ushellnt.widget.workspaces`): one row per virtual desktop or tiling
  workspace - its monitor, shown, focused, windows on it, urgent - and
  switchTo / step / create / moveActiveWindow / rename, with `features`
  saying which of the last three the backend can do. The provider looks for
  a tiling manager first and keeps looking every 15 s while it uses a later
  choice; one that quits hands over. Windows: GlazeWM 3 (WebSocket on 6123,
  `query monitors`, `sub -e all`, `command focus/move --workspace`; a
  small RFC 6455 client of our own), komorebi (`komorebic state` every
  second, focus-monitor-workspace, move-to-monitor-workspace,
  ensure-workspaces, workspace-name), else the system's desktops: the list,
  the current one and the names from Explorer's VirtualDesktops registry key
  (watched with RegNotifyChangeKeyValue), the windows on each from
  IVirtualDesktopManager, switching and a new desktop with Ctrl+Win+arrows
  and Ctrl+Win+D - the internal COM interfaces change their ids with every
  Windows build, so they are not used, and there is no rename or moving
  another app's window. Linux: Hyprland (`.socket.sock` requests,
  `.socket2.sock` events, special workspaces left out, urgent from the
  clients), sway / i3 (the i3 IPC: GET_WORKSPACES, GET_TREE for the windows,
  workspace and window events), KDE Plasma (KWin's VirtualDesktopManager on
  D-Bus). The widget shows its screen's workspaces (all, when no monitor
  name matches), the name or the number, filled while shown, a dot with
  windows, red when urgent; a click shows one, the wheel steps, the right
  button: show, move the window in front here, rename (a card), new
  workspace. Settings: names, hideEmpty. USHELLNT_WORKSPACES_FAKE and
  USHELLNT_WORKSPACES_BACKEND, USHELLNT_GLAZEWM_PORT, USHELLNT_KOMOREBIC are
  for tests.
- **Activities** and the window places they kept were removed for 1.0
  (2026-12-16): a layout that still has "activities" loads without them
  (the log says so). Modes (below) are the one switch that stays.
- **Scratchpads** (`core/host/scratchpads.{h,cpp}`, `windows/1.2`): the
  layout's "scratchpads" - `{ "name", "app": <appId>, "key", "size": [w %,
  h %], "place": top | bottom | left | right | center }`. The key (Windows:
  RegisterHotKey; Linux: the desktop's shortcut running `ushellnt msg
  scratchpad <name>`) starts the app when it does not run and places its
  new window; brings a hidden or covered one to the front, placed again on
  the active window's screen (else the mouse's), in physical pixels of the
  free area; puts the one in front away - hidden, off the screen and the
  taskbar. Each scratchpad keeps its own window (the first of the app's
  that no other has). `windows/1.2` adds `place`, `setHidden` and
  `hiddenWindows`; the Windows provider hides with SW_HIDE, counts the
  invisible resize borders when placing, and shows every hidden window
  again when it ends - or, after a crash, when it starts
  (`<state>/hidden-windows.txt`). `ushellnt msg scratchpad` alone lists
  them. With `windows/1.3` (`slideIn`, `slideAway`) a scratchpad slides in
  from its screen's edge and back out in `Theme.motion.fast`; the provider
  moves the window on a timer (SetWindowPos, no activation on the way),
  hides it at the end of a slide out and puts it back where it was. No
  slide while the theme's motion is off (Windows' "Animation effects", Game
  mode) or in a quiet mode; `USHELLNT_SCRATCHPAD_ANIMATION_MS` sets the
  time (the tests use 0 except where they test the slide). The bars' menu
  has "Scratchpads": each with its key, ticked while shown, a click brings
  it or puts it away; "Add a scratchpad…" adds one to the layout
  (`ScratchpadList`, one undo step, refused while locked or in kiosk mode). Checked in the Windows VM 2026-12-04 (tools/winvm/scratchpad-
  layout.json): Ctrl+Alt+N started Notepad and put it at the top, 60 % wide,
  touching the edge; again: gone from the screen and both taskbars; again:
  back; covered by another window: brought to the front; Ctrl+Alt+E opened
  a File Explorer window in the middle; Notepad put away and the providers
  killed: it came back when they restarted. "title" picks a window by the
  text in its title (case ignored): with "app", one of that app's windows;
  alone, any open window - nothing is started, and without one the key
  says so (tst_scratchpads). Not yet: animation, scratchpads in the bars'
  menu.
- **Kiosk mode** (`core/host/kiosk.{h,cpp}`, `qml/KioskExit.qml`): the
  layout's `"kiosk": { "apps": [<appId>...], "code": <sha-256>, "resetAt":
  "HH:mm", "resetAfterIdle": <s> }`, set by `ushellnt
  msg kiosk on <code> <appId>...` together with `"locked": true` (the code
  is kept only as a salted hash). While it is on: no edit mode, no bar
  menu, no panels (so no palette or settings), no scratchpads, the Start
  button does nothing, the lock cannot be lifted by `msg layout unlock`;
  every few seconds an allowed app without a window is started (once per
  20 s); on Windows the taskbar stays hidden and a low-level keyboard hook
  swallows the Windows key. A reset closes every window and starts the
  allowed apps again - at "resetAt", after "resetAfterIdle" seconds
  without input (Windows, GetLastInputInfo), or by `msg kiosk reset`.
  Leaving: Ctrl+Alt+Shift+K shows the code prompt, or `msg kiosk off
  <code>`; five wrong codes in a row and it waits 30 s, then twice as long
  each time (up to 16 min). The layout keeps only a salted PBKDF2-HMAC-SHA256
  of the code (`Kiosk::hash`, 200000 iterations); the older unsalted
  SHA-256 is still accepted and replaced at the next turn-on. `msg kiosk`
  says what it cannot enforce: not a security boundary by itself, whether
  the account is an administrator (CheckTokenMembership), Task Manager.
  It does not set Windows' own restrictions itself: the Store's package
  could not (its HKCU writes stay inside the package), and they are IT's
  to set. IT switches off Task Manager, the Run box and Control Panel for
  the kiosk's account with Group Policy (User Configuration >
  Administrative Templates > System > Ctrl+Alt+Del Options > Remove Task
  Manager; Start Menu and Taskbar > Remove Run menu; Control Panel >
  Prohibit access to Control Panel and PC settings) or the same settings
  in Intune, and locks the shell's layout with the machine policy in
  `tools/deploy/policy-example.reg`. `msg kiosk` reads DisableTaskMgr and
  says whether it is set. The GitHub edition (core/common/edition.h,
  "kiosk-policies") can also set the three itself for this account: the
  layout's `"policies": true`, the set-up's "Also switch off Task Manager,
  the Run box and Control Panel", `msg kiosk on <code> --policies …`. Each
  value as it was is kept in `<state>/kiosk-policies.json` and put back
  when kiosk mode ends, or at the next start after a crash;
  `USHELLNT_KIOSK_POLICIES_DRYRUN` stands for the values (tests).
  `USHELLNT_KIOSK_DRYRUN` leaves the machine alone (tests). The apps
  widget shows only the kiosk's apps (`Shell.kioskApps`, in its order,
  pinned or not), no Start button, no menus or moving; a click brings the
  app up, never minimises it or opens a second window. The panel
  `ushellnt.panel.kiosk` (the bar's menu "Kiosk mode…") sets it up: the
  pinned, installed and running apps to tick (searchable), the code twice,
  a reset hour, idle minutes, the limits report
  (`Shell.turnOnKiosk`, `kioskLimits`); turning it on closes every panel.
  Not yet: checked in the Windows VM.
- **Progress and badges on the apps' buttons** (`windows/1.1`,
  `ushellnt.win.windows`): what apps set with ITaskbarList3 - a download's
  progress, a copy's, unread mail as an overlay icon. shell32 sends these
  to the window named by the `TaskbandHWND` property of the first
  `Shell_TrayWnd` (Cairo's ManagedShell receives them the same way:
  WM_USER+64 value, scaled to 0..0xFFFE, +65 state, +79 overlay icon, +85
  its description in shared memory). The provider points that property at
  its own window while Explorer's taskbar is hidden ("replace the
  taskbar") or gone, and passes on to Explorer's taskband what carries no
  shared memory; while Explorer's taskbar shows, the property names
  Explorer's taskband, also on the tray provider's own `Shell_TrayWnd` -
  without that, apps' `HrInit` failed there and no taskbar got their
  progress (seen in the VM 2026-12-03). The apps widget draws the
  progress on the icon's lower edge (across the bottom of a wide button):
  green, yellow paused, red on an error, a sliding piece when
  indeterminate; the badge on the icon's corner, its description in the
  tooltip; for a button of several windows the most pressing progress and
  the first badge. Checked in the Windows VM 2026-12-03 with
  `tools/winvm/taskbar-progress.ps1` (a WinForms window calling
  ITaskbarList3): next to Explorer its own button showed them, in replace
  mode the dock did - all four states and the badge. Not yet: an option to
  take them next to Explorer, the window list's rows.
- **Security state** (`security/1`, provider `ushellnt.security`, widget
  `ushellnt.widget.security`): four checks - protection against malware,
  the firewall, the system disk's encryption, updates waiting - each "ok",
  "warning" (works, needs a look), "off" or "unknown". A shield on the bar,
  red / yellow / green by the worst, shown only while something is off or
  needs a look unless "always" is on ("unknown" never counts); its card
  lists them with Open (the system's own page). Windows: Security Center's
  AntiVirusProduct (productState: on, up to date), INetFwPolicy2 per
  network type, System.Volume.BitLockerProtection of the system drive (no
  administrator), the Windows Update agent's search on its own thread
  every 4 h. Linux: clamd, firewalld / ufw / nftables / iptables active,
  a crypt device under /, checkupdates / apt / dnf. Read only.
  USHELLNT_SECURITY_FAKE stands in for tests. Checked in the Windows VM
  2026-12-05: Windows Defender up to date, the firewall on for every
  network, "C: is not encrypted" (red, so the shield was), "5 updates
  waiting".
- **Next meeting** (`ushellnt.widget.meeting`; the clock's calendars
  setting, `audio/1.2`, `privacy/1`): the next timed meeting within
  `horizon` hours (12) - "Standup · in 12 min", "Standup · 20 min left"
  while it runs, "Planning · at 14:00" later - and a Join button from
  `joinBefore` minutes (10) before the start when the event holds a Teams,
  Zoom, Meet or Webex link (looked for in the conference properties
  Google and Outlook write, URL, LOCATION, then DESCRIPTION; the clock's
  iCalendar reader, ical.js, now keeps those). A click lists the rest with
  their Join buttons. The microphone: while a call holds it (privacy/1)
  or a meeting runs, a button mutes the default recording device for
  every app - red with a slash while muted, and it stays shown until
  unmuted. `audio/1.2` adds hasMicrophone, microphoneName,
  microphoneMuted, requestMicrophoneMuted: Windows the communications
  capture endpoint (else the console one) through IAudioEndpointVolume,
  read with the sessions; Linux `pactl` default source (not a monitor),
  set-source-mute. No room without a meeting ahead and nothing to mute. Checked in the
  Windows VM 2026-12-05 against a served .ics: "Standup · 25 min left",
  Join, the card with Teams and Zoom meetings; the VM has no microphone, so
  the mute is tried with the mock only.
- **VPN, network drives, printers** (`office/1`, provider
  `ushellnt.office`; widgets `ushellnt.widget.vpn`, `.netdrives`,
  `.printer`): a padlock closed and green while a VPN is up, Connect /
  Disconnect per connection (Windows: `rasphone -d` asks for what it needs
  itself - we never see a password; `rasdial /disconnect`; Linux: nmcli's
  vpn and wireguard connections). A drive in red, with how many, while a
  remembered network drive is disconnected (WNet; Linux: cifs / nfs /
  sshfs lines of fstab not in /proc/mounts), Reconnect
  (WNetAddConnection2 with the saved credentials, on its own thread; mount). The default
  printer, red when offline, out of paper, jammed or in error, with its
  jobs; the card lists its queue with Cancel (SetJob; cancel) and the other
  printers that have jobs. Each takes no room until there is something to
  show. USHELLNT_OFFICE_FAKE (JSON) stands in for tests; actions go to
  <file>.log. Checked in the Windows VM 2026-12-05: Z: (WinBoat's share,
  remembered but unavailable) in red with Reconnect; "Microsoft Print to
  PDF · default", Ready; a dummy IKEv2 connection brought the padlock and
  Connect opened Windows' own "Connect ..." dialog for the user name and
  password (cancelled; the connection removed again).
- **This machine and the environment tag** (`machine/1`, provider
  `ushellnt.machine`, widget `ushellnt.widget.machine`): what BGInfo puts
  on the wallpaper. On the bar the computer's name, in front of it a tag
  from the widget's "tags" rules - `SRV-PROD-*=PROD #d70015; remote=REMOTE
  orange` (a name pattern with * and ?, or `remote`; the first that
  matches wins) - and a dot while a restart waits; "show": "tag" takes no
  room without a tag. A click: user, domain or workgroup, addresses (IPv4
  first, no link-local), system, uptime and boot, a remote session, the
  restart - and Copy for the help desk. Windows: GetComputerNameEx,
  GetUserNameEx, NetGetJoinInformation, the CurrentVersion key (11 still
  says "Windows 10" there: the build decides), GetTickCount64, the
  servicing / Windows Update reboot keys, SM_REMOTESESSION. Linux:
  os-release and the kernel, /proc/stat, /run/reboot-required or the
  running kernel's modules gone (Arch), SSH_CONNECTION / XRDP_SESSION.
  USHELLNT_MACHINE_FAKE (a JSON file) stands in for tests. Checked in the
  Windows VM 2026-12-05: "VM WIN-UMFCOTVQULI" on the dock (a `*=VM` rule),
  the card with its workgroup, 10.89.0.4, "Windows 11 Pro 25H2 (build
  26200.6584)" and the uptime.
  `machine/1.1` adds what the help desk asks next: the model (Windows: the
  BIOS key, Lenovo's SystemVersion; Linux: /sys/class/dmi/id, firmware
  placeholders left out), the build alone, when the user signed in
  (Windows: the token's logon session, LsaGetLogonSessionData; Linux:
  logind's /run/systemd/sessions/$XDG_SESSION_ID), the gateways and DNS
  servers (Windows: GetAdaptersAddresses; Linux: /proc/net/route,
  /proc/net/ipv6_route, resolv.conf or systemd-resolved's own list behind
  127.0.0.53) and why a restart waits (Windows Update, Component
  servicing; the packages in /run/reboot-required.pkgs, Kernel updated).
  The card shows them after the uptime. `USHELLNT_MACHINE_ROOT` puts a
  folder in front of the Linux paths, so tests read a made-up system with
  the real code (tst_machine). `machine/1.2` adds the sign-in before the
  current one and where from: Linux reads /var/log/wtmp (the user's
  console logins and logins from another host; terminal windows on the
  desktop, "pts/N" from ":0", are left out), Windows the logon session's
  LastLogonInfo (only filled when the "previous logons" policy is on). The
  card says "Last sign-in". While a tag rule matches, the widget sets
  `Theme.environmentColor` to the tag's colour and the dock's and menu
  bar's glass (GlassSurface with `environment: true`) take a light tint of
  it - none in high contrast; `"tint": false` on a bar or `"tintBars":
  false` on the widget keeps the glass clear (tst_envtag). The 1.1 and 1.2
  Windows code is not yet built or checked on Windows.
- **Recent files in the apps' menus** (`recent/1`, provider
  `ushellnt.recent`): right click on an app's button and its recent files
  come first (up to 8, newest first, the path in the tooltip), then the
  menu as before; a click opens the file with that app. The widget asks
  for the apps on its bar (`watch`), the provider keeps the 64 asked for
  last and reads again when the source changes. Windows: the app's own
  jump list (IApplicationDocumentLists by AUMID) and the shell's Recent
  folder, each shortcut's target given to the app that opens its type
  (its exe or AUMID; folders to File Explorer) - apps without an AUMID
  only get the second. Linux: `recently-used.xbel` in $XDG_DATA_HOME,
  its applications matched to the app's desktop file by ID, Exec program
  or name; gone files left out. Checked in the Windows VM 2026-12-03: a
  text file opened through the shell came up on Notepad's button (Recent,
  the file, then the usual items) and opened in Notepad from there. The
  menu's window takes its size when it opens, so the inserted items are
  laid out first (`forceLayout`). recent/1.1 adds the rest of a jump
  list, after the files: the app's own categories, then "Tasks" - on
  Windows from its CustomDestinations file in the Recent folder (the
  container walked by us, each saved shell link read by Windows through
  IPersistStream: title, icon, arguments; run with ShellExecuteEx on its
  item), named by a CRC-64 of the AppID found against the VM's files
  (Edge's "New window" and "New InPrivate window" were in
  ccba5a5986c77e43); apps known by their exe get the file whose tasks
  start that exe. On Linux the desktop file's actions. Checked in the
  Windows VM 2026-12-05: Edge's menu showed "Tasks" - New window, New
  InPrivate window, with their icons - and the second opened an InPrivate
  window. The icons are tinted like the text (Windows' style draws a menu
  item's text in its icon colour; a transparent one hid it). recent/1.2
  (code, not yet built on Windows): "Pinned" on top - the files the user
  pinned in the app's Windows jump list, in pin order, read only from the
  DestList stream of its AutomaticDestinations file (plugins/
  ushellnt.recent/destlist.h: the compound file copied into memory and
  opened with structured storage, the stream's versions 1, 3 and 4 as the
  forensic literature lays them out, anything else or anything damaged
  gives nothing; an exe's file found through the AppID Windows derives
  from its path, the known folder written as its GUID), and those files
  left out of Recent. Windows has no documented way for another program
  to pin or unpin (IApplicationDestinations only removes), so pinning
  stays in Windows' own jump list. Every row has its file type's icon,
  never the file's own: Windows' icon for the extension
  (SHGetFileInfo with SHGFI_USEFILEATTRIBUTES, no file opened) saved once
  per extension as a PNG in `<state>/file-icons` (at most 256, the oldest
  go first); on Linux the MIME type's icon theme name. Linux has no
  pinned items. tst_recent checks a made-up DestList, the compound file,
  the icons and 1.0/1.1/1.2 served side by side.
- **Privacy indicators** (`privacy/1`, provider `ushellnt.privacy`, widget
  `ushellnt.widget.privacy`): a pill for the microphone (orange), camera
  (green) and location (purple) while an app uses it, the apps in the
  tooltip, a click lists them with the time they started and opens
  Windows' privacy settings for each; no room taken otherwise. In the
  default layout, before the tray: Explorer's own microphone icon is not a
  tray icon, so a replaced taskbar would lose it. Windows: ConsentStore
  (HKCU and HKLM, `LastUsedTimeStart` set, `LastUsedTimeStop` 0) plus the
  active Core Audio capture sessions (the store stopped updating on some
  26H2 machines); Linux: `pactl` source outputs (monitors of outputs left
  out) and this user's processes holding `/dev/video*`. Tested on Linux
  with the real provider fed a made-up list (`USHELLNT_PRIVACY_FAKE`).
  Checked in the Windows VM 2026-12-03 (9/9 tests there): the VM has no
  microphone or camera, so a test ConsentStore key (`NonPackaged\
  C:#Windows#notepad.exe`, start set, stop 0) stood in - the orange
  "Notepad" pill came within 2 s, the list named it with its icon, and
  went when the key was deleted. A real call and Core Audio capture
  sessions are not checked there.
- **Plugin index** (`ushellnt.panel.plugins`, in the palette and `ushellnt
  msg panel ushellnt.panel.plugins`): every plugin folder found - name,
  kind, version, systems, whether it comes with the shell - running, or why
  not (another system, safe mode, a broken manifest, the same id twice, the
  administrator's policy), and each permission of the manifest in plain
  words: network hosts one by one, keys and passwords, opening apps, running
  programs, reading a folder; "asks for nothing" otherwise. Filtered as you
  type, also by those words, and "Not running" only. QML gets the list from
  the singleton `PluginIndex` (core/host/pluginindex.*), fed the host's
  registry. A switch per plugin turns it off or on: the layout's
  `"disabledPlugins": [ids]`, written as one undo step and refused while
  the layout is locked or in safe mode. The host leaves those out (after
  the administrator's `disabledPlugins`, reason "turned off by you") and,
  when the list changes (the switch, its undo, a preset), applies it at
  once and in place, without a restart (`Host::rescanRegistry`,
  `Host::applyPluginSwitch`): the registry anew, and no bar is built
  again. A turned-off plugin's widgets stay in the bars' lists as empty
  tiles that take no room (`Shell.pluginOff`, `Shell.pluginsRevision`;
  their layout entries stay, no widget around them is made again), so its
  popovers and cards close with them; turned on, they load in the same
  places, and the engine's unused compiled QML is trimmed in between
  (`trimComponentCache`, never `clearComponentCache` under live bars), so
  the plugin's files are read anew. Its panels close and are not kept,
  the palette drops or adds a command plugin's entries (made again only
  for what changed), the Control Center's cards and the net gate's hosts
  are read again. A provider (a program of its own) that no plugin that
  is on needs any more - turned off itself, or only turned-off plugins
  asked for its services - is ended and stays stopped: no restart, no
  crash counted, not started by the held starts or after sleep
  (`ServiceRegistry::pluginsChanged`; who asked is noted per service at
  `Services.get`, and the core's own asks always count). Needed again, it
  starts. Only one case waits for the next start: a provider off since
  the start whose interfaces were asked for meanwhile with nobody to
  answer (`restart`, said on its card). A plugin that came back as
  another version or folder has the bars built again, as `ushellnt dev`
  does. Running providers keep a copy of their manifest, so the registry
  can be read anew under them. Never
  turned off, even when listed by hand: a bar the layout shows, the theme
  in use, the index's own panel (refused with words in the panel; a hand-
  written list is ignored for them). The policy's list wins: those show
  "Your administrator keeps this plugin off" and no switch. Tested with
  made-up plugins next to the real ones, and a second start.
  **Adding and removing** (core/host/plugininstall.*, the panel's "Add from
  a folder…" / "Add from an archive…", and `ushellnt install <path>
  [--yes]` / `ushellnt remove <id> [--yes]` in the console client): a
  folder on this computer, a folder with exactly one plugin in it, or an
  archive (.zip, .tar.*, unpacked by Windows' own tar.exe) is read and
  checked as `ushellnt check` checks it; what it is and each permission in
  words are shown, and only after a yes is it copied (beside the folder
  first, then renamed in) into the user's plugin folder
  (`PluginInstall::userPluginDir()`, `Host::Options::userPluginRoot`). Links
  in it, a URL, an id in `ushellnt.*` and a folder already there that holds
  another plugin are refused. A user plugin of the same id is replaced and
  kept aside. Removing moves the user's plugin to `<plugins>/.removed/<id>`
  (one kept per id; "Put back" in the panel, or `ushellnt install` of that
  folder, brings it back); the shell's own are turned off, not removed, and
  a bar the layout shows or the theme in use is not removed. A running
  shell picks the change up at once (`msg plugins rescan`, which the
  console client sends; `msg reload` looks too). There is no online index:
  the shell goes nowhere online, and the Store's policy 10.2.2 limits code
  fetched at run time - a plugin is a set of files the user already has.
  **No stand-ins**: the user's plugin folder is searched before the official
  one (an earlier folder wins on equal ids), so a plugin
  there may not take an id in `ushellnt.*` - it is rejected with why and the
  official one loads; the index shows each plugin's source ("comes with the
  shell", "added by you", "from a development folder"). Tested with a
  made-up user plugin folder: added from a folder (through the panel) and a
  .tar.gz, refused (broken, schema, two plugins, a URL, locked), removed and
  put back, a `ushellnt.*` stand-in rejected, a widget turned off and on in
  the dock live, a provider waiting for the restart, `msg reload` finding a
  plugin copied in by hand.
- **AI usage** (`aiusage/1.0` from `ushellnt.aiusage`, widget
  `ushellnt.widget.aiusage`): tokens used this month per service and model,
  "AI 1.2M" in the bar (cache reads only with `countCache`), a card with
  each model's tokens in, out and cached and its answers. First source:
  Claude Code's own logs (`<config>/projects/**/*.jsonl`, config being
  `$CLAUDE_CONFIG_DIR`, `~/.claude` or `~/.config/claude`), read where they
  grew, on a thread of their own, every five minutes and when the card
  opens. Only an answer's id, model, `usage` object and time are taken out
  of its line - the line is not parsed whole, so prompts and answers are
  never read into anything; an answer written twice counts once. Second
  source: Codex's rollout logs (`<home>/sessions/**/*.jsonl` and
  `<home>/archived_sessions`, home being `$CODEX_HOME` or `~/.codex`),
  read the same way: a "turn_context" line gives the model, a
  "token_usage_record" line one answer's `response_id` and `usage`
  (cached input taken off the input); each response once, also when a
  forked session copies it. Service "codex", name "Codex". No room
  taken without use this month. Tested on Linux with made-up logs
  (`USHELLNT_AIUSAGE_FAKE`, `USHELLNT_AIUSAGE_CODEX_FAKE`); not checked on
  Windows.
  (2026-12-11, code, not yet built on Windows) `aiusage/1.1`: a service's
  several limits (`limits`: name, kind tokens/cost/requests/percent, limit,
  used, windowMinutes, resetsAt; 1.0's keys carry the fullest, unit
  "percent" new) and the cost in the account's currency (`spent`,
  `currency`; 1.0's `cost` stays US dollars only). Codex's "rate_limits"
  (the five hours and the week, in percent; the newest of its logs; a
  window started again counts 0 %) on its rows. The OpenAI and Anthropic
  APIs (`apiusage.cpp`, in this provider: the registry runs one provider
  per interface) with an organisation's admin key from the secrets store:
  OpenAI's usage/completions and costs reports, Anthropic's
  usage_report/messages and cost_report, a month of daily buckets, pages
  followed; asked only with a key, at most every fifteen minutes (a
  refresh at most once a minute, a new key at once), only to the
  manifest's hosts, redirects not followed. Older Codex logs without
  "token_usage_record" stay uncounted (no answer id to count each once
  by). Tests: `tst_aiusage` against a made-up API on 127.0.0.1
  (`USHELLNT_AIUSAGE_OPENAI_URL`, `USHELLNT_AIUSAGE_ANTHROPIC_URL`,
  `USHELLNT_NET_ALLOW`). The widget shows the fullest limit ("AI 42%"),
  each plan's windows once, what it cost per currency and the provider's
  API keys (SecretsForm).
- **Secrets store** (`core/common/secrets.{h,cpp}`, QML `Secrets`,
  `qml/SecretsForm.qml`; 2026-12-11, code, not yet built on Windows): API
  keys and tokens a plugin names as `"type": "secret"` settings, its
  manifest asking for `"secrets": true`. Windows: Credential Manager, a
  generic credential "uShellNT/<plugin id>/<name>" per secret, this user,
  this computer; elsewhere `<state>/secrets.json`, the user's alone, not
  encrypted. Never in the layout, so never in an export, a shared preset
  or a problem report. QML writes and takes out, never reads back: the
  form shows "Set: ••••3fA9" with Replace and Remove; a widget's settings
  page offers its own and its providers' (`Secrets.keepersFor`). A native
  provider reads its own through `Secrets::Store`, made from the manifest
  the core passes to `start()`. Kiosk mode changes none.
  `USHELLNT_SECRETS_FAKE=<file>` stands in for tests (every ctest test
  gets its own, cmake/UShellNTTests.cmake). Tests: `tst_secrets`.
- **Sounds** (`Sounds`; the layout's `"shellSounds"`, on unless false):
  a sound name maps to one of Windows' system sound events
  (Notification.Default, SystemHand, SystemAsterisk, .Default …) and
  PlaySoundW (SND_ALIAS, async, no default beep, the system-sounds volume)
  plays whatever the user's sound scheme gives it - nothing for "No
  Sounds". No sound files, no decoder, no Qt Multimedia. Notice cards,
  edit mode (dialog-information), a change on trial (window-question), a
  problem report (screen-capture) and a wrong kiosk code (dialog-error)
  play theirs; the volume widget and card play audio-volume-change (.Default,
  as Windows' own volume flyout) once a burst of changes (wheel, slider)
  has settled - not while muted, not in a mode; `Shell.playSound(name)`
  for widgets; `ushellnt msg sound <name>`, `msg sounds [on|off]`. Nothing
  plays off Windows. `USHELLNT_SOUND_LOG` (and every hermetic run) records
  "<name> <alias>" instead.
- **Language** (`Translations`, QML `Language`; the layout's `"language"` -
  en, pl, de, da, ru; none or "system": Windows' display language, the
  first of the user's preferred UI languages the shell has, else English):
  the core's and the official plugins' words are in `i18n/ushellnt_<lang>.ts`
  (Polish complete, German, Danish and Russian drafts marked unfinished;
  `ushellnt_en.ts` holds only the English plural forms), compiled into the
  shell as `:/i18n/ushellnt_<lang>.qm` when the build finds Qt's Linguist
  tools - else English only. Qt's own qtbase/qtdeclarative translations
  from Qt's translations folder (windeployqt puts them in
  bin\translations). Any plugin may carry `<folder>/i18n/*_<lang>.qm`
  for its own QML (qsTr's context is the file's name). A manifest's
  `{"en": …, "pl": …}` texts follow the same language. A change applies
  at once (the engine retranslates); the welcome panel's Start page has
  the picker; `ushellnt msg language [<code>|system]`. The tests run in
  English (`USHELLNT_LANGUAGE=en`, which stands in for Windows' display
  language). Keeping the .ts files current: `cmake --build <build>
  --target ushellnt_lupdate`, then translate what is new;
  `tools/check-translations.py` (ctest `translations-up-to-date`) fails
  on a string missing from a .ts, an obsolete one, an untranslated Polish
  one or a placeholder that does not match.
- **First start** (panel `ushellnt.panel.welcome`): opened once, 1.5 s
  after the bars, for a user with no layout of their own and no layout
  given (`<state>/welcome.ini` remembers it; not in safe mode, kiosk mode or
  under a locked layout). Pages: Look - the presets as pictures
  (`PresetThumbnail`, now in the core module and shared with the presets
  panel), "Try it" puts one on trial; Start - "Start µShellNT when you sign
  in", off until the user says so (`Autostart`, `Shell.autostart`,
  `ushellnt msg autostart [on|off]`): from the Store package the
  manifest's startup task through `Windows.ApplicationModel.StartupTask`
  (C++/WinRT on a worker thread; RequestEnableAsync, Disable, its five
  states - once the user turned it off in Settings - Apps - Startup only
  they can turn it on there, so the page opens that page instead), in a
  build of one's own a "uShellNT" value under HKCU's Run key starting
  ushellnt-guard with the host's arguments (Task Manager's switch read as
  turned off by the user, `DisableCurrentUserRun` as the policy's);
  `USHELLNT_AUTOSTART_FAKE=<state>` in tests; What is missing - `ushellnt
  msg missing`: services not available, providers not running, crashing or
  turned off, plugins not loaded (but those for the other platform), what
  plugins asked for that only the user can give (`Permissions`:
  Windows' privacy switches a manifest names in `permissions.system` -
  location, microphone, camera, notifications - read from the
  ConsentStore: off for the computer, for the user, for desktop apps, for
  the package or not asked yet, the notifications listener only in the
  Store package; and addresses the net gate refused), each as a row with
  an "Open Settings…" button for its ms-settings: page
  (`Shell.openSettingsPage`, only those pages; the shell never turns one
  on itself; `USHELLNT_PERMISSIONS_FAKE` in tests), and a problem report; Keys - `ushellnt msg keys` (`keys tsv` for the panel, in the shell's
  language; the terminal's answer is English):
  the palette key, Ctrl+Alt+Shift+H for these keys, Win+1 ... Win+0, the
  layout's scratchpad keys, kiosk mode's way out while it is on, the mouse,
  Windows' own desktop keys; About - the shell's version, "This program
  uses Qt <version> under the LGPL-3.0" with the runtime Qt version and a
  link to that version's source, and the licence texts that ship with it
  (LICENSE, LICENSING.md, LICENSES/*.txt next to the program, or in the
  source tree), each readable in the panel. `ushellnt msg welcome
  [look|start|missing|keys|about]`, Ctrl+Alt+Shift+H (Windows) and the bars' menu
  "Welcome and keys…" and "About µShellNT…" open it at a page.
- **Problem report** (`BugReport`; the bar's right-click menu "Report a
  problem…", `Shell.reportProblem()`, `ushellnt msg bug`): a folder under
  Documents\uShellNT reports\<time> with a README, system.txt (versions,
  OS, screens with their scales, the system's wishes, theme, colours,
  accent, legibility), plugins.txt (loaded and not loaded, with why),
  services.txt (providers running, crashes, disabled; interfaces
  available), layout.json (anything under a key that looks like a secret,
  and addresses such as a calendar's .ics link, marked "<removed>";
  commands and paths stay, they may be the problem), log.txt (the last 2000 log lines, kept in memory from start),
  the state folder's guard.log and activity.txt, the last crash's stack,
  each bar and each screen as PNGs. Nothing is sent; the folder opens in
  the file manager for the user to look at. `USHELLNT_REPORT_DIR` puts it
  elsewhere (tests, scripts).
- **Modes** (`Modes`; the bar's menu "Cinema mode" / "Game mode",
  `Shell.mode` / `setMode`, `ushellnt msg mode [cinema|game|off]`): one
  switch for what you are doing that gives everything back. Cinema hides every
  bar but the menu bars and gives their edges back (a small "Cinema · End"
  pill in the corner when nothing is left on screen) and keeps the
  computer and the screen awake; Game turns the shell's animations off,
  switches to the performance power plan (Windows' High performance,
  power-profiles-daemon's "performance") and keeps the computer awake.
  Every change is recorded first and undone at the end, the last first; a
  setting the user changed meanwhile is left as they made it. The power
  plan is also written to `<state>/mode.json`, so a shell that crashed in
  a mode puts it back on its next start; quitting ends the mode. Game is
  also quiet (`Shell.quiet`): widgets that poll (weather, the calendars of
  the clock and the meeting widget) skip their downloads and do one when
  it ends, and every provider that takes `setInterest` gets the group
  "quiet" next to its groups (`ServiceRegistry::setQuiet`; sysstats then
  samples every 5 s instead of every second and catches up at once) - a
  convention on the existing call, no interface changed; a provider that
  does not know the word ignores it. Not done, and the mode says so:
  Windows' do not disturb (Focus) and night light - Windows has no
  documented way for another app to set either (the CloudStore / WNF bits
  some tools write are undocumented and change between builds), so the
  shell does not touch them. Instead it reads what Windows does with its
  notifications now (`Shell.windowsFocus()`: SHQueryUserNotificationState
  - full screen, presentation, quiet hours, locked; Windows' own do not
  disturb is not reported to other apps, and the text says so), shows it
  in the bar's menu, the Control Center's modes card and `msg mode`, and
  opens Windows' pages (`Shell.openSystemSettings("focus" | "nightlight")`:
  ms-settings:quiethours, ms-settings:nightlight). The shell's own notices
  are only kept, not shown, in any mode. Windows' presentation settings
  are for laptops: on a PC without a battery `PresentationSettings.exe`
  only opens a message box, so Presentation leaves it alone there, says
  that Windows' notifications still show (`windowsFocus().canHold`), and
  leaves them on when the user had them on already. On a Modern Standby PC without a
  High performance plan Game leaves the power plan (Windows' power mode
  slider has no documented setter) and says so. `USHELLNT_MODES_DRYRUN`
  keeps the system's settings untouched and logs the settings pages it
  would open; `USHELLNT_FOCUS_FAKE=<state>` stands in for Windows' answer
  (tests).
  Do not disturb, the shell's own (`dnd`; the Control Center's modes card,
  `msg mode dnd`): the shell's notices and the apps' through it are kept
  in the centre, not shown; nothing else changes and the computer may
  sleep. A mode can end by itself (`Modes::set(mode, until)`,
  `Shell.setModeUntil`, `Shell.modeUntil`): the card's "for 1 hour" and
  "until tomorrow, 8:00", the end shown on the card and in the clock's
  tooltip; checked at least once a minute, so a computer that slept past
  the end ends the mode on waking.
  Presentation (ROADMAP 0.6; the bar's menu "Presentation mode", `msg
  mode presentation`) leaves the bars alone, turns on Windows' own
  presentation settings where the PC has them (`PresentationSettings.exe
  /start`, `/stop` at the end and after a crash: notifications and the
  screen saver off), keeps the computer and the screen awake and puts a
  "Presentation · 12:34 · End" pill in the corner - a click on the time
  starts the timer again (`Shell.modeSince`, `restartModeTimer()`). It is
  started by the user (the bar's menu, `msg mode presentation`); starting
  it by itself on a projector went with the self-switching profiles
  (removed for 1.0, 2026-12-16; a layout's "autoPresentation" is ignored).
  On PCs without presentation settings Windows' notifications stay on (no
  public do not disturb).
- **Presets made of parts** (`Presets`, panel `ushellnt.panel.presets`,
  the bar's menu "Presets…", `ushellnt msg preset [<id> [bars|look]|keep|back]`):
  a preset (JSON, `sdk/schema/preset.schema.json`; eleven built in under
  `core/host/presets`, their names and descriptions in the shell's five
  languages; the user's in `<config>/presets`) has parts - bars
  (the layout's surfaces, replaceTaskbar) and look (theme, colours, accent,
  glass tint, fonts). Using a part sets those keys as
  one undo step (`LayoutEditor::setValues`; a key the part leaves out goes
  back to its default) and records where it came from in the layout's
  "presets"; the panel lists, for every such key, its preset and whether
  you changed it since, with "Put back". A changed look applies at once
  (theme, colours, tint - the layout wins over a
  `msg colors/theme` choice).
- **Safe apply** (`Trial`): a change that can leave the user stranded goes
  on trial - a preset or a shared preset applied, an imported layout, and
  a bar moved with "Show this bar on" (it may now be on
  a screen nobody looks at, or on none). A small bar in its own window,
  "<what> · Keep · Back (15)", at the top of the screen under the pointer -
  or, for a trial about given monitors (a bar moved to another one, with
  "Show this bar on" or `ushellnt msg bar <n> screens screen:<m>`), on the
  first of them connected, the bar's new screen, where the user now looks;
  Enter keeps, Esc goes back, and without an answer it goes back by itself
  after 15 s. A new trial is said once to a screen reader (what, Enter /
  Esc, the seconds), not each second. It takes the keyboard only when no full-screen app is on that
  screen, so a game or a presentation keeps its focus (the mouse still
  works). Back puts back only what the change set and is still so: a key -
  or for a moved bar, that bar's "screens" - the user changed meanwhile
  stays as they left it. One trial at a time; a new one keeps the one
  before, except the same bar moved again, which stays one trial going
  back to where it was first. Not on trial: a bar's height and icon size
  (the manifest keeps them within bounds, so the bar cannot leave the
  screen, and the settings card shows each change live with its undo).
  The monitors' own arrangement is Windows', not changed by the shell -
  but it may change while a trial counts (a monitor unplugged, the lid
  closed, Remote Desktop): once the burst has settled the trial counts on
  if every monitor it is about is still connected (by its serial, model
  and place - never Qt's order of screens); if one is gone it goes back,
  with a notice "A screen was disconnected". Going back never strands a bar
  on a monitor that is gone: its "screens" keep that monitor and
  "otherwise": "primary" shows it on the main screen until it returns.
  A monitor already away when the trial began is no reason to go back.
  Tests: `USHELLNT_TRIAL_SECONDS` shortens every trial,
  `Trial::setConnectedScreens` stands in for the connected monitors.
- **Profiles that switch themselves** were removed for 1.0 (2026-12-16):
  a layout that still has "profiles" loads without them (the log says so).
- **Your desktop: save, take along, lock** (`Presets::save`, `LayoutIO`;
  the presets panel, `ushellnt msg preset save <name> [bars|look]` and
  `msg layout [lock|unlock|export <file>|import <file>]`): the desktop as it
  is becomes a preset of the user's (<config>/presets, an id from its name,
  no widget ids). Export writes one file - the layout plus its own colour
  scheme (JSON or KDE .colors) and its own presets, with what must not
  leave this computer left out of all of them, as from a shared preset
  (`Redact`: secrets, commands, addresses such as a calendar's secret .ics
  link or an e-mail address, paths on this computer or text with the home
  folder in it, a monitor's serial number; a monitor's
  `\\.\DISPLAYn` is not a path, nor a Settings page `ms-settings:<page>`);
  the panel and `msg layout export` say what was left out. Import takes
  such a file or a plain layout.json: the scheme and presets go to
  <config> under free names ("mine-2" when "mine" holds something else;
  a name with a separator or going up is left out, at most 8 schemes and
  32 presets), then the layout replaces the current one as one undo step,
  on trial - never while locked or in kiosk mode, never the
  administrator's values or kiosk mode itself. Lock
  ("locked": true, the bar's menu "Lock the bars"): edit mode, presets,
  imports and font changes are refused (`Shell.canEdit` false) until
  unlocked.
- **Bars from YASB** (`YasbImport`; "From YASB…" in the presets panel,
  the file dialog at %USERPROFILE%\.config\yasb or YASB_CONFIG_HOME;
  `Shell.importYasb`, `msg layout import-yasb <file>`): YASB's config.yaml
  read by a small YAML reader of its own (block mappings and sequences,
  flow `[ ]`/`{ }`, quoted and plain scalars, comments, block scalars `|`
  and `>`; anchors, aliases, tags, merge keys and several documents
  refused with the line). Each bar that is on becomes ours on the same
  edge (top: the menu bar; bottom: the dock as a bar) for each screen it
  names ("*" all), with its height and whether it reserves its room; its
  widgets left, center, right go to start, center, end in order, mapped
  by YASB's module (clock, cpu/memory/traffic in one sysmon, volume,
  battery, weather, media, wifi → the control widget, brightness, disk,
  systray, language → keyboard, taskbar/apps, komorebi/glazewm/desktop
  workspaces, vpn) with the obvious options (12 or 24 h and seconds from
  the clock's format, a time zone, the weather's place and units). Custom
  widgets and every command (callbacks, komorebi's and whkd's start
  commands) are never imported or run, an API key is not taken. The bar's
  plain background and text colour from styles.css become a scheme
  "from-yasb" (<config>/colors). Only "surfaces" (and "colors") change,
  as one step on trial; the panel shows a card of what came and what has
  no counterpart, `msg` the same as lines.
- **Looks to share** (`PresetShare`; "Share…" on a preset in the presets
  panel, Import there takes the file back; `Shell.presetPicture`,
  `exportPreset`, `importPreset`): one preset as one `.ushellpreset` file -
  a JSON document (`"uShellNT": "preset"`, version 1), not a zip, so
  nothing in it ever names a file to write - with its name, author,
  description, parts, its own colour scheme, the plugins it uses and a PNG
  picture of the bars on the main screen, made by the shell and shown in
  the panel before it goes out (it can be left out). Anything under a key
  that looks like a secret, commands (the script widget's), addresses (a
  calendar's secret .ics link) and paths on this computer are left out on
  export and again on import, and the panel says what was. Import refuses
  before it writes anything: over 8 MB, another format or a newer
  version, a key a preset does not have, a part's key of the wrong type, no
  name, a picture that is not a PNG or is over 4096 pixels, an odd scheme
  name. It then saves the preset among the user's (its picture as
  `<id>.png` next to it, shown on its card) - not applied, no plugin
  installed: the missing ones are named.
- **Shared widget state** (`Shell.state` / `Shell.setState`): small state
  widgets keep between runs - the tray's pins, the apps with hidden titles -
  in `<state folder>/<file>.ini`, one store for the whole process, so a
  widget on each monitor sees a change at once, written at once.
- **The whole tray, clock and calendar on every screen** (2026-12-11, code,
  not yet built on Windows): every preset puts the bar with them on
  `"screens": "all"` - Windows 11 keeps the tray and the calendar on the
  main screen only. The default layout (decided 2026-12-12) starts on the
  main screen (`"screens": "primary"`) and asks once about the others
  (`"offerOtherScreens": true`): the welcome's Start page ("Other
  screens"), and - if the welcome was closed unanswered - one notice
  when more than one screen is seen (`Host::maybeOfferOtherScreens`,
  `welcome.ini` "otherScreensOffered": never a second). Yes puts every bar
  kept to the main screen on `"all"` on trial (Back returns them); either
  answer removes the question, one undo step (`Shell::chooseOtherScreens`).
  A monitor plugged in later follows the answer, with no question. The bars share one `tray/1` replica
  (one Shell_NotifyIcon host in its provider) and one store of pins; a
  click on any screen's icon reaches the app at the pointer, in physical
  pixels (`GetPhysicalCursorPos`: the provider is not DPI aware, so a
  second monitor with another scale would put the app's menu beside the
  icon). The tray's overflow and the calendar card open on the screen that
  was clicked (`Popover.openNear`). The calendars (`"calendars"` addresses)
  are read once for the clocks on all screens (`calendars.js`, a library
  script: one per engine), every 30 minutes by whichever clock asks first.
- **Badges on tray icons** (`tray/1.1`, 2026-12-11): each icon's `appIds` -
  its own and those of its process's visible top-level windows, named as
  the windows provider names them (AUMID, package, exe) - match the badges
  apps put on their taskbar buttons (`windows/1.1`), drawn on the icon's
  corner (the badge's picture, else a dot) with the badge's text in the
  tooltip. Linux: StatusNotifierItem's NeedsAttention is `attention` (a
  dot), no longer `blinking`. Balloons (Shell_NotifyIcon with NIF_INFO)
  go on to Explorer unchanged, as without the shell: while its taskbar is
  hidden (replaceTaskbar) Windows may not show them. Showing them as the
  shell's own notices was removed for 1.0 (2026-12-16: the click and the
  timeout never reliably reached the app).
- **Pinned apps** (`apps/1`, provider `ushellnt.win.apps`; checked in the
  Windows VM 2026-12-02): on the first run the taskbar's pins are imported
  (Edge, and File Explorer, whose shortcut has no target file: Qt lists it
  only with `QDir::System`, and its AUMID `Microsoft.Windows.Explorer` maps to
  `explorer.exe` like its windows). Clicking a pin starts the app and its
  windows join the pin; the right-click menu (its own window, never cut off)
  offers Pin/Unpin, New window, Close window / Close all windows; names come
  from the exe's description ("Windows Explorer"). Store apps pinned in
  Windows 11 are not shortcuts and are not imported. The `installed` list has
  no consumer yet and is untested.
- **Win+1 … Win+0** (QML type `WinNumbers` in the core; checked in the VM
  2026-12-02): like a click on the Apps widget's 1st … 10th button (Win+Shift
  opens a new window); only the dock on the active window's monitor answers.
  The core takes the keys from Explorer with a low-level keyboard hook on its
  own thread. Not checked: a non-elevated shell with an elevated app in
  front.
- **Keyboard in the bars** (`BarFocus`, `Shell.takeKeys`; not yet built on
  Windows): Win+T puts the keyboard on the Apps widget (Start and the
  buttons: arrows, Home/End, Enter or Space as a click, Shift+Enter another
  window, Shift+F10 or the menu key the right-click menu), Win+B on the
  tray (Enter the app's click, Shift+F10 its menu, at the icon), Tab moves
  between the bar's widgets (a ring on the tile; the clock opens its
  calendar on Enter), Esc gives the keyboard back to the window that had
  it. A bar never takes the keyboard otherwise (WindowDoesNotAcceptFocus):
  the flag is lifted only meanwhile, and the bar losing activation (an app
  it opened came up) ends it. Win+T and Win+B are taken from the system
  (`WinNumbers` letters, the same hook) only when the shell replaces the
  taskbar - Explorer's own taskbar keeps them otherwise; `ushellnt msg
  focus apps|tray` does the same from any key a hotkey tool binds. Buttons,
  tray icons and widget tiles carry `Accessible` names and roles for
  screen readers.
  Menus opened from the keyboard open at the button, icon or widget, not at
  the pointer. A popover opened from the keyboard (`keyboardActivate(tile)`,
  `Popover.openNear(item, focusBack)`) takes it: its first control, or the
  popover's `keyboardItem` (the calendar's days, the volume slider, the
  tray overflow's icons: arrows, Enter the app's click, Shift+F10 its menu;
  Enter or Space on a pin button pins; a combined taskbar button's window
  list: arrows from window to window, Enter brings one up - the bar gives
  the keyboard to it - Delete or Ctrl+W closes it, Shift+F10 its menu at
  the row; the thumbnail-button strip, opened by Shift and the arrow away from
  the bar's edge on the app's button (the plain arrows always move between
  buttons): arrows and Enter on its buttons);
  Tab stays inside, Esc closes it with the keyboard back on the tile. A
  window of the shell's opened from the bar meanwhile (a popover, a menu,
  the Control Center, the task manager) may take the keyboard: the bar
  keeps it and is in front again when that window goes, so one more Esc
  gives it back to the app. They stack: a menu opened in a popover going
  leaves the keyboard in the popover, on the item that opened the menu.
  Only windows that say they were opened from the bar count (a transient
  parent leading to it, Qt's popups and menus; a panel opened by a widget,
  `BarFocus::markOpenedFrom`); any other window of the shell's taking the
  keyboard meanwhile (the command palette from its hotkey, a prompt, a
  panel opened by `ushellnt msg`) ends the bar's turn, and its closing
  does not bring the bar back.
- **Windows that show themselves never take the keyboard** (`NoActivate`,
  `core/host/noactivate.h`): the bars, the OSD, notices, the mode pill, the
  edit toolbar and the trial line over a full-screen app have
  `Qt::WindowDoesNotAcceptFocus`, on Windows also `WS_EX_NOACTIVATE` and
  `SW_SHOWNOACTIVATE` - a volume key in a game or a notice while typing
  leaves the keyboard where it is, and a click on them never activates
  them. BarFocus lifts both for a bar the keyboard is taken into and puts
  them back with it. A platform that activates every window it shows
  (offscreen, the tests) gets the keyboard handed back to the window that
  had it. Activated: only what the user opens (panels, the palette,
  popovers, the kiosk prompt, the trial line after a change of theirs) -
  and the welcome on the first start.
- **...and stay in sight while they show** (`ScreenPlace`,
  `core/host/screenplace.h`): the OSD (top or bottom middle), a notice and
  the mode pill (top-right corner) and the trial line (top middle) are
  placed against their screen's free area by one rule, and placed again
  while they show when that screen changes size, free area (a bar
  reserving an edge) or scale, and once the host's sync after a burst of
  screen changes is done. Their screen unplugged: a notice, the pill and
  the trial line go to the main screen; the OSD just goes. Moving them
  never activates them.
- **Panels** (kind `panel`, `Shell.openPanel()`; checked in the VM
  2026-12-02): windows opened on demand, sized to the free part of the
  screen. Services a panel asks for with itself as owner
  (`Services.get(name, 1, groups, root)`) stop their work when it closes.
  - **Task manager** (`ushellnt.panel.tasks`, provider `ushellnt.processes`,
    `processes/1`): every process with CPU, memory, threads and user;
    sort, filter, group by program; Delete ends, Shift+Delete kills,
    priority and file location in the menu. Opened from the CPU/RAM widget
    and the Start button's right-click menu.
  - **`Command`** (QML type): runs a program or a PowerShell / sh script and
    streams its output; `elevated` goes through UAC (output collected from a
    file) or pkexec.
  Not checked: an elevated action from a non-elevated shell (the UAC prompt
  itself - the VM runs everything elevated).
- **System widgets** (2026-12-03; Linux, and the Windows VM): **Volume**
  (`ushellnt.widget.volume`, `audio/1` from `ushellnt.audio`) - the wheel
  turns it up and down (notches add up, so touchpads work), a click shows a
  slider in its own window, a middle click mutes; the speaker is drawn
  (Shapes), not a font glyph. **Battery** (`ushellnt.widget.battery`,
  `power/1` from `ushellnt.power`) - level, charging bolt, red when low,
  time left in the tooltip; no room taken without a battery. **Disks**
  (`ushellnt.widget.disks`, `sysstats/1` "disks") - free space on the system
  drive or every drive, a click opens it. On Linux the drives come from
  `/proc/self/mountinfo` without network shares and automount points:
  asking an NFS automount whose server is away for its size held the
  provider for minutes (`USHELLNT_MOUNTINFO` stands in for tests). The audio provider uses Core Audio
  callbacks on Windows (no polling) and `pactl` (JSON, C locale) with
  `pactl subscribe` on Linux; the power provider `GetSystemPowerStatus` /
  `/sys/class/power_supply` every 10 s, mice' and headsets' batteries left
  out. In the Windows VM: disks (tooltip, a click opens C: in Explorer),
  the battery hidden (the VM has none), volume says "No sound output" with
  no audio device. With a virtual HDA sound card (added to the VM
  2026-12-03): the device's name, the wheel (60 → 75 → 50 %), middle-click
  mute and the popup slider and M key reach Windows (its own flyout agrees),
  and changes made in Windows' flyout come back to the widget (Core Audio
  callbacks). Not checked: a new default device (the VM has one), a laptop
  battery on Windows.
- **Control Center and the own OSD** (2026-12-11, code, not yet built on
  Windows): the panel `ushellnt.panel.control` (Ctrl+Alt+Shift+Q - the layout's
  `"controlCenterKey"` -, `ushellnt msg control [open|close|toggle]`, the
  widget `ushellnt.widget.control` on a bar) shows the cards plugins offer
  in their manifests: `"cards": [ { "id", "qml", "name", "order" } ]`
  (`ControlCenter` lists them for QML; a file outside the plugin's folder is
  left out). Sound, brightness, Now Playing and the battery come with their
  widgets; the panel itself offers the modes and the notification history.
  That last one is a placeholder: reading Windows' notifications
  (`UserNotificationListener`) needs the package identity of the Store
  package (ROADMAP 1.0), and the card says so. "Arrange" shows and hides
  cards and moves them (buttons, or Ctrl+Up / Ctrl+Down): the layout's
  `"controlCenter": { "order", "hidden" }`, one undo step each, refused
  while the layout is locked. Frameless, closes when another window gets
  the focus, kept between uses; Tab goes from card to card, Esc closes.
  The OSD (`Osd`, `qml/Osd.qml`): a change of the volume, the mute or a
  display's brightness - a hardware key, the wheel on a bar, another app -
  shows a small themed card on the screen under the pointer for 1.5 s,
  without the focus and letting clicks through, faded in unless the system
  asks for less motion. Not for the first values after a (re)connection or
  a new output device, not while the Control Center is open. It listens
  only to services the shell already uses (`ServiceRegistry::inUse`): it
  never starts a provider of its own. The layout's `"osd"`: `"top"`,
  `"bottom"` or `"off"`. Windows shows its own flyout for the hardware keys
  too and has no supported way to turn it off (we do not hack it away);
  Windows 11 puts it at the bottom, so ours goes to the top there by
  default. Tests: `controlcenter` (the mock's audio and brightness).
- **The user's own cards** (2026-12-11, code, not yet built on Windows):
  "Arrange" in the Control Center has "Add my own card"; "Edit" on one
  renames it, deletes it and adds, moves and removes its items. Kept in the
  layout's `"myCards": [ { "id", "title", "items" } ]` (`MyCards`), shown
  as `my/<id>` after the plugins' cards, ordered and hidden like them. An
  item comes from a closed list, never typed as a command: a switch
  (`"state"`: a mode, `layoutLock`, `followTextScale`), one of the shell's
  own commands (`"action"`, e.g. `["preset", "calm"]` - mode, preset,
  panel, scratchpad, colours, theme, the palette, layout
  lock/unlock, each word checked), an installed app (`"app"`, started
  through windows/1 like the dock does) or a file, folder or http(s)
  address the user picked (`"target"`, opened with its program). One undo
  step each; refused while the layout is locked, in kiosk mode and in
  safe mode. An exported layout keeps the cards but not a target's path or
  address (Redact): such an item waits, not shown, until picked again. A
  Settings page (`ms-settings:<page>`) travels.
  Items a hand-edited layout holds outside the list are never shown or run.
  Tests: `controlcenter` (`myOwnCards`).
  Later the same day: an item renamed or changed in place in the editor
  (`updateItem`, one undo step, nothing changed: no step); a page of
  Windows' Settings as an "open" target (`"ms-settings:<page>"`, the
  page's name only, picked from a list of about twenty: display, sound,
  Bluetooth, network, text size, Windows Update …); a switch for following
  Windows' text size (`"followTextScale"`, through the bar's tweak); the
  card says how many items it does not show; Tab reaches its buttons, the
  arrow keys move between them, each says what it does to a screen reader
  and a failure is read out. Only the keys of an item's kind are kept. No
  kind runs a program the user names with arguments, nor reads a switch's
  state from one: a card is a click away for anyone at the keyboard and a
  layout travels, so a program of one's own goes in a shortcut the "app"
  kind starts. Limits: 20 cards, 24 items each, 60 characters a name.
  Tests: `controlcenter` (`myOwnCardsEditing`).
- **Glass and the system's wishes** (2026-12-03): `"glassTint"` (0 clear
  .. 1 tinted) in the layout; the surface keeps the opacity at which text
  stays readable (4.5:1) over any wallpaper. Windows' Transparency effects
  off → fully tinted, high contrast → the system's colours, Animation
  effects off → no animations (the Apps widget's bounce too; its red dot
  stays). `USHELLNT_SYSTEM_PREFS=no-transparency,high-contrast,no-animations`
  forces them for development. Gloss's light blue is a little darker so
  white text passes. Checked live in the Windows VM: Transparency effects
  and Animation effects (Settings → Accessibility → Visual effects) and
  high contrast (Left Alt+Left Shift+Print Screen) change the dock at once.
- **Text size** (2026-12-12, code, not yet built on Windows): Windows'
  Accessibility → Text size (`HKCU\Software\Microsoft\Accessibility`
  `TextScaleFactor`, 100–225 %) is `Theme.textScale` (1.0–2.25), read
  with the system's other wishes and again when that key changes or
  Windows broadcasts `WM_SETTINGCHANGE`. Every font size is written
  `Math.round(13 * Theme.textScale)`; icon-font glyphs, icons and single
  glyph buttons (✕, +, ») keep their size. Text on the bars and in the
  bar widgets themselves uses `Theme.barTextScale`, the same kept to 1.5:
  at 2.25 a 30 px menu bar would need about 70 px and stop being a bar.
  The bars grow with it instead of clipping - the menu bar by its size's
  share (30 → 45 px at 1.5), the dock, sized by its icons, by 12 px at
  1.5 - and the widgets' popovers and every panel use the full factor.
  The application font (controls with no size of their own) follows too.
  "Follow Windows text size" in every bar's Tweaks (the layout's
  `"followTextScale"`, default on, left out of the file when on) turns it
  off: one undo step, refused while the layout is locked.
  `USHELLNT_TEXT_SCALE=1.5` sets the factor for development and tests.
  Tests: `barsettings` (`textScaleGrowsCards`, `followTextScaleTweak`),
  `widgets` (`barGrowsWithTextScale`).
- **Hide automatically** (2026-12-11, code, not yet built on Windows): a
  bar in `"mode": "autohide"` - or with "Hide automatically", the first of
  the Tweaks in its card (`surface/autoHide`, one undo step, refused while
  locked; on: "autohide", off: "reserve" again) - slides off its edge and
  leaves a 2 px strip (`AutoHide`, autohide.cpp). The window keeps its
  place and size; a window mask leaves only the strip, so the windows under
  the rest get the clicks, and the content is moved off the edge. The
  pointer resting on the strip 150 ms brings it back, 600 ms after it left
  it goes again - not while a popover or menu of the bar is open (a window
  whose transient parent is the bar), while a panel opened from the bar is
  open (Control Center, the task manager: `Shell.openPanel(id, from)` /
  `togglePanel(id, from)` name the bar, else the bar with the keyboard or
  under the pointer counts - `Panels::holds()`; the 600 ms start again when
  it closes), while the bar has the keyboard
  (Win+T, Win+B), in edit mode, or for 1.5 s after an app asks for
  attention (windows/1 `attentionRequested`; only bars with the apps; the
  host listens to the one windows replica, which outlives a provider
  restart, looks again on each reconnect and retries a few times while
  there is none). While it slides away only the part still on screen takes
  clicks (`AutoHide::slideMask`); coming out, the whole window. Over
  a full-screen app the bar stays away; only the pointer pressed against
  the edge for 400 ms shows it (the cursor is polled every 100 ms, only
  while a full-screen app is on). The slide takes `Theme.motion.normal`;
  with animations off it jumps. It reserves nothing: the AppBar is
  registered without a position and as the edge's auto-hide bar
  (`ABM_SETAUTOHIDEBAREX`; Windows' own auto-hidden taskbar on that edge
  keeps it, then the bar hides unannounced). Reserve, overlay and autohide
  change in place, without building the bar again. Any other `"mode"`
  (a typo, a newer version's) is read as "reserve", with one warning per
  value in the log (`Layout::fromJson`).
- **Glass that holds up** (2026-12-11, code, not yet built on Windows):
  the gloss, the reflection and the environment tag's tint lighten the
  glass where the text sits, so they count too (`Theme::glassPlan`): the
  surface's opacity rises a hundredth at a time until text keeps 4.5:1
  (secondary text 3:1) with them on top; when even solid is not enough the
  gloss and the reflection fade, then the tint - solid in the theme's own
  colour. A text whose lightness lies inside what may be behind fails
  (black and white each passing is not enough). A bar in `"mode":
  "reserve"` has only the wallpaper behind it (`Surface.mode`), so its
  GlassSurface measures the picture under itself (`Theme.backdrop`: read
  once per file at 256 px, "Fill" mapping, 2nd-98th percentile; again only
  when it moves, resizes or the wallpaper changes) and may be clearer over
  a calm picture; overlay, autohide and popovers assume anything behind.
  `Theme.glass.shownGloss`, `shownReflection`, `contrast`, `solid` and
  each GlassSurface's `surfaceAlpha`, `contrast`, `solid` say what was
  chosen. Icons stay as they are: nothing recolours, masks or tiles them,
  and the glass samples none (a guard in tst_glass).
  Solid on its own says why (`Theme::solidReason`, `glassOver()`'s and
  `Theme.glass`'s `solidReason`, GlassSurface's `solidReason`): high
  contrast, transparency effects off, the energy saver (new: Windows'
  battery/energy saver is a system wish like transparency off, read from
  `GetSystemPowerStatus` and again on `WM_POWERBROADCAST`), the user's
  full tint, colours that never hold ("theme"), or a backdrop no clearer
  glass can take; the Glass slider's line says it in words. The text halo
  is put on each slot (`WidgetSlot.halo`, `haloStrength`), never on one
  holding app icons (the apps widget, the tray), so icons get no halo
  around them; the dock and the menu bar no longer layer whole strips.
- **Glass slider, wallpaper floor, Gloss text glow** (2026-12-11, code,
  not yet built on Windows): the bars' settings card has a "Glass" slider
  (`GlassSlider.qml`, clear → tinted): the bars follow a drag
  (`Shell.previewGlassTint`), letting go saves `"glassTint"` as one undo
  step (`Shell.setGlassTint`, whole percent; arrow keys save once they
  stop); a shaded part of the track and a line ("Kept at least N % tinted
  so text stays readable") show `Theme.tintFloorOver(lo, hi)` over the
  bar's measured wallpaper (`Theme.glass.tintFloor`: over anything). The
  wallpaper is read on the thread pool (256 px, cached by path and mtime;
  `Theme.backdrop` says `reading` until then and `glassRevision` goes up
  when it is in), per screen (`IDesktopWallpaper`, matched to `QScreen`
  by the monitor's device name), placed by its position (fill, fit,
  stretch, tile, center at its own size and the screen's pixel ratio,
  span over the virtual desktop) with the desktop's colour around it; a
  desktop of one colour is known, a slideshow is anything. Gloss: over a
  busy backdrop (more than 3:1 from its darkest to brightest part, or
  anything) GlassSurface's `textGlow` puts a soft halo behind the menu
  bar's and the dock's slots (`TextHalo`, a MultiEffect shadow on a layer
  that exists only while it is on; not on slots with app icons); none when
  the glass is solid, in Game
  mode (`Shell.quiet`), without transparency, in high contrast, under the
  software renderer, or while the dock magnifies.
- **One look from the first frame** (2026-12-11, code, not yet built on
  Windows): `WindowLook` prepares every window the shell opens of its own -
  panels, the sandbox's window, the trial bar, the kiosk prompt, the mode
  pill. A framed window clears to the theme's `background` (a QQuickView's
  default is white) and follows a theme change; its title bar takes the
  theme's dark mode, caption and text colour (DWM 20, 35, 36; Windows 10
  takes only the first); a frameless card clears to transparent. Each stays
  cloaked (`DWMWA_CLOAK`) until its first frame has been swapped, at most a
  second, and a kept panel shown again is cloaked again, so neither a white
  window nor its last use shows for a frame. File pickers stay Windows' own
  (the modern Explorer dialog, in the system's light/dark); there is no
  other dialog. `tests/tst_windowlook.cpp` grabs every panel's first frame
  in a light and a dark theme, and checks every other window the shell
  shows - the bars, a widget's popover, an app's menu, the Control
  Center, a toast, the OSD - is shown already clearing to the theme's
  background or to transparent (never Qt's white), with no white first
  frame in a dark theme (no black one in a light).
- **A layout per monitor** (2026-12-03): each surface in the layout says
  where it goes - `"screens": "all"`, `"primary"`, `"others"` (every screen
  no other surface names), or one screen by name (`\\.\DISPLAY2`), model or
  serial number; the last two survive monitors plugged in in another order.
- **Bars kept to their monitor** (2026-12-11, code, not yet built on
  Windows): `"screens": { "serial", "manufacturer", "model", "name",
  "device", "x", "y" }` is one monitor, found by serial, then manufacturer
  and model (the nearest to x, y when two are alike), then name, then
  device name; another unit's serial never counts as it. While it is away
  the bar waits and comes back with it (`"otherwise": "primary"` shows it
  on the main screen meanwhile); when every bar waits, they all show on the
  main screen - never nothing on screen. Screens added, removed or a new
  main screen: only the bars that must move are built again. The bar's
  menu has "Show this bar on": every screen, the main screen, "Only
  <monitor>" (writes its identity, one undo step) or screens without a bar
  of their own. Older layouts (a string, or a number - the n-th screen)
  read as before. `tests/tst_monitors.cpp`.
- **The tray, clock and calendar on every screen** (2026-12-11, code, not
  yet built on Windows): a bar on every screen (`"screens": "all"`, as every
  preset has it) carries all of its widgets on each; the default layout
  starts on the main screen and offers the others once (above). A widget
  in a slot may say `"screens": "primary"`
  (the main screen only) or `"others"` (every screen but the main one;
  with a single screen it shows there, so it never vanishes everywhere);
  `"all"` is the default and is written as no key. Edit mode's tile menu
  has "Show on" (with several screens, or while kept to some), one undo
  step; a new main screen or a screen more or fewer moves such widgets.
  A widget with nothing to show takes no room, unless it says
  `"showEmpty": true`, which `Shell.addWidget` writes for what the user
  adds: then its dimmed sign stays on the bar and its tip says what it
  waits for (`widget.glyph` and `widget.waits` in its manifest); "Hide when
  empty" in its menu and in edit mode turns that off. Edit mode shows every
  empty widget with a dashed edge and its name (short of room, the sign
  alone, the name under the pointer: no widget leaves the bar for it), and the list of widgets
  says of each whether it would show something on this computer now.
  Where things open: a widget's popover (the clock's calendar, the tray's
  overflow) next to the widget that was clicked, so on its screen; an
  app's tray menu at the pointer; notices, the OSD and panels on the
  screen with the pointer. Apps that ask where their tray icon is
  (Shell_NotifyIconGetRect, for their flyout) are told the place the user
  touched it last, on any screen, for 30 s after; otherwise Explorer
  answers as before. `tests/tst_monitors.cpp`.
- **Settings pages and the bars' settings** (2026-12-11, code, not yet
  built on Windows): a plugin's `settings` in its manifest become a page
  (SettingsForm: switch, list, number box, text field; ↺ back to the
  default) - "Settings of this bar…" in the bar's menu, "Settings…" on a
  widget's tile in edit mode. `Shell.surfaceSettings` / `widgetSettings`
  read it in the manifest's order, `setSurfaceSetting` /
  `setWidgetSetting` check a value against the manifest (type, options,
  kept within minimum and maximum) and save it as one undo step. A bar's
  own settings now change in place: its QML gets the new `settings`, the
  edge it reserves follows its `thickness`, nothing is built again. What
  people otherwise patch the taskbar for, as settings: an exact height in
  pixels (dock 32-128, menu bar 20-64) besides S/M/L, the icon size (the
  shelf grows to hold it; with an exact height the icons are kept within
  it), icons magnified under the pointer on the dock (140 %, the picture
  only, growing away from the edge, kept to what the window holds, never
  with reduced motion; the icons beside it grow less and all make room, so
  none lies on another, the one pointed at stays under the pointer and the
  glass is drawn longer: `IconWave`), the mouse wheel anywhere on a bar turning the volume
  (a widget that uses the wheel takes it first; not in edit mode), and
  the taskbar's labels (the apps widget's own page). Widgets get the bar's
  `barIconSize`, `edge` and `magnify`. `tests/tst_barsettings.cpp`.
  ◐ (2026-12-11, code, not yet built on Windows) **Tweaks**: the ones
  people look for first in one place, at the top of the bar's card -
  settings an official manifest marks `"tweak": true`, from the bar
  (height, icon size, magnify and how much, the wheel turning the volume,
  apps in the middle or at the start) and the widgets on it (the apps'
  combining, labels, Start button, middle click and wheel, the clock's seconds; a second
  clock's rows say "(2)"). `Shell.tweakSettings` lists them with keys
  `bar/<key>` or `widget/<id>/<key>`, `setTweak` saves one where it lives
  (one undo step, refused while locked, in kiosk or safe mode, as the
  rest); the bar's own list below leaves them out. New: the dock's
  `appsAt` ("start": the bar and islands shapes put the apps right after
  the start group, a classic left-aligned taskbar) and the apps widget's
  `showStart`, `middleClick` ("close": the middle click closes the app's
  top window; Win+Shift+n still opens a new one) and `wheelCycles` (the
  wheel over a button goes through its windows in id order; off, the wheel
  goes on to the bar). Ctrl+click on an app goes to its next window in
  either style. They live in the bars' settings, so a preset's "bars" part
  carries them; the "look" part does not.
- **Sleep, sessions, displays, full screen** (2026-12-11, code, not yet
  built on Windows): SystemEvents hears sleep and resume (also modern
  standby), lock and unlock, RDP and console connects, the desktop resized
  and the clock set, on a hidden window of its own; after a burst it waits
  1.5 s (`USHELLNT_RESYNC_SETTLE_MS`) and the host resyncs once: bars
  matched to the monitors again, each shown at its edge at its size and
  topmost unless a mode or a full-screen app hides it, the system's
  settings read again, providers that stopped while asleep started again.
  `Shell.woke(reason)` tells clocks (and the weather after a resume) at
  once; `ushellnt msg resync` does it all by hand. A bar follows the size
  and scale of the screen it is on now, also after Qt moved it; every bar
  is a registered AppBar (only a reserving one sets a position), so an
  overlay bar hides for a full-screen app too and comes back placed for the
  screen as it is then; after Explorer restarts a bar a mode hid stays
  hidden and a hidden bar's new thickness waits until it is shown.
  `tests/tst_matrix.cpp`, the manual list in `docs/test-matrix.md`.
- **Tray** (`ushellnt.widget.tray`, `tray/1` from `ushellnt.win.tray`,
  2026-12-03): the provider hosts the notification area next to Explorer the
  way the prototype proved - its own `Shell_TrayWnd` that apps reach first,
  every message passed on to Explorer (its tray and the AppBar keep
  working), `TaskbarCreated` broadcast so running apps add their icons
  again. Icons as PNGs in the state folder, white-only ones marked and
  tinted on light surfaces (a Canvas, so the software renderer can too),
  blinking after 4 icon changes in 3 s, hidden icons left out, balloons as a
  signal. The widget: pinned icons on the bar, the rest behind a chevron in
  a popover with a pin button each (pins in `tray.ini` in the state folder,
  through `Shell.setState`); left, right, middle, double click and the wheel go to
  the app. `tray/1` is a list property, not a model: icons change often.
  Checked in the Windows VM: all four icons (Safely Remove Hardware,
  volume, OneDrive, Windows Security), Explorer's white icons tinted, pins
  kept across restarts, OneDrive's flyout and menu on a right click,
  Explorer's Safely Remove menu on a left click, Windows Security's menu
  (after the fix below); Explorer's own tray keeps working beside it.
  Windows Security answers TaskbarCreated with NIM_MODIFY only, so its
  callback message was never seen and clicks went nowhere; such an
  incomplete NIM_MODIFY is now answered "failed" (not passed on), and the
  app adds its icon again in full. Not checked: an app running as
  administrator from a non-elevated shell, blinking (needs a chat app).
- **Widget sandbox** (`ushellnt-sandbox`, 2026-12-03, Linux): one widget
  in a window - a surface in layout mode `"window"` over a black-to-white
  backdrop - with the real host underneath. Saving QML/JS reloads the
  surfaces (`Host::reloadSurfaces`, services stay); saving plugin.json
  restarts the host. See [docs/writing-widgets.md](../docs/writing-widgets.md).
- **AppBar** (checked in the VM 2026-12-02): after Explorer restarts,
  maximised windows still stop above the dock; a fullscreen app hides it and
  it comes back afterwards; switching the scale 100 % → 125 % → 100 % resizes
  the dock and its reserved band with it; so does a change of resolution
  (1280×800 → 1792×1344 → back, 2026-12-03), and icons, the drawn speaker
  and text stay sharp at 150 % and 175 %. Not checked: a cancelled log-off.
- **Without Explorer** (`core/host/noexplorer.{h,cpp}`,
  `core/host/wallpaper.{h,cpp}`, `AppBar::strips`, 2026-12-23): notices that
  no Explorer has the desktop and gives back the bars' room, the wallpaper,
  the Win+ keys and the way to start Explorer again; what was tried and what
  stays missing: [docs/system-changes.md](../docs/system-changes.md),
  "Without Explorer". `ushellnt msg explorer` says whether it runs,
  `explorer start` starts it.
- **Deployment** (`core/host/policy.{h,cpp}`, `Policy::read()` at the
  start): an administrator's rules from HKLM\Software\Policies\uShellNT -
  LockLayout (DWORD), DefaultLayout (a layout file), Settings (JSON of
  layout values), DisablePlugins (REG_MULTI_SZ) - or, on Linux,
  /etc/xdg/ushellnt/policy.json with the same in camelCase;
  `USHELLNT_POLICY_FILE` names such a file on any platform (tests). The
  settings (and "locked") are laid over the user's layout by the editor
  (`LayoutEditor::setForced`): `json()` shows them, edits to them are
  ignored, the user's file never gets them - so kiosk mode can be a policy
  too, and then cannot be left with the code. Disabled plugins are taken
  out after discovery, with why. A user without a layout gets the
  policy's DefaultLayout, else the machine's layout.json
  (%ProgramData%\uShellNT, /etc/xdg/ushellnt; `USHELLNT_MACHINE_DIR`),
  else the built-in one; the first change saves it as theirs. `ushellnt
  msg policy` says what was read. Examples: tools/deploy/policy-example.reg
  and .json. Portable mode (`ShellState::usePortable()`, in the shell and
  the guard): a file "portable" next to the program puts settings, state
  and the user's plugins in <program>/data and exports the folders to the
  processes it starts. Not in the Store package: `ShellState::packaged()`
  (GetCurrentPackageFullName; `Shell.packaged`, `USHELLNT_PACKAGED=1|0`
  pretends) says the program runs with a package identity, its folder is
  read-only, and Windows keeps its writes to %LOCALAPPDATA% and HKCU in the
  package's private copy (docs/research/2026-12-store-policy.md; the
  package: tools/msix-windows.cmd, packaging/windows/AppxManifest.xml.in).
  Not yet: the registry side checked in the Windows VM.
- The user's settings folder (layout, presets, colours, icons)
  comes from one place, `ShellState::configDir()`; `USHELLNT_CONFIG_DIR`
  points it elsewhere - the tests that write there set it, because
  `XDG_CONFIG_HOME` does nothing on Windows and a test run in the VM had
  saved its presets in the real folder (2026-12-05).
- The host is a library (`ushellnt_host`) the tests link; all 8 tests pass
  on Linux (the VM last ran 7, before the sandbox).
- **Tests** (`tests/`): `workspaces` - the widget on a made-up list
  (this screen's, click, wheel, the menu, the rename card, hideEmpty, no
  room when empty), then the real provider against made-up Hyprland
  sockets, an i3 IPC server, a GlazeWM WebSocket, a komorebic script and
  KWin on a private D-Bus - never the user's own desktop; `widgets` has the next meeting - a made-up
  calendar, the countdown, Join with the link from the description, the
  mock's microphone shown while in use and muted, unmuted on a second click -
  the security shield - hidden while
  all is well, red, yellow, Open - the office widgets - a made-up
  office, Connect, Reconnect, Cancel, no room with nothing to show - and the machine widget - a made-up
  machine, the tag rules in order, the card's facts, "only the tag";
  `welcome` - once on a first start, not
  again; `msg keys` with a scratchpad's key, `msg missing` naming a plugin
  that could not be read, the panel at a page, a preset tried from it, none
  in kiosk mode; `deployment` - the policy's default layout, the
  machine's, the user's first change; the policy's settings winning and
  kept out of the user's file, the lock, a plugin turned off, `msg
  policy`; kiosk mode from the policy; portable mode; `kiosk` - on a running shell with the mock's
  windows/1.2, dry run: the set-up panel (an app ticked, codes that differ,
  a wrong hour, then on, the panel gone); on with a code (only its hash in the layout),
  locked - no edit mode, unlock, panels or scratchpads; its app started
  and started again after it closed; the apps widget with its apps only,
  following a change of them, all apps back after it; a reset now and at a set minute; a
  wrong code refused, the right one and the prompt leave; five wrong codes
  lock it out; `layoutio` - the desktop as a preset, the export
  (no secrets, commands, addresses or paths, and it says so; its scheme
  and presets), the Redact rules, the import (free names, on trial,
  back), a plain layout, a broken one, the lock, the panel; the YAML
  reader and what it refuses, a YASB configuration mapped (a custom
  widget listed, its commands nowhere, colours from styles.css), its
  import on trial and back, anchors refused, the panel's card; `scratchpads` - through `ushellnt msg scratchpad`
  on a running shell with the mock's windows/1.2: started, placed, put
  away, back, to the front, started again after it closed;
  `apps-widget` also has progress and badges -
  the mock's windows/1.1, the most pressing of two windows, the badge's
  tooltip, both gone with the window - and recent files - a made-up
  desktop file (with two actions: the tasks) and recently-used.xbel, the menu's first items, opening
  one, a file used later appearing; `presets` - built-ins name installed plugins only,
  parts on trial kept or back, the look live, where settings come from, a
  user's change put back, the time running out, the gallery; `modes` - Cinema, Game and Presentation (its pill and timer, after a crash) on a running shell in a
  dry run (docks hidden and back, the pill, the menu bar kept, animations,
  the power plan, a change by the user kept, switching, quitting, after a
  crash); `bugreport` - a running shell writes its report
  from QML and from `msg bug` (files, secrets removed, the log, each bar); `privacy` - the privacy provider fed a made-up
  list and the widget (pills, tooltip, the list, the settings call); `core` also runs the "Get apps" panel's `winget.js` on winget's text (spinner, cut ids, `show` fields) and the clock's `ical.js` in a JS
  engine (repeats, exceptions, moved and cancelled events); `mpris` (Linux) - the MPRIS provider and Now
  Playing against a made-up player on a private dbus-daemon, never the
  user's session bus; `core` (manifests, version ranges, registry, layout) and
  `apps-widget` — the Apps widget on two virtual screens with a mock provider
  (`test.mock`: windows/1 and apps/1) and real mouse events: pins, grouping,
  screens, taskbar style (combine never/full/always, titles hidden per app
  and kept, the combined button's window list, both monitors follow a
  change), dragging buttons (pins move, a running app gets pinned, a drag is
  not a click), activate/minimise/cycle, menu, provider crash.
  `panels` - Command, processes/1, task manager. `widgets` -
  battery, volume and disks with the mock's audio/1 and power/1, the menu
  bar with the dock, the command palette (a scheme, an app and a panel
  by a few letters, frecency with nothing typed), brightness (the mock's two monitors: this screen's,
  the wheel, the card; the real Linux provider on a made-up backlight),
  fonts (the choice in the layout and undone, a font
  file installed into a test folder, the panel's mono filter), the script widget with real commands (text, JSON, a
  failure, a click), `ushellnt msg` through the real client (answers,
  edit mode, a panel, a scheme, errors, no shell), the mixer and the device switch with the mock's two
  devices and two apps, Now Playing with the mock player, the calendar card
  with an .ics served on 127.0.0.1, the net gate, the
  weather from a made-up Open-Meteo on 127.0.0.1 (and refused by the gate), the dock's three shapes, the accent from the
  wallpaper or the layout, edit mode (remove with a click, undo/redo, a drag, move,
  add, the bar's right-click menu, the file on disk after each step) (a test
  never changes the real volume; the real audio provider is only read), the
  real power provider on a made-up `/sys/class/power_supply`.
  `USHELLNT_TEST_SHOTS=<folder>` saves pictures of the dock.
  `menus` - speed as a feature: the bar's menu, an app's menu, a taskbar
  button's window list, the volume, calendar, brightness, Now Playing and
  tray popovers, Start's own menu (where the Start button shows), the
  command palette and the Control Center, each opened from a real click
  (or `msg palette`) on a dock with the mock; the time to the first frame
  of its window, one cold open (under 400 ms: QML compiled, window made)
  and then the median of five, which must be under 100 ms. A framed panel
  made on every open (the plugin index) is a window, not a menu: held to
  400 ms each time. `USHELLNT_SPEED_SLACK=<factor>` widens every budget on
  a slow machine (1.5 when it is unset and `USHELLNT_TEST_SLOW` is above 1,
  as in the VM); `USHELLNT_TEST_NUMBERS=<folder>` writes the times to
  `menus.json` with the system, Qt, the renderer, the budgets and the
  factor.
  `palette` - the palette that learns: `rank.js` in a bare QJSEngine (the
  order of matches and uses, the decay, what `record()` keeps: forgotten,
  aged, capped), then the palette with two command plugins
  (`tests/commands`): uses read from the state dir and written back, a
  plugin's entries and its search, jobs that work, fail and are stopped
  from the palette, each ending in a notification, a plugin without the
  `processes` permission refused, `msg notify` and `msg jobs`.
  `search` - the search itself: what the index is asked and a browser
  started with, the groups and the bold letters, then with the real files
  provider in a made-up folder (`USHELLNT_FILES_FAKE`; what it would open
  goes to `USHELLNT_FILES_OPENED`): files under the rest, the signs, recent
  and Clear, the actions, the preview, the switches, the index turned off.
- **Guard**: `ushellnt-guard <host options>` starts the host and restarts
  it after a crash; the taskbar comes back within a second. After three
  quick crashes the shell starts in safe mode (official plugins, the
  default dock, a banner naming the plugin that was loading).
- **Replace the taskbar**: `"replaceTaskbar": true` in the layout hides the
  Windows taskbar while the shell runs (auto-hide on, so apps get the space
  back) and restores it on quit or, through the guard, after a crash. Off
  in the default layout and every preset: the user turns it on from the
  welcome's Start page ("Windows' taskbar", on trial) or the layout. Turned
  off by an edit, `msg reload` or safe mode, it comes back at once - also
  one left hidden by a run that was killed (`Host::syncTaskbar`).
- **What stays after the shell**: the guard gives back what a shell gone
  for good left on the screen - the taskbar, a mode's power plan and
  presentation settings, windows a scratchpad hid
  (`core/common/leftovers.h`) - and registers for Windows' restart after a
  Store update. `ushellnt msg cleanup [now]` lists, or undoes, what stays
  outside the shell's folders (sign-in start, installed fonts). The whole table:
  docs/system-changes.md.
- On a crash the host prints the call stack with files and lines (Windows,
  from the `.pdb`) and writes it to `%TEMP%\ushellnt-crash.txt`.
- **Safe on hardware nobody saw** (docs/known-limits.md): the plain look
  (`plainlook.h`: solid glass, no blur, no motion in safe mode, in software,
  on a CPU device or with slow frames; the layout's `"effects": "always"`),
  bars left on no screen placed again or moved to the primary
  (`screenrescue.h`, `Host::keepBarsOnScreen`), safe mode on request
  (`msg safe-mode`, exit code 77; the guard's key Ctrl+Alt+Shift+F11;
  `ushellnt-guard --safe-mode`; `GuardPolicy::startRequest`), and
  the problem report's `summary.txt` for the issue form (docs/support.md).

Not yet: other global shortcuts, translations of the panels, QML providers, the user's choice of provider, telling providers
when a consumer leaves, settings storage, popovers, edit mode, the soft
sandbox, autostart.

## Build and run

```sh
cmake -S . -B build -G Ninja
cmake --build build
./build/bin/ushellnt --plugins plugins --plugins themes
```

Useful options: `--list-plugins`, `--layout <file>`, `--theme ushellnt.theme.gloss`,
`--colors nord` (or `catppuccin-mocha`, a `.json` file, `theme`),
`--grab <folder>` (render every surface into PNGs and quit).

On Windows: `tools\build-windows.cmd [Qt folder] [output folder]` (MSVC from
Visual Studio 2022 or its Build Tools; Qt 6.8+ for msvc2022_64). It builds and
runs the tests; the program is `<output>\bin\ushellnt.exe`. The Store
package is built for x64 and ARM64: `tools\package-windows.cmd [x64|arm64]`,
then `tools\msix-windows.cmd -Arch <arch>` and `tools\msix-bundle.cmd`
(tools/README.md).

Tests need no display — they render offscreen on two virtual screens (also
when a test program is run by hand: it picks the offscreen platform itself):

```sh
cd build && ctest -j "$(nproc)" --output-on-failure
```

Each test runs in its own folders (`test-data/<test>`: state, config,
reports) with its own control socket, so they run side by side;
`tst_widgets` is one ctest entry per test function (`widgets.<function>`,
`ctest -L widgets` for all of them). On a slow machine (a virtual machine, a
busy build host) stretch the timeouts: `USHELLNT_TEST_SLOW=3` in the
environment when CMake configures, or `-DUSHELLNT_TEST_TIMEOUT_SCALE=3` -
ctest's limits and the tests' own waits for a condition grow three times,
what they check stays the same (`cmake/UShellNTTests.cmake`,
`tests/testtime.h`). `tools\build-windows.cmd` runs as many tests at once as
there are processors; `set CTEST_PARALLEL_LEVEL=1` runs them one by one.
