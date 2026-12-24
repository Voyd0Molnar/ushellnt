# Roadmap

The order follows what users of other taskbar replacements ask for most —
see [docs/research/2026-11-user-needs.md](docs/research/2026-11-user-needs.md).
The tray is the most requested and the riskiest part, so it is proven first.

How to read the marks (brought up to date on 2026-12-22): ✅ done; ◐ done but
for what the text names; ✂ or ✗ built and taken out again for 1.0. Done means
written and covered by tests that run green in a Windows 11 virtual machine
(168 that day, one of them left out as always). "Gone through live" says
more: it was used on that machine's desktop. What no virtual machine can
show - graphics cards, batteries, physical monitors, touch screens - is in
[docs/known-limits.md](docs/known-limits.md). What is left for 1.0 is listed
[under 1.0](#10--release).

## 0.0 — prototypes (throw-away code, Windows 10 and 11)

Questions that decide the architecture, each answered by a small program.
The Windows ones are in [prototypes/win32](prototypes/win32/README.md)
(first run on Windows 11, 2026-11-27 — findings there):

- ✅ **Tray host** (Windows 11): emulating a tray host works next to Explorer
  — icons, tooltips, clicks and menus; UI Automation stays a fallback.
  Still to check: Windows 10, blinking, elevated apps.
- ◐ **AppBar per screen**: reserving, Explorer restarts, fullscreen, a scale
  change, a resolution change and the guard work; the taskbar's space only
  comes back with auto-hide. Still to check: two monitors with mixed DPI,
  sleep/wake.
- ✅ **Foreground rights**: `AllowSetForegroundWindow` from the host is
  needed and enough.
- ✅ **Crisp icons**: the shell API is sharp at every size and handles Store
  apps; the dock checked at 150 % and 175 % (2026-12-03).
- ✅ **Services across processes in QML** (2026-11-27, Linux): static repc
  replicas, one frozen `.rep` per minor version —
  [prototypes/service-handle](prototypes/service-handle/README.md).

## 0.1 — a dock that works

Started 2026-11-28: the host finds and checks plugins, reads the layout,
puts the dock on every screen with widgets in its slots, and themes it from
tokens (Liquid and Gloss). The service registry works: providers run in their
own process, start on demand and come back after a crash; the first one
(`sysstats`) feeds a system monitor widget. The Apps widget shows the open
windows (dock and taskbar styles) and activates them, also with Win+1…0. The guard restarts a crashed
shell, gives the taskbar back and falls back to safe mode. Built and run on
Linux and Windows 11 — see [core/README.md](core/README.md).

- ✅ Core: plugin host, service registry, surfaces, layout, Liquid theme, guard.
- ✅ **One bar per monitor**, each with its own layout (`"screens"`:
  "primary", "others", or a screen by name, model or serial number); window
  list filtered to the bar's monitor or showing all.
- ✅ Dock surface, Apps widget (pinned + open windows), Start button, Win+1…0.
- ✅ About 10 system widgets: clock, CPU, RAM, network, disk, battery, volume.
  ✅ Clock, CPU/RAM/network, disks, battery, volume (2026-12-03; `audio/1`,
  `power/1`). Volume's slider pops up in its own window until popovers come.
- ✅ Sharp icons at every DPI: 128 px from the shell, only ever scaled down
  (up to ~290 %); checked at 150 % and 175 % in the VM.
- ✅ Widget sandbox for developing widgets on Linux (2026-12-03):
  `ushellnt-sandbox <folder>`, reload on save - docs/writing-widgets.md.
- ✅ A light task manager and an admin panel (Windows 11 Settings style), as
  panel plugins (2026-12-02). The admin panel was removed for 1.0
  (2026-12-16, the user's decision): Windows' own Settings, Services and
  Event Viewer do the same, and its elevated actions were a Store question
  (docs/research/2026-12-cut-candidates.md).
- ✅ Colour schemes as JSON over any theme, applied live; Catppuccin, Nord,
  Rosé Pine, Gruvbox, Tokyo Night built in (2026-12-03).
- ✅ Glass with a clear-to-tinted slider and a readable backing for text;
  follow Windows' transparency, high contrast and animation settings
  (ARCHITECTURE.md, "Visual principles").
  ✅ (2026-12-03) `"glassTint"` in the layout; the surface never goes below
  the opacity that keeps text at 4.5:1 over a black or white wallpaper;
  Windows' settings followed live. (2026-12-22) The slider is in each bar's
  settings, a bar that reserves its edge measures the wallpaper behind it,
  and Gloss puts a soft glow behind its text. The refraction shader (Cheap
  glass) is not made.

## 0.3 — tray and daily use

- **Tray**: pick icons to pin, the rest in a popover, blinking and badges,
  tray on every monitor.
  ✅ (2026-12-03) Provider and widget work: pins, popover, clicks and menus,
  blinking, white icons tinted. The Linux StatusNotifierItem host too
  (host of the desktop's watcher, or the watcher itself). (2026-12-11)
  `tray/1.1`: badges on the icons. dbusmenu menus wait for the Linux port.
  (2026-12-16) Balloons as the shell's notifications removed for 1.0:
  balloons go on to Explorer, as without the shell.
- **Taskbar mode** of the Apps widget: windows ungrouped, with titles, next to
  the dock mode.
  ✅ (2026-12-03) Combine never / when full / always, a combined button's
  window list, names off per app or for all (icons only), buttons dragged
  to a new place (pins too), a flashing button for attention; checked in
  the Windows VM.
  ✅ (2026-12-22) Live window previews on hover: a card per window over the
  dock's or taskbar's button (the core's WindowPreview item; Windows draws
  the picture), "previews": false turns them off.
- Menu bar surface, edit mode, popovers, Gloss theme.
  ✅ (2026-12-03) Menu bar (compact widgets, floating option), `Popover`
  (placed away from the bar's edge, kept on the screen) and Gloss's glow,
  shelf reflection and orb Start done and checked in the Windows VM.
  ✅ Edit mode (2026-12-03): tiles to drag, remove and move to any bar,
  + adds from the catalogue, undo / redo, saved at once. Each widget's
  settings open from its tile.
- **Islands** layout: separate floating capsules for Start, apps and widgets.
  ✅ (2026-12-03) The dock's "style": dock (one centred shelf), bar (the
  whole edge, a classic taskbar) or islands (a capsule per group; an
  empty group has none, edit mode shows them with their +).
- Accent colour from the wallpaper (optional).
  ✅ (2026-12-03) The layout's "accent": theme (default), system (Windows'
  accent colour), wallpaper (its strongest vivid hue, made bright enough;
  read again when the wallpaper changes) or a colour. High contrast still
  wins.
- Now Playing, weather, calendar with events (Google, Outlook, iCloud, ICS),
  week start from the regional settings.
  ◐ (2026-12-03) Now Playing done: the widget and its card, MPRIS on Linux
  (tested against a made-up player on a private D-Bus), Windows' media
  sessions (GSMTC). Weather done (Open-Meteo, behind the new net gate).
  Calendar done for iCalendar addresses (Google, Outlook, iCloud "secret
  address"), weeks from the regional settings, repeats, events in
  their own time zones (Outlook's names too). Not made: OAuth sign-in for
  Google / Microsoft accounts (needs registered client ids), local .ics
  files.
- **Audio**: per-app mixer, output device switch; mouse wheel changes any
  widget with a value (volume, brightness).
  ◐ (2026-12-03) `audio/1.1`: the mixer (each app's volume and mute) and
  the output device switch in the volume popover, on Linux (pactl) and
  Windows (Core Audio sessions, IPolicyConfig). Brightness (2026-12-03):
  `brightness/1` with DDC/CI and WMI on Windows, backlight + logind on
  Linux, a widget with the wheel and a slider per display - the VM has no
  dimmable display, so Windows is built but not tried on real hardware.
- **Commands and IPC**: `ushellnt msg …` from scripts and shortcuts.
  ✅ (2026-12-03) A local socket / named pipe for the same user only;
  ping, version, edit, undo, redo, panel, colors, theme, reload, widgets,
  start, quit; `ushellnt-msg` and, on Windows, `ushellnt.com` beside the
  GUI exe so a command prompt gets the answer and the exit code. The
  shell's own keys can be changed (docs/shortcuts.md). Not made: a
  widget's own commands in `msg`.
- **Script widget**: the output of a command shown as a widget.
  ✅ (2026-12-03) Text or Waybar-style JSON (text, tooltip, class,
  percentage), an interval, a command on click; PowerShell / sh through
  the core's logged Command.
- **Software from winget, simply**: a "Get apps" panel like a small store -
  search, the app's name, publisher and description, one Install button,
  progress. Source agreements are accepted by the user only, never on
  their behalf. (Updates in one place were the admin panel's, removed for
  1.0.)
  ✅ (2026-12-03) The "Get apps" panel: search, the app's publisher,
  description, homepage and licence, Install with progress; terms are
  left to the user (a terminal opens). (2026-12-16) Categories, installed
  apps marked and updates shown, the icons of apps that are installed. No
  screenshots and no icons from publishers' sites: winget has none, and
  asking the sites would tell them who looks.
- **KDE Plasma colour schemes** for the UI: any `.colors` file (System
  Settings > Colours; ~/.local/share/color-schemes) is a colour scheme of
  ours, by path or by name.
  ✅ (2026-12-03) Converted on load and watched like ours; the mode follows
  its window background; dim inactive text is brought up to 3:1. All 145
  schemes installed on the development machine convert; 5 stay unreadable
  on glass because their own text is.
- **Terminal and PowerShell theming**: the active colour scheme goes to
  Windows Terminal as a JSON fragment (its Fragments folder - the user's
  `settings.json` is never edited) and to PowerShell as PSReadLine colours
  (a profile snippet the user adds once); optionally an oh-my-posh or
  Starship theme in the same colours. Follows scheme changes live.
  Also from KDE: a Konsole colour scheme (`.colorscheme`, its 16 ANSI
  colours) as it is, and a terminal palette derived from a Plasma `.colors`
  scheme when there is no Konsole one.
  ◐ (2026-12-03) `"terminal": "auto"` in the layout derives a 16-colour
  palette from the colours on screen (the scheme's own red, green, yellow
  and accent where their hue fits, every colour 3:1 on the background, the
  text 7:1), or a Konsole `.colorscheme` is taken as it is; written as the
  Windows Terminal fragment scheme "uShellNT", a PSReadLine snippet and a
  Konsole scheme, again on every colour change. Checked in the Windows VM:
  the fragment follows the scheme at once, Windows Terminal picks it up
  only when it starts again (not live - WT reads fragments at start);
  PowerShell 5.1 gets its colours one by one (its PSReadLine 2.0 lacks
  InlinePrediction).
  ✗ (2026-12-16) Removed for 1.0, the user's decision: it wrote into other
  programs' settings (the Windows Terminal fragment, a `$PROFILE` line),
  which is not a shell's job (docs/research/2026-12-cut-candidates.md).
- **Fonts**: choose the UI and mono fonts (tokens `fonts.ui`, `fonts.mono`)
  in Settings; a font panel that lists installed fonts with a preview and
  installs font files or Nerd Fonts for the user only (no administrator
  rights: the per-user font folder).
  ✅ (2026-12-03) The fonts panel (installed families, fixed-width filter,
  preview, interface / code buttons), the choice kept in the layout
  (undoable, `ushellnt msg font`), font files installed for the user only.
  ✂ (2026-12-16) Nerd Fonts downloaded and unpacked by the panel itself:
  cut for 1.0 (built, then taken out). A Nerd Font the user installs in
  Windows shows up in the panel like any other; the two bundled fonts stay.

## 0.4 — nothing missing from the taskbar

What replacing the Windows taskbar must not take away; neither lumabar nor
Seelen UI lists any of it (docs/research/2026-12-differentiators.md).

- **Progress and badges** on the apps' buttons (downloads, copies,
  unread counts): the `ITaskbarList3` calls apps make, received the way
  Cairo's ManagedShell does (`TaskbandHWND` on our `Shell_TrayWnd`). Always
  in "replace the taskbar" mode; next to the Windows taskbar only as an
  option, since there is one receiver.
  ✅ (2026-12-03) `windows/1.1` with progress and badges by window; the
  Windows provider takes ITaskbarList's calls while Explorer's taskbar is
  hidden and passes on what it can; while it shows, they go to Explorer -
  also through the tray provider's Shell_TrayWnd, which had swallowed
  them. The dock and taskbar draw them; tested on Linux with the mock,
  checked in the Windows VM in both modes. (2026-12-16) In the window list's
  rows too, also for Narrator; next to Windows' own taskbar in the GitHub
  edition only (the Store edition says why not).
- **Thumbnail buttons** (play / pause / next of media players) under the
  window preview - Cairo does not have them.
  ✅ On the preview's card, and for a finger from the app's menu; tested
  with a made-up player, not gone through live with a real one.
- **Jump lists**: recent and frequent files per app
  (`IApplicationDocumentLists`), later pinned items and the apps' own
  tasks (the `AutomaticDestinations` / `CustomDestinations` files).
  ✅ (2026-12-03) `recent/1` and `ushellnt.recent`: recent files on top of
  the apps' menus, from the app's jump list and the Recent folder on
  Windows, recently-used.xbel on Linux; tested on Linux, checked in the
  Windows VM with Notepad. recent/1.1 (2026-12-04): the apps' own tasks
  and categories (CustomDestinations on Windows, desktop actions on
  Linux); tested on Linux, checked in the Windows VM with Edge's tasks.
  (2026-12-16) `recent/1.2`: pinned files on top, each file with its
  type's icon.
- **Network and radios**: the taskbar's network button and its quick
  settings - the connection, Wi-Fi networks and joining them, the Wi-Fi
  and Bluetooth switches - from documented APIs only.
  ◐ (2026-12-16) `network/1`, `ushellnt.win.network` (NetworkInformation,
  the Native Wifi API, Windows.Devices.Radios; the `radios` and `location`
  capabilities) and the widget, in the default layout; tested on Linux with
  a mock provider. (2026-12-22) Used in the Windows VM on its wired network,
  in the default bars and the Control Center. Not seen: real Wi-Fi and
  Bluetooth (the VM has neither) and the 24H2 location prompt. Not made: a
  Bluetooth device list, a Linux provider.
- **Privacy indicators**: microphone, camera and location in use, with the
  app's name and a link to its permission. Explorer's own microphone icon
  is not a tray icon we receive, so without this "replace the taskbar"
  loses it. ConsentStore (`LastUsedTimeStop` = 0) plus Core Audio capture
  sessions, read without opening a stream.
  ✅ (2026-12-03) `privacy/1`, the provider (ConsentStore + Core Audio
  capture sessions on Windows; pactl and /dev/video on Linux) and the
  widget, in the default layout; tested on Linux, checked in the Windows
  VM with a test ConsentStore key (it has no microphone or camera).

## 0.5 — open the plugin API

- ✅ Public plugin API with permissions (docs/plugin-api.md); `ushellnt new`,
  `check`, `install` and `remove`.
- **`workspaces/1`**: Windows virtual desktops, GlazeWM, komorebi.
  ◐ (2026-12-05) `ushellnt.workspaces` and its widget: Windows virtual
  desktops (Explorer's registry key, IVirtualDesktopManager for the windows
  on each, Ctrl+Win keys to switch and make one), GlazeWM 3 (its WebSocket),
  komorebi (komorebic), and on Linux KDE Plasma (KWin on D-Bus), Hyprland,
  sway and i3; each tested against a made-up server of its own protocol.
  Checked in the Windows VM (2026-12-05): the desktops on the dock, "New
  workspace", a click and the wheel switch, a desktop closed by Windows
  leaves the widget at once. Not seen: GlazeWM and komorebi running for
  real. Not possible: renaming Windows' desktops and moving other apps'
  windows between them (no public API). GNOME and X11 wait for the Linux
  port.
- **Activities** above virtual desktops: "Code", "Meeting", "Game" - each
  remembers its own bars, scratchpads, windows (which apps, where) and
  actions (a mode, an audio device, do not disturb where Windows allows).
  Switching an activity changes the context of work, not only the desktop
  number: its windows come back, the others' step aside, its bars and
  shortcuts take over. Built on `workspaces/1`, presets and modes; safe
  apply covers the switch.
  ◐ (2026-12-05) `Activities` in the core, the layout's "activities", the
  bar's menu "Activities", `ushellnt msg activity` and the widget
  `ushellnt.widget.activities`: a preset's parts, a mode, a workspace, the
  apps' windows (the others' hidden, its own back, missing ones started),
  the default audio device and its own scratchpads, all put back by "None";
  the first switch that changes the bars or look on trial.
  ✂ Removed for 1.0 (2026-12-16, the user's choice: a light, reliable shell
  first): the core, the widget, the presets panel's form and `msg activity`
  are gone; a layout that has "activities" loads without them. Modes stay the
  one switch.
- ◐ **AI usage**: a widget and popover with the usage and limits of Claude,
  ChatGPT / OpenAI, Gemini, GitHub Copilot and others - tokens or cost this
  month, how much of a plan's limit is left and when it resets. API keys go
  through the `secrets` permission; subscription tools that keep local usage
  logs (Claude Code, Codex) are read from those. One `aiusage/1` interface,
  a provider per service. Done: `aiusage/1.0`, the provider
  `ushellnt.aiusage` with Claude Code's local logs (tokens per model this
  month, each answer once, never the text), the widget with its card.
  (2026-12-11) Codex's local logs too (`$CODEX_HOME` or `~/.codex`,
  `sessions` and `archived_sessions`; format checked against Codex
  0.171's own logs). (2026-12-16) `aiusage/1.1`: cost and plan limits, the
  OpenAI and Anthropic usage APIs with keys in the core's secrets store,
  Codex's limits as percentages; an older Codex is said to be too old, not
  counted twice. Not gone through live with a real key. No provider yet for
  Gemini or GitHub Copilot.
- **Command palette** that learns: ranked by what the user actually
  starts and how recently ("frecency"), with commands, and background jobs
  that report their result in a notification when they finish.
  ✅ (2026-12-03) Apps, windows, panels and the shell's commands (the same
  as `ushellnt msg`), fuzzy match plus frecency, Ctrl+Alt+Space on
  Windows. ✅ Command plugins (kind "command") add their own results; jobs
  end in a notification; remote hosts. (2026-12-22) Four small ones next to
  the calculator: characters by name, sums with dates, a colour in other
  notations, the pages of Windows' Settings. Then a timer ("10 min tea"),
  the clipboard's text changed or counted, the version information copied.
- Lock layout, import/export of layouts and themes.
  ✅ (2026-12-04) Lock, export to one file (secrets removed; with its own
  colour scheme and presets) and import (on trial, names kept apart), from
  the presets panel, the bar's menu and `msg layout`; tested on Linux.
  Themes are plugins and travel as their folder (a plugin installer comes
  with the plugin index).
- **Presets made of parts**: a whole desktop in one choice - bars and their
  shapes, layout, theme, colour scheme, accent, shortcuts - in a gallery
  with previews, and composed from parts: "the bar from Gloss, the colours
  from a dark preset, the shortcuts from my profile". A settings view shows
  where each setting comes from (which preset, which part) and what the
  user changed on top, with a reset per setting.
  ✅ (2026-12-03) Bars and look as parts, seven built-in presets, the
  user's own in <config>/presets, the gallery panel with where each
  setting comes from, "changed by you" and "Put back"; tested on Linux.
  ✅ The desktop saved as a preset (2026-12-04). ✅ The shell's keys as a
  third part (2026-12-16): a key the shell refuses is named, a policy wins.
  ✅ Preview pictures (2026-12-04): each preset drawn as a small screen in
  its colours (theme, then scheme, then accent) with its bars where they
  sit and in their shapes; a look-only preset on the bars of today.
- **Safe apply**: a change that can leave the user stranded - a whole
  preset or scene, the bars on another monitor, the monitors' arrangement -
  shows a preview and a countdown, "Keep, or back in 15 s"; without an
  answer everything returns as it was (the layout editor's undo plus the
  settings it touched).
  ✅ (2026-12-03) `Trial`: presets go on trial with the bar and the
  countdown, from the panel and `msg preset`. (2026-12-16) A bar moved to
  another monitor too; the trial waits until Windows' arrangement of the
  monitors settles and goes back when a monitor it is about is unplugged
  (tested with made-up screens).
- **Scratchpad for any window**: a shortcut brings a chosen window - a
  terminal, notes, a messenger - over the current work (started if it is
  not running), the same shortcut hides it again; several scratchpads,
  each with its own key, size and place. Windows Terminal's "quake mode"
  does this for itself only. Limit: a window running as administrator
  cannot be moved by a shell that is not.
  ✅ (2026-12-04) The layout's "scratchpads" with a key each and `ushellnt
  msg scratchpad`; `windows/1.2` places and hides windows (given back when
  the provider ends or after a crash); tested on Linux with the mock,
  checked in the Windows VM with Notepad and File Explorer.
  (2026-12-11) A window chosen by its title ("title": text in it, with or
  without "app"); they slide in and out (not when Windows' animations are
  off), and the bars' menu lists them.
- **Modes that give everything back**: "Cinema" (do not disturb as far as
  Windows lets us, dock hidden, night light off, no sleep) and "Game"
  (shell animations and polling off, the power plan for performance, the
  dock does not pop out). Whatever a mode changes is recorded first and
  restored exactly when it ends, also what the user changed meanwhile.
  ◐ (2026-12-03) Cinema (bars but menu bars hidden with their edges
  given back, an end pill, awake) and Game (animations off, performance
  plan, awake), from the bar's menu and `ushellnt msg mode`; undone in
  reverse, the user's own changes kept, the power plan put back after a
  crash. (2026-12-11) Game asks the widgets for quiet: downloads and polling
  wait. Windows' do not disturb is read and night light's page opened,
  neither is set (no documented way). Not seen: the power plan on a real
  machine (High performance may not exist with Modern Standby).
- **Bug report bundle**: one shortcut saves a screenshot, the logs, the
  versions and the settings to a local folder for the user to attach;
  nothing is sent.
  ✅ (2026-12-03) "Report a problem…" in the bar's menu and `ushellnt msg
  bug`: versions, system, screens, plugins, services, the layout without
  secrets, the last 2000 log lines, guard log, crash stack, bars and
  screens, in Documents\uShellNT reports\<time>. (2026-12-16)
  Ctrl+Alt+Shift+B does it, with a summary.txt on top.
- **freedesktop.org standards on Windows** (yes, heresy):
  ✂ (2026-12-16) All four cut for 1.0: Linux habits on a Windows-first
  shell. Icon themes and icon packs (`msg icons`, the layout's
  "iconTheme"), sound themes ("soundTheme", `msg sounds <theme>`, Qt
  Multimedia), desktop-entry launchers (`Launchers`, "launcherPins") and
  cursor themes (`Cursors`, `msg cursors`, `SetSystemCursor`) are gone; a
  layout or preset that still names one of those keys loads, the key
  ignored. The shell's own themes and the Linux plugins (ushellnt.linux.*)
  stay. Two pieces came back the same day: the shell's sounds, now played
  through Windows' own sound scheme (`Sounds`: PlaySoundW with Windows'
  system events, `Shell.playSound`, `msg sound` / `msg sounds on|off`,
  the layout's "shellSounds") - no sound files, no decoder; and the stable
  `IconTheme` QML API as a shim that gives the app's own icon.
- **Widget from a description**: "show my GitHub CI status" becomes a QML
  widget in the sandbox, with a local model or the user's own API key; the
  user sees the code and the permissions it asks for before it is added.
  Not started.
- **Profiles that switch themselves**: by monitors connected, power source,
  a full-screen app, a projector. They change our own layout and modes;
  Windows' do not disturb is only read (turning it on needs Microsoft's
  approval or undocumented calls).
  ✂ Built (2026-12-03 to 2026-12-11), then removed for 1.0 (2026-12-16, the
  user's choice): rules that change the layout by themselves, the built-in
  Presentation profile and `msg profile` are gone; "profiles" and
  "autoPresentation" in a layout are ignored. The presentation mode is
  started by the user.
- **Soundtrack**: remembers what the user listens to in which app
  (`media/1` and the active window, kept locally) and offers to put the
  usual record back on when that app opens and nothing is playing.
  ✂ (2026-12-16) Removed for 1.0: not core, and it watched the front app
  once a minute.

## 0.6 — at work: offices, IT, kiosks

Things office workers and administrators need every day and no other
shell offers (docs/research/2026-12-differentiators.md, "Praca").

For offices:
- **Next meeting**: from the calendar, with a countdown and one Join button
  (Teams, Zoom, Meet links found in the event); a microphone mute for the
  whole system (the default capture device), shown while a call holds the
  microphone.
  ◐ (2026-12-05) `ushellnt.widget.meeting` and `audio/1.2`: the countdown,
  Join from the event's link, the microphone muted for every app (Core
  Audio / pactl). (2026-12-16) Events in their own time zones;
  Ctrl+Alt+Shift+M mutes the microphone. OAuth calendars: not made, as
  with the clock.
- **VPN**: connected or not, connect and disconnect the user's Windows VPN
  connections.
- **Network drives**: mapped drives that are disconnected shown in red,
  reconnect with one click.
- **Printers**: the default printer's state (offline, paper, jam) and its
  queue, cancel a stuck job.
  ◐ (2026-12-05) VPN, network drives and printers: `office/1`
  (`ushellnt.office`: RAS, WNet and the spooler on Windows; nmcli, fstab
  and CUPS on Linux) and three widgets that take no room until there is
  something to show; tested on Linux with a made-up office, checked in the
  Windows VM (a remembered drive unavailable, Print to PDF, a dummy VPN
  connection). Password expiry, Caps Lock and the layout: see the keyboard below.
- **Password expiry** of a domain account ("expires in 5 days", change
  now); Caps Lock / Num Lock and the keyboard layout on laptops without
  lights.
  ◐ (2026-12-05) `keyboard/1`, provider `ushellnt.keyboard` (Windows: the
  lock keys' toggle state, the input languages and the one in the window
  in front, switched by WM_INPUTLANGCHANGEREQUEST; the domain password's
  age against the domain's maximum from a domain controller, hourly, on a
  thread; Linux: the keyboard LEDs only) and widget
  `ushellnt.widget.keyboard` - "Caps", "Num off" (asked for), "PL" with a
  menu, "Password: 5 days" (red from 3; a click opens the Windows Security
  screen). Fine-grained password policies are read too. Not seen: a password
  in a real domain (the VM is in none).
- **Where my day went**: time per app from the active window, kept only on
  this computer, off by default, never sent.
  ◐ (2026-12-05) `timeuse/1`, provider `ushellnt.timeuse` (the window in
  front every 5 s, not after 2 minutes idle, not the shell or the lock
  screen; a JSON file per day in the state folder, 30 days) and widget
  `ushellnt.widget.timeuse`; tested on Linux with a made-up app in front.
  Not gone through live in the Windows VM. Linux: no way to know the
  window in front on Wayland in general.
- **Presentation**: a projector or a duplicated screen hides the shell's
  own notifications, keeps the computer awake and offers a timer.
  ◐ (2026-12-05) the "presentation" mode: Windows' presentation settings
  (notifications, screen saver), kept awake, a timer pill; started by a
  built-in profile when a screen is duplicated; the shell's own notices
  wait while it is on. Gone through live in the Windows VM (2026-12-22):
  Windows gives its presentation settings to laptops only and answers with
  a message box elsewhere, so on a PC without a battery the mode leaves
  them alone and says that Windows' notifications still show; settings
  the user had on already stay on. The screen saver stays away, the
  timer starts again with a click, a crash leaves nothing on. Still to
  do: a projector that extends the desktop, a real duplicated screen (the
  VM has one screen).
  (2026-12-16) Started by the user only: the built-in profile went with
  the self-switching profiles (removed for 1.0).

For IT:
- **This machine at a glance** (what BGInfo puts on the wallpaper): host,
  user, domain, IP, uptime, last boot, Windows build, a pending reboot.
  ◐ (2026-12-11) `machine/1.1`: the model, the build alone, when the user
  signed in, gateways, DNS servers and why a restart waits, on the "This
  machine" card; tested on Linux against a made-up system (tst_machine).
  The Windows side is built and its tests run in the VM.
- **Environment tag**: a coloured label and bar tint per machine or remote
  session ("PROD" in red on a production server over RDP).
  ◐ (2026-12-05) `machine/1` (`ushellnt.machine`, Windows and Linux) and
  the "This machine" widget: the name with a tag from rules on the name or
  a remote session, a dot for a pending restart; the card with user,
  domain, addresses, system, uptime and Copy. Tested on Linux with a
  made-up machine, checked in the Windows VM. ◐ (2026-12-11) the bar tint
  (Theme.environmentColor on the dock's and menu bar's glass, light, none
  in high contrast; a bar's "tint" and the widget's "tintBars" turn it off)
  and the last logon (`machine/1.2`: Linux from wtmp, Windows from the
  logon session's LastLogonInfo). Tested on Linux (tst_envtag,
  tst_machine), now in the Windows VM as well.
- **Security state**: Defender, firewall, BitLocker, updates waiting.
  ◐ (2026-12-05) `security/1` (`ushellnt.security`) and a shield widget,
  shown while something is off or needs a look: Security Center's
  antivirus, the firewall per network type, BitLocker on the system drive
  (a shell property, no administrator), Windows Update's waiting updates
  on a thread of their own; on Linux clamd, the firewall services, LUKS
  under /, checkupdates / apt / dnf. Tested on Linux with made-up checks,
  checked in the Windows VM (Defender, firewall, no BitLocker, 5 updates).
- **Remote hosts** in the command palette: `~/.ssh/config`, saved `.rdp`
  files, WSL distributions, Hyper-V VMs and Docker containers with their
  state.
  ◐ (2026-12-05) `remotes/1`, provider `ushellnt.remotes`: SSH config hosts
  (Include followed, patterns left out), .rdp files in Documents and on
  the Desktop, `wsl -l -v`, `docker ps -a`; in the palette they open a
  terminal with ssh / wsl / a shell in the container (a stopped one
  started first) or Remote Desktop. Tested on Linux with a made-up home
  folder. (2026-12-11) Hyper-V machines, for a user who may list them (the
  Hyper-V Administrators group). Not seen: real hosts of each kind.
- **Deployment**: a machine-wide default layout and locked settings set by
  an administrator (policy registry keys), an MSI for Intune / GPO, and a
  portable mode.
  ◐ (2026-12-05) `core/host/policy.{h,cpp}`: HKLM\Software\Policies\uShellNT
  (LockLayout, DefaultLayout, Settings as JSON, DisablePlugins; Linux
  /etc/xdg/ushellnt/policy.json) - the policy's settings laid over the
  user's layout, unchangeable and never saved in it (kiosk mode can come
  from there too); the machine's layout.json for users without one;
  `ushellnt msg policy`; examples in tools/deploy. Portable mode: a
  "portable" file next to the program. No MSI: the Store package for
  managed machines (docs/deployment.md).
  ✅ (2026-12-22) The registry side checked live in the Windows VM on the
  installed package: values in both hives, changes and their removal
  applied without a restart, a layout for everyone, the example .reg file,
  the template in Windows' Group Policy editor. Fixed on the way: the
  Settings window shows what the policy sets as "Set by your organisation"
  and does not offer it; looking for a policy leaves no empty key behind;
  `ushellnt msg edit` names the policy; the template's text on the kiosk
  code. Open: on a domain or through Intune, which needs one.

**Kiosk mode** (required): for shops, receptions, schools and production
lines, also on Windows Pro, where Microsoft's Shell Launcher is not
available and its multi-app kiosk had problems on 24H2.
- A locked layout: no edit mode, no right-click menus, no settings.
- Only the allowed apps in the apps widget and the palette; an allowed app
  that closes is started again; the Windows taskbar stays hidden.
- Windows key and the shell's own shortcuts off; leaving kiosk mode needs
  an administrator's code, set when it is configured.
- A reset at a set hour or after idle time (close the apps, start the
  allowed ones again).
- Honest about its limits: the shell is not a security boundary on its own,
  so the kiosk set-up also applies Windows' own restrictions (a standard
  account, policies) and says which it could not apply.
- ✓ (2026-12-05) `core/host/kiosk.{h,cpp}`: the layout's "kiosk", `ushellnt
  msg kiosk on|off|reset|limits`, the code prompt (Ctrl+Alt+Shift+K), the
  lock, apps started again, resets at an hour, after idle or on demand,
  per-user policies on request, the limits report; tested on Linux (dry
  run). The apps widget shows only the allowed apps, no Start (the
  palette is a panel: none in kiosk mode); the set-up panel
  `ushellnt.panel.kiosk`.
  Gone through live in the Windows VM (2026-12-22): set up in the panel, the
  taskbar and the Windows key gone, the closed app started again, a reset on
  demand and after a minute without input, five wrong codes and the wait, the
  right code, everything back. Fixed on the way: Downloads, the Recycle Bin,
  tray icons and the network's card led out of the kiosk's apps (no link
  opens now, and the services refuse what starts or changes something else);
  the installed apps were missing the first time the panel opened; the "Turn
  kiosk mode on" button lay out of sight on a low screen; the idle reset
  stopped for good after 49.7 days without a restart. The desktop's own icons
  and menu still open things: said in the limits, with IT's policies for it.
  Not seen: the same with a standard account and Windows' policies set.

## 0.8 — polish

- ✅ Control Center with plugin cards and cards of the user's own,
  notification history, own OSD for volume and brightness.
- ✅ Wallpaper-derived palette for Liquid (the layout's "glassColour", the
  preset "From the wallpaper").
- ✅ **One Settings window** (2026-12-19): every page in one place, search
  for a single setting.
- ✅ **Touch** (2026-12-22): a tap is a click, a hold a right click, a swipe
  scrolls. Gone through live in the Windows VM with injected touch: Windows'
  own mouse clicks after a finger closed what had just opened, a tap on the
  clock opened its menu over its card; mended (docs/touch.md). Not seen: a
  real touch screen.
- ◐ Performance budget checked on low-end hardware; sleep/wake, DPI change,
  z-order and fullscreen test matrix. The matrix has its tests
  (docs/test-matrix.md); no low-end or real hardware yet.
- ◐ **Lightness shown with numbers**: memory and CPU at rest measured on the
  same machine next to other shells, published with the method; only what
  is measured is claimed. The method and the script are ready
  (docs/lightness.md); the measuring needs a real machine, not the VM.
- ✅ **Plugin index** with permissions shown as plainly as on a phone.
  Done: the panel `ushellnt.panel.plugins` (in the palette and
  `ushellnt msg panel`) lists every installed plugin - what it is, its
  version and systems, running or why not - and each permission in plain
  words ("Connects to api.example.com", "Reads files in your Documents
  folder"); `PluginIndex` gives QML the list. A switch turns a plugin off
  or on: the layout's `"disabledPlugins"`, one undo step, refused while the
  layout is locked; at once, but for a service that was off since the start
  (its widgets find it after a restart). The bars the layout shows, the theme in
  use and the index itself cannot be turned off; what the administrator's
  policy turned off cannot be turned on. Plugins are added, removed and put
  back there, or with `ushellnt install` and `remove`. No online index: the
  Store does not allow an app to download code (policy 10.2.2).

- ✓ **First start**: a short welcome - pick a look (a preset), what is
  missing (providers, permissions), the keys - and a cheat sheet of every
  shortcut on one key.
  (2026-12-05) `ushellnt.panel.welcome`, once for a user with no layout
  of their own (<state>/welcome.ini), never in kiosk mode or under a
  locked layout: the presets as pictures to try, `ushellnt msg missing`
  (services and providers not working, plugins not loaded), `ushellnt msg
  keys` (the shell's keys, the layout's scratchpad keys, the mouse,
  Windows' own desktop keys); Ctrl+Alt+Shift+H, `msg welcome [page]` and
  the bars' menu open it again. (2026-12-16) "Missing" names the
  permissions plugins asked for. (2026-12-22) Gone through live in the
  Windows VM with empty settings: every page, a look and the hidden
  taskbar on trial and back, start at sign-in on and off, a second start
  without the welcome. Found and mended there: services still starting
  called missing, the bundled font drawn thin, no icon on the windows.

## 1.0 — release

- ✅ **Signing and updates by the Store.** The Store signs the package and
  updates it. The GitHub edition is a zip: not signed, with no updater of
  its own (decided 2026-12-11).
- ✅ **Licence**: the Store's own (`core/host/storelicence.h`), read but
  limiting nothing until a price and a trial are chosen.
- ✅ **Store package**: one application, the certification kit passes
  (2026-12-22) with one optional warning about Windows in S mode
  (packaging/store/README.md).
- ✅ **Windows notifications in our notification centre** (history, search,
  rules): `UserNotificationListener` needs a package identity, which the
  package gives. Checked live from the installed MSIX (2026-12-22).
- ◐ **ARM64** build next to x64: the scripts for it are written; built and
  run nowhere yet (it needs Qt for ARM64 and such a machine).
- ◐ **winget** (and Scoop) packages: the manifests are written (GitHub
  edition); the publisher and the addresses in them wait for the release.
- ✅ Translations: en, pl, de, da, ru - the interface and every plugin's
  names and settings (`tools/check-manifests.py` asks for all five). The
  German, Danish and Russian ones still want a native reader.

What is left for 1.0:

- In the virtual machine: the tour over several monitors
  (`tools/winvm/screens-tour.ps1`), which needs the virtual display driver
  installed again; the Store's screenshots, which need an activated Windows.
- For the maintainer (packaging/store/README.md has the whole list): a
  support address, the privacy policy at a public address, price and trial,
  native readers, the forms in Partner Center and the upload.
- Shipped as known limits unless somebody can try them
  (docs/known-limits.md): graphics cards, batteries, physical monitors, a
  touch screen, ARM64, Windows 10, a domain or Intune.

## Later

- Linux port (layer-shell) — an addition, not the target market.
- ✅ Import of a YASB configuration (already in: "From YASB…" in the presets
  panel): its bars and widgets mapped to our slots, a list of what has no
  counterpart. lumabar and Seelen UI cannot be imported (one is closed, the
  other's format is undocumented).
- Global app menus in the menu bar (experimental).
- ✅ User-defined control cards (already in: "Add my own card" in the
  Control Center's "Arrange").
- OAuth sign-in for Google and Microsoft calendars, a Bluetooth device list,
  widgets from a description.

## Experimental

- ◐ **Workspace grid** (as in KDE Plasma): virtual desktops laid out as a grid
  (2×2, 3×3 …) instead of a row, with wrap-around - moving right from the
  last column comes back to the first, the same up and down. Keyboard
  (Ctrl+Win+arrows in the grid) and the mouse wheel on the workspaces
  widget move in two dimensions. An **overview** shows the whole grid at
  once - four desktops in a square for 2×2 - with live thumbnails of their
  windows; a click switches, dragging a window moves it to another desktop.
  On Windows the desktops stay Windows' own virtual desktops (the grid is
  how the shell arranges and navigates them), through `workspaces/1`; the
  grid's size and wrap-around are settings. Experimental because Windows
  has no public API for virtual desktops (the undocumented
  IVirtualDesktopManager internals change between builds) and Explorer's
  Win+Ctrl+Left/Right stay linear.
  In the workspaces widget's settings, off by default: columns, wrap-around,
  the keys, and the overview. Not made: live thumbnails in the overview and
  dragging a window to another desktop (no public API).
