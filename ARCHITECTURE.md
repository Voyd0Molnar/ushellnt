# µShellNT architecture

This document fixes the shape of the program before the first line of code.
Everything here is a decision unless it is listed under
[Open questions](#open-questions).

## Goals

1. **Survivability.** No plugin can take the whole shell down, and the Windows
   taskbar always comes back, whatever crashes.
2. **Extensibility.** Every visible part and every data source is a plugin,
   built on the same public SDK that third parties get.
3. **A better interface than a web view.** Native Qt Quick rendering, a
   material-based theme engine, cheap glass, an idle cost close to zero.
4. **Ring 3 only.** No administrator rights, no drivers, no patching of
   Explorer or of Windows files.
5. **No adverts, nothing online unasked.** The shell never shows an advert,
   a "suggestion" from a partner or a news feed, and sends nothing to the
   network the user did not ask for: the palette's search looks through
   what is on this computer (apps, windows, commands, panels, launchers,
   the user's own remote hosts) and never goes online - no web results, no
   telemetry. Only a widget whose job is online data (weather, a calendar
   feed) reaches out, to the hosts its manifest names, through the net
   gate ([Trust](#trust-and-permissions)), and only once the user added
   the widget or gave it the address (the clock reads no calendar until
   given one). A problem report is a folder the user sends themselves.

## Non-goals (for 1.0)

- Replacing `explorer.exe` as the Windows shell. µShellNT runs next to it.
- A Start menu of its own. The Start button opens the system Start.
- A hard security sandbox for third-party QML (see [Trust](#trust-and-permissions)).

## The pieces

```
┌──────────────────────── ushellnt.exe (host) ────────────────────────┐
│  Plugin host ── Service registry ── Layout ── Theme engine          │
│  Surfaces (AppBar / layer-shell)   Base services (settings, secrets,│
│  WindowPreview, popovers            scheduler, net gate, i18n, log) │
│                                                                     │
│  QML plugins: surfaces (dock, menu bar) · widgets · themes ·        │
│               QML providers · command providers                     │
└───────▲──────────────────────────────▲──────────────────────────────┘
        │ Qt Remote Objects            │ process handle + heartbeat
┌───────┴──────────────────┐   ┌───────┴────────────────────────────┐
│ ushellnt-provider.exe    │   │ ushellnt-guard.exe                 │
│ one per native provider  │   │ restores the taskbar, restarts the │
│ (win.windows, win.media) │   │ host, counts crashes → safe mode   │
└──────────────────────────┘   └────────────────────────────────────┘
```

### Host — `ushellnt.exe`

One process with one `QQmlEngine`. It owns everything that must live next to
the windows on screen:

- **Plugin host**: finds plugins, reads and validates their manifests,
  resolves `requires`, starts providers, loads QML entries, unloads plugins.
- **Service registry**: maps an interface (`media/1`) to the provider chosen
  for it and hands consumers an object for it (see
  [Services](#services)).
- **Surfaces**: windows glued to a screen edge (see [Surfaces](#surfaces)).
- **Layout**: which widget instances sit in which slot of which surface, per
  profile.
- **Theme engine**: tokens and material components (see [Themes](#themes)).
- **Base services**: settings, secrets, scheduler, network gate, i18n, logs.
  These are in-process C++ singletons exposed to QML as the `UShellNT` module,
  not plugins — every plugin needs them and they must not fail separately.
- **Primitives that must be in the host's process**, because Windows ties
  them to the window that shows them: `WindowPreview` (DWM thumbnails need
  the destination HWND), AppBar registration, popover windows.

### Native providers — `ushellnt-provider.exe --plugin <id>`

Each native provider plugin (a shared library) runs in its own small process
by default. It publishes the services it provides with Qt Remote Objects over
a local socket. If it crashes, only its services go away; the host restarts
it with back-off (1 s, 2 s, 4 s … up to 60 s).

A provider may ask for `"process": "in-process"` in its manifest when it is
too chatty for IPC. Only official or user-trusted plugins get that.

### Guard — `ushellnt-guard.exe`

A tiny process with no Qt Quick. It starts the host and watches its process
handle.

- When the host exits for any reason — crash, kill, update — the guard
  **shows the Windows taskbar again** (`Shell_TrayWnd`,
  `Shell_SecondaryTrayWnd`) unless the host said it is restarting.
- It restarts a crashed host.
- It counts consecutive crashes within 30 s of start-up. After **three**, the
  next start is in **safe mode**: core plus the default dock only, with a
  banner naming the plugin that was loading or running last. Five crashes in
  ten minutes, however long each run lasted, do the same. If safe mode
  crashes that way too, the guard gives up and leaves the taskbar on.
- A frozen host is a crash too: the host's **watchdog** (a thread of its
  own) stops a script that has held the GUI thread for 10 s (that plugin's
  widgets become error tiles), and after a minute without an answer writes
  the GUI thread's stack to `%TEMP%\ushellnt-crash.txt` and exits with 76.

How they talk (all through files in the state folder, `%LOCALAPPDATA%\uShellNT`,
so it survives a crash of either):

- **Exit codes**: 0 = the user quit (the guard ends too), 75 = restart me
  (not counted as a crash), 76 = the watchdog ended a frozen host (a crash),
  78 = cannot start with this configuration (the guard ends, no retries),
  73 = another shell already runs in this session (the guard ends and
  touches nothing), anything else = a crash. A restart asked for in safe
  mode starts the shell normally: that is how the user leaves safe mode. The host's output goes
  to the guard's log.
- **`activity.txt`**: the plugin the host is loading right now; the guard
  reads it after a crash and passes it to safe mode (`--blame`).
- **`taskbar.txt`**: the taskbar's auto-hide setting from before the host
  hid it; whoever restores the taskbar puts it back and deletes the file —
  the host on quit, the guard after a crash, or the next guard start if
  both died.
- **`guard.log`**: what the guard saw (it has no console), with the host's
  output; past 2 MiB it becomes `guard.log.1` and a new one starts.
- **One guard and one host per sign-in**: each holds a named mutex in the
  session's namespace (`Local\uShellNT-guard-<session>`,
  `Local\uShellNT-host-<session>`, `core/common/singleinstance.h`). A
  second guard (the Start menu entry clicked while the shell runs, the
  sign-in task and Windows' restart after an update at once) ends at once;
  a second host exits with 73.
- **The host watches its guard** (`core/common/guardwatch.h`). The guard
  passes its process id (`USHELLNT_GUARD_PID`); the host believes it only
  of its real parent, started before it (so a reused id or another
  process cannot pose as the guard), and waits on that process. Killed in
  Task Manager or crashed while the shell runs - not at sign-out, not
  while the shell quits (the guard always follows the host, never the
  other way round) - the host starts a new guard 1.5 s later in **adopt
  mode** (`USHELLNT_ADOPT_HOST`, the host's id, checked the same way):
  it passes the single-instance check (the old guard's mutex went with
  it), starts no shell and watches the running one, taking over from
  there - a crash brings the taskbar back and the shell again, quit ends
  it too. At most 3 new guards in 10 minutes. Both are done, not one or
  the other: adopt mode keeps crash recovery and safe mode; and a host
  with no guard watching (started by hand, or no new guard took) gives
  the taskbar back itself as it dies - in its exception filter, on
  `abort()` (`qFatal`, `std::terminate`) and before the watchdog ends it
  (`setCrashHook`, `core/common/crashlog.h`). Best effort: a crashed
  process may not manage it, so the guard stays the real answer. The
  host's output after its guard died is not logged (its pipe went with
  the old guard); the new guard logs its own.

## Plugins

### Kinds

| Kind | Code | What it does |
|---|---|---|
| `provider` | native library or QML/JS | implements one or more service interfaces |
| `widget` | QML | UI only; gets its data from services |
| `surface` | QML | a bar or panel that places widget slots (dock, menu bar, Control Center) |
| `panel` | QML | a window opened on demand with `Shell.openPanel()` (task manager, Settings) |
| `theme` | JSON tokens + optional QML | the look of every material |
| `command` | QML/JS or native | results for the command palette |
| `language` | `.qm` files | translations for the core and other plugins |

The dock and the menu bar are `surface` plugins like any other. The core only
provides the edge window they live in.

### Manifest

Every plugin is a folder with a `plugin.json` described by
[sdk/schema/plugin.schema.json](sdk/schema/plugin.schema.json). It names the
plugin (`id`, `name`, `version`, `license`), what it needs from the core
(`api`), what it `provides` and `requires`, its `permissions`, its `entry`
point and its `settings`.

IDs are lowercase dotted names. `ushellnt.*` is reserved for official plugins.

### Lifecycle

1. **Discover**: scan the plugin folders (official, user, development).
2. **Validate**: schema, `api` range, platform, duplicate IDs. An invalid
   plugin is listed in Settings with the reason and never loaded.
3. **Resolve**: pick a provider for every required interface; a plugin whose
   hard requirement has no provider is listed as "waiting for …".
4. **Start providers**, then **load surfaces**, then **instantiate widgets**
   from the layout.
5. **Unload** in reverse order. Widgets get `Component.onDestruction`;
   providers get a stop request and 2 s before they are killed.

Plugins can be enabled, disabled and updated while the shell runs.

## Services

### Interfaces

A service interface is a name plus a version, e.g. `media/1.0`. Every version
is a frozen Qt Remote Objects `.rep` file in
[sdk/interfaces/](sdk/interfaces/) — properties, signals, slots, enums and
models — with the version in its class name (`MediaV1_0`). Adding members
makes a new minor version in a new file; the rules are in
[sdk/interfaces/README.md](sdk/interfaces/README.md).

### Consuming a service

From QML, a widget asks for the interface, not for a plugin:

```qml
import UShellNT

Text {
    readonly property var media: Services.get("media", 1)
    text: media.available ? media.title : qsTr("Nothing playing")
}
```

`Services.get()` always returns an object at once. Behind it is a **static
replica** generated by repc from the `.rep` file; QML gets a small proxy the
core builds from the replica's metaobject — the same properties, methods and
signals — plus `available` (true while the provider is connected and valid).
The replica itself cannot be subclassed: Qt Remote Objects then delivers
property updates to the wrong properties (found while building 0.1).

- before the provider answers, every property already holds its `.rep`
  default, so bindings never see `undefined`;
- slots are ordinary QML methods: `media.playPause()`;
- when the provider dies, `available` turns `false` within the heartbeat
  (300 ms) and the last values stay; when it is back, the replica reconnects
  by itself and `available` turns `true` — the widget needs no code for it;
- a provider that runs but stops answering (its replicas "suspect" for 45 s)
  is ended and started again like a crashed one.

The core asks for the **highest minor version both the core and the provider
know**. A provider publishes the same object once per minor version it
supports, so consumers built against an older version keep working. Members
newer than the provider's version read as `undefined`; widgets treat them as
optional.

The prototype that settled this — static replicas work, dynamic replicas do
not update QML bindings, a signature difference blocks a static replica — is
in [prototypes/service-handle](prototypes/service-handle/README.md).

### Choosing a provider

Several plugins may provide the same interface (say, two `weather/1`
providers). The user's choice in Settings wins; otherwise the provider with
the highest `priority` for the current platform; otherwise the official one.

### Demand

Providers must not poll when nobody listens. The registry tells a provider
how many consumers each of its services has, and a provider samples only for
services that have at least one, at the rate the scheduler gives it.

## Surfaces

A surface is a frameless, always-on-top, non-activating tool window
(`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` on Windows) glued to one edge of one
screen. The core exposes it to `surface` plugins as a QML type with:

- `edge` (top, bottom, left, right), `screen`, `thickness`;
- `mode`: **reserve** (registers an AppBar, so maximised windows stop at it),
  **overlay** (floats, reserves nothing) or **autohide**;
- `fullscreenPolicy`: hide when an app goes fullscreen (`ABN_FULLSCREENAPP`).

Platform layer:

| | Windows | Linux (later) |
|---|---|---|
| reserve space | `SHAppBarMessage` | wlr-layer-shell exclusive zone (LayerShellQt) |
| hide the system bar | switch the taskbar to auto-hide, then hide `Shell_TrayWnd` / `Shell_SecondaryTrayWnd`; the guard restores both | not needed |
| fullscreen | `ABN_FULLSCREENAPP`, `SHQueryUserNotificationState` | compositor-specific |

The taskbar is hidden only on screens that have a reserving surface, and only
when the user chose "replace the taskbar". The default is to run **next to**
the taskbar. Hiding the taskbar window alone keeps its space reserved; only
with auto-hide on does the space go back to apps (prototype, 2026-11-27).
Explorer frees a crashed bar's space by itself, so the guard only has to
restore the taskbar. `ABN_POSCHANGED` follows every `ABM_SETPOS`, so a
surface sets its position again only when the rectangle really changed. A
surface removes its AppBar on `WM_CLOSE` and `WM_ENDSESSION` as well — a
window destroyed without `ABM_REMOVE` keeps its space reserved until the next
AppBar message.

### Every monitor is first-class

Each screen gets its own instances of the surfaces the user enabled there,
with its **own layout** — the clock, the tray and the apps can be on every
monitor, not only on the main one. Surfaces follow screens being added,
removed and changing DPI. Widgets get their surface's `screen`, so a widget
like Apps can show only the windows on its own monitor or all of them.

### Foreground rights

Windows only lets the process that received the user's input bring another
window to the front. A click lands in the host, but the `windows/1` provider
runs elsewhere, so the host calls `AllowSetForegroundWindow(providerPid)`
right before it forwards a user action such as `activate()`. Confirmed by the
prototype: without it the window only flashes, and each permission covers one
activation.

### Tray

The `tray/1` provider hosts the tray next to Explorer: it owns a topmost
`Shell_TrayWnd` window, so `Shell_NotifyIcon` reaches it first, records each
icon, passes every message on to Explorer's taskbar (AppBar messages too) and
broadcasts `TaskbarCreated` so running apps add their icons again. Clicks and
menus are sent to the owning app with the icon's callback message. Tested on
Windows 11: icons, tooltips, left clicks and context menus work. A
`NIM_MODIFY` for an unknown icon counts as `NIM_ADD`. UI Automation on
Explorer's tray is only the fallback (names, no images, no right click).
Network, volume and clock are not tray icons on Windows 11, so they are
µShellNT widgets.

## Layout

The layout is a JSON file per profile in the user's config folder:
profiles → surfaces → slots → widget instances. A widget instance has an
`instanceId`, its `plugin`, its `size` (`1x1`, `2x1`, `4x1` …) and its own
settings. Edit mode changes this file through the layout editor
(`core/host/layouteditor.cpp`): the JSON is kept as it is, every change is
written at once and is undoable; the bars keep their windows and only the
changed slots load their widgets again.
Profiles switch with one click (later).

## Themes

A theme is a `theme` plugin with:

- **tokens** (`tokens.json`): colours for light/dark, radii, blur radius,
  refraction strength, highlight, shadows, animation curves and durations,
  font families, optional sounds;
- optionally its own **material components** in QML, overriding the default
  ones.

Widgets never draw their own backgrounds. They use the material components of
the `UShellNT.Theme` module — `GlassSurface`, `Capsule`, `Popover`, `Glow`
(later `GlossSurface`, `Badge`) — and the `Theme` tokens. Switching the theme restyles
every widget, third-party ones included.

Official themes:

- **Liquid** — translucent capsules with refraction at the edges and a moving
  specular highlight, tint taken from the wallpaper, light / dark / clear,
  spring animations, app icons in one squircle mask.
- **Gloss** — tinted blue-green glass, glossy upper half, glow on hover,
  reflections on the dock's shelf, an orb-shaped Start button. A nod to the
  revival of the glossy 2000s look: offered, never the default.
- **Deckle** — ink on warm paper: solid bars, hairline edges, more room
  between things, one muted red-brown accent, no glass effects at all.
- **Jig** — flat and dense for long working days: small corners, compact
  sizes, text at 7:1 rather than 4.5:1, a 3 px focus ring
  (`metrics.focusWidth`), quick motion.
- **Tallow** — for the evening: warm colours with little blue, an amber
  accent, dimmed glass that turns solid when the text needs it.

Each of the three also comes as a colour scheme of the same name, so Liquid
can wear Tallow's candlelight, and as a preset.

### Colour schemes

Colours are a layer of their own, over any theme: a **colour scheme** is a
JSON file (`sdk/schema/colors.schema.json`) with an optional `palette` of
named colours and a `dark` and/or `light` set of colour tokens that refer to
it — `"$mauve"`, or `"$base/85"` for 85 % opacity. A scheme with one set
fixes the mode; with both it follows the system. Any token it leaves out
keeps the theme's value, so Liquid can wear Catppuccin and Gloss can wear
Nord.

- Built in (MIT palettes): Catppuccin Mocha and Latte, Nord, Rosé Pine,
  Gruvbox Dark, Tokyo Night.
- The user's own: `<config>/colors/<name>.json`, or any file path.
- **KDE Plasma's** `.colors` schemes, converted on load
  (`core/theme/kdecolors.cpp`): by path, by name from `<config>/colors`, or
  on Linux from the Plasma scheme folders (`~/.local/share/color-schemes`,
  `/usr/share/color-schemes`). Window background → background and glass,
  View → card, Window text → text, inactive text (lifted to 3:1) →
  secondary text, Selection → accent, negative / positive / neutral →
  error / success / warning; the mode follows the window background.
- Chosen with `"colors"` in the layout or `--colors`; `"theme"` means the
  theme's own colours.
- A scheme file on disk is watched: saving it restyles the running shell,
  so a scheme is written by editing JSON and looking.

The host hands the result to Qt Quick Controls as well (its light/dark and
the accent), so menus and dialogs match; text on the accent turns dark when
the accent is light.

Colour tokens: `surface`, `surfaceBorder`, `highlight` (the glass of bars);
`background`, `card` (opaque panel windows); `text`, `textSecondary`,
`accent`, `shadow`; `success`, `warning`, `error` (status).

### Visual principles

Decided 2026-12-03 from what is in fashion and what users accept (Apple's
Liquid Glass was the look of the year, and the most criticised for
legibility until Apple added a clear-to-tinted slider; Windows users take to
Windows 11's own look; customisers favour floating docks and "islands"):

1. **Glass on bars, not on content.** Bars, docks and popovers may be glass;
   panels and anything with lists of text (task manager, Settings) are
   opaque, in the Windows 11 Fluent manner.
2. **Glass with a slider.** One setting from clear to fully tinted, the
   middle by default. Text on glass always gets a backing that keeps it
   readable over any wallpaper (WCAG 4.5:1 for text).
3. **The system's wishes win.** Windows' "Transparency effects" off makes all
   glass tinted; high contrast mode replaces the theme's colours; "Animation
   effects" off stops animations.

   How (core/theme/theme.h, core/host/systemprefs.h): the tint sets the
   opacity of `colors.surface` - 0 clear, 0.5 the theme's own, 1 opaque -
   and a floor keeps it at the opacity where `text` reads at 4.5:1 and
   `textSecondary` at 3:1 over black and over white, the worst wallpapers.
   Once the wallpaper is sampled the floor can come from the real one.
   Transparency off sets the tint to 1; high contrast lays the system's
   colours (GetSysColor) over theme and scheme and drops gloss and
   highlights; animations off sets every `motion` token to 0. Windows'
   WM_SETTINGCHANGE brings changes in live. A theme whose text cannot be
   read even on an opaque surface is reported (`Theme.legible`); the tests
   hold every built-in theme and scheme to it.
4. **Islands as an option.** Besides a full-width bar and a centred dock, a
   layout of separate floating capsules (Start, apps, widgets) on the same
   edge.
5. **Motion short and purposeful.** Springy, under ~250 ms, only to show what
   changed; never decoration that delays input.
6. **Keyboard is visible.** Every control can be reached by keyboard and
   shows a clear focus ring.
7. **Colour is the user's.** Colour schemes are plain JSON, applied live;
   an accent from the wallpaper, or the glass taking a little of its
   colour, is an option, not a must - and never at the cost of contrast.

### Cheap glass

A reserving surface owns its strip of the screen, so no window is ever behind
it: what is behind it is always the **wallpaper**. Its refraction shader
samples the wallpaper image the core loads once per screen — no screen
capture at all. Only popovers, which do cover windows, need what is behind
them: they take one snapshot when they open (Windows.Graphics.Capture with
the shell's own windows excluded via `WDA_EXCLUDEFROMCAPTURE`). The fallback
for weak GPUs or energy saver is the system backdrop (Mica / Acrylic via
`DWMWA_SYSTEMBACKDROP_TYPE`).

## Base services (QML module `UShellNT`)

| Service | What it does |
|---|---|
| `Settings` | per-plugin and per-instance settings, typed by the manifest's `settings` |
| `Secrets` | API keys and tokens; DPAPI on Windows, Secret Service on Linux; a plugin sees only its own |
| `Scheduler` | one coalesced timer for everyone; pauses while the surface is hidden, the screen is off or energy saver is on |
| `Net` | the only network access for QML plugins; enforces the manifest's domains |
| `Launcher` | opens apps, files and URLs; needs the `launch` permission |
| `Notify` | in-shell notifications (`Shell.notify`, `Notices`): drawn by the shell, no package identity needed |
| `Commands` | the command registry (see [Commands and IPC](#commands-and-ipc)) |
| `Services` | the service registry |
| `I18n` | language of the shell, live switch |
| `Log` | per-plugin log, shown in Settings |

## Commands and IPC

Plugins register **commands** — `dock.toggle`, `audio.volume.up`,
`profile.switch` — with a name, a title and typed arguments. One registry
serves three front ends:

- the **command palette** (with `command` plugins adding search results);
- **keyboard shortcuts** the user binds in Settings;
- the **command line**: `ushellnt msg dock.toggle` or
  `ushellnt msg mode presentation` talks to the running host over a local
  socket that only the same user can open. `ushellnt msg --list` prints every
  command, `--json` gives machine-readable output for scripts.

This is what lets tiling window manager users and script writers drive the
shell without a plugin of their own.

## Trust and permissions

**QML plugins** get a *soft* sandbox. This is not a security boundary — QML
was not designed as one — but it makes accidents and casual abuse visible:

- the engine's import paths are Qt's own and the `UShellNT` modules'; a QML
  plugin brings no native code of its own into the shell's process (a
  native plugin is a provider, in its own process);
- network requests go through a `QQmlNetworkAccessManagerFactory` that only
  allows the domains in the manifest (`core/host/netgate.cpp`, since
  2026-12-03: HTTPS only, to the hosts any installed plugin names - one
  engine serves every plugin, so per-plugin limits come with the
  per-plugin engines; anything else fails before a lookup and is logged);
- a `QQmlAbstractUrlInterceptor` (`Caller::urlGate()`, since 2026-12-11)
  loads code - QML, JavaScript, `qmldir` - only from the shell (`qrc:`),
  Qt's modules (the import paths) and the installed plugins' folders: a
  file elsewhere on the disk, on a share or on the network fails to load
  and is logged once (pictures, fonts and sounds are not code);
- the core knows which plugin calls it: the plugins whose code is on the
  JavaScript stack at that moment (core/host/caller.h - the engine's own
  record of the files the running functions came from, not a name a plugin
  passes). Only a real address counts: a `qrc:` file that is compiled in
  is the core's, a file that exists in a plugin's folder that plugin's.
  Every plugin on the stack must hold the permission a call needs; code
  that is no plugin's (`eval`, `Qt.createQmlObject()` with no address or a
  made-up one, a file outside every plugin, the network) is refused; each
  refusal is logged once and shown in the plugin index;
- what the plugin API calls internal (the layout's editing, presets, kiosk,
  modes, the plugin index, the Control Center's order, the notification
  history ...) answers only the core's own QML and the plugins that come
  with the shell; `Shell.command()` runs only commands that read for
  anyone else (docs/plugin-api.md, Permissions);
- `Qt.openUrlExternally()` goes through handlers set with
  `QDesktopServices::setUrlHandler()` for the schemes the shell watches
  (web, files, mail, calls, meeting apps, the Store, Settings) and needs the
  `launch` permission, as do the user's launchers and the services' calls
  that start something (`windows.launch()`, `recent.open()`,
  `recent.runTask()`, `remotes.open()`); a service's QML object keeps its
  replica in its own context, so no plugin calls the replica past the
  check;
- running a program and reading its output (`Command`, the palette's
  background jobs) goes through the core and needs the `processes`
  permission;
- any plugin may read the `windows` service's list and bring a window to
  the front; acting on another app's window (minimise, restore, maximise,
  close, move, hide, slide, press its thumbnail buttons) needs the
  `windows` permission, and ending its process (`terminate()`) needs
  `processes` as well - checked in the same proxy as `launch`;
- a plugin's secrets are its own: `Secrets` gives a plugin nothing of
  another's, but for the providers of the services it names (a widget
  keeps its provider's API key); the core's settings pages act for any;
- QML reads no files: `XMLHttpRequest` file access stays off whatever the
  environment says, so `files` matters for native providers, which declare
  it for review;
- known gaps, for the review to catch: `Qt.createQmlObject()` given the
  address of a real file (one compiled into the shell, or another
  plugin's) still counts as that file's, and a link with a scheme the
  shell does not watch goes straight to the system;
- the permissions are shown before a plugin is installed and on every update
  that adds one.

**Native plugins** have full trust. Process isolation protects stability, not
security. The official plugin index lists native plugins only after review,
and their binaries must be signed.

## Failure handling

| What fails | What the user sees |
|---|---|
| a widget's QML does not load | an error tile in its slot; hover names the widget and why, a click offers "Report a problem" |
| a widget's script never ends | the watchdog stops it after 10 s; that plugin's tiles become error tiles |
| a provider crashes or stops answering for 45 s | its widgets show "unavailable"; the provider restarts with back-off |
| a provider crashes 5 times in 10 minutes | it is disabled and Settings says why |
| the host crashes | the guard restores the taskbar and restarts the host |
| the host crashes 3 times at start-up, or 5 times in 10 minutes | safe mode |
| the host freezes for a minute | the watchdog writes the stack and ends it; the guard restarts it (a crash) |
| the user's layout file is broken | the last good copy (`layout.json.bak`); the broken one kept as `layout.json.broken`; a notice says so once. No good copy: the default layout |

## API stability

- The core's QML API (`UShellNT`, `UShellNT.Theme`) and the manifest format
  follow semantic versioning. Before 1.0, minor versions may break; from 1.0
  on, only major versions do.
- Manifests state the core API they need (`"api": "^0.1"`).
- [docs/plugin-api.md](docs/plugin-api.md) marks every part of the API
  frozen, stable, preview or internal; what it does not list is internal.
- Service interfaces are versioned on their own (see
  [sdk/interfaces/README.md](sdk/interfaces/README.md)).
- The official plugins are the compatibility test suite: they use only the
  public SDK, so a core change that breaks them breaks third-party plugins
  too.

## Build

- Qt 6.8 LTS or newer: Core, Gui, Qml, Quick, QuickControls2, Network,
  RemoteObjects, Svg, ShaderTools (build time only); DBus on Linux.
- C++20, CMake. MSVC on Windows (C++/WinRT for media, Bluetooth and capture);
  GCC or Clang on Linux.
- Windows-only code lives in `win.*` provider plugins and in the core's
  platform layer for surfaces.
- Builds for x64 and **ARM64** on Windows.

## Packaging

- One **MSIX package in the Microsoft Store** (ROADMAP 1.0). Its identity
  opens what an unpackaged app cannot reach - reading notifications
  (`UserNotificationListener`), the startup task, the Store's licence.
  Binaries come only from the Store (winget finds it through its `msstore`
  source); the code is on GitHub, with no Releases.
- **The Store's licence** (`core/host/storelicence.{h,cpp}`, `ushellnt msg
  store`, the welcome's About page): the Store signs, updates and sells the
  app, so there is no licence or update code of our own - the shell only
  reads what `StoreContext` says (active, trial and its days left, expiry,
  updates waiting) and offers the Store's own Rate and, in a trial, Buy.
  **Not decided:** the price model (free, paid, a trial, add-ons) and what
  an inactive or expired licence, or a trial's end, changes. Until that is
  decided nothing is enforced: `StoreLicence::restricted()` is false
  whatever the Store says, and nothing reads the licence to limit anything.
  A decision changes that one function and says so here.

## Open questions

- Command palette file search: Windows Search index only, or Everything's IPC
  when it is installed?
- Windows virtual desktops (`workspaces/1`): Windows has no stable public API
  to switch desktops; the internal COM interfaces change between builds. The
  provider must be small and quick to update, and fail to "unavailable", not
  crash.
- Global app menus in the menu bar: experimental plugin or not at all?
- The price model in the Store, and what a licence that is not active
  changes (see "Packaging": nothing, until decided).
- Plugin index: settled for now - none online. Plugins are added from
  folders and archives on the user's computer (`ushellnt install`, the
  plugin index panel); the shell goes nowhere online, and the Store's
  policy 10.2.2 limits code fetched at run time.
