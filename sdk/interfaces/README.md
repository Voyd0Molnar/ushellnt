# Service interfaces

A service interface is a **name and a version** — `windows/1.0`,
`media/1.0`, `sysstats/1.0`. Every version is defined in its own Qt Remote
Objects `.rep` file named `<name>_<major>_<minor>.rep` whose class carries the
version (`class MediaV1_0`). The file is the contract between the providers
and the consumers, and once released it never changes.

| Interface | File | Purpose |
|---|---|---|
| `windows/1.0` | [windows_1_0.rep](windows_1_0.rep) | open windows: list, activate, minimise, close, launch |
| `windows/1.1` | [windows_1_1.rep](windows_1_1.rep) | 1.0 plus the progress and badges apps put on their taskbar buttons |
| `windows/1.2` | [windows_1_2.rep](windows_1_2.rep) | 1.1 plus placing and hiding windows (scratchpads) |
| `windows/1.3` | [windows_1_3.rep](windows_1_3.rep) | 1.2 plus sliding a placed window in and out (scratchpads' animation) |
| `windows/1.4` | [windows_1_4.rep](windows_1_4.rep) | 1.3 plus the buttons apps put under their thumbnail (a player's previous, play/pause, next) and clicking them |
| `windows/1.5` | [windows_1_5.rep](windows_1_5.rep) | 1.4 plus progress and badges next to Explorer's own taskbar (`setProgressNextToExplorer`: the provider receives them while it shows, and passes each on to it) |
| `windows/1.6` | [windows_1_6.rep](windows_1_6.rep) | 1.5 plus starting an app as administrator (`launchElevated`: Windows asks the user through UAC; desktop apps only, never a packaged one; needs `launch`, refused in kiosk mode) |
| `windows/1.7` | [windows_1_7.rep](windows_1_7.rep) | 1.6 plus opening files with an app (`launchWithFiles`: files dropped on its button - a desktop app gets them as quoted arguments, a packaged one through file activation; only existing local absolute paths; an app that takes no files opens nothing and `launchWithFilesFailed` says so; needs `launch`, refused in kiosk mode) and `launchElevatedFailed`: "Run as administrator" started nothing (packaged, noApp, failed - never for the user's own "No" to UAC) |
| `media/1.0` | [media_1_0.rep](media_1_0.rep) | now playing and playback control |
| `sysstats/1.0` | [sysstats_1_0.rep](sysstats_1_0.rep) | CPU, memory, network, disks, top processes |
| `tray/1.0` | [tray_1_0.rep](tray_1_0.rep) | notification-area icons (a list property), clicks, menus, balloons |
| `tray/1.1` | [tray_1_1.rep](tray_1_1.rep) | 1.0 plus the app ids to match an icon with its windows' badges and an attention flag |
| `apps/1.0` | [apps_1_0.rep](apps_1_0.rep) | pinned apps, installed apps |
| `processes/1.0` | [processes_1_0.rep](processes_1_0.rep) | every process for a task manager: list, end, kill, priority |
| `audio/1.0` | [audio_1_0.rep](audio_1_0.rep) | the default output device: volume and mute |
| `audio/1.1` | [audio_1_1.rep](audio_1_1.rep) | 1.0 plus the output devices (switch the default) and the apps playing sound with their own volume and mute |
| `audio/1.2` | [audio_1_2.rep](audio_1_2.rep) | 1.1 plus the default microphone: its name, muted, mute it for every app |
| `privacy/1.0` | [privacy_1_0.rep](privacy_1_0.rep) | apps using the microphone, camera or location right now (a list property) |
| `keyboard/1.0` | [keyboard_1_0.rep](keyboard_1_0.rep) | Caps Lock, Num Lock, the keyboard layouts and the one in use, a domain password's days left |
| `remotes/1.0` | [remotes_1_0.rep](remotes_1_0.rep) | places to connect to: SSH config hosts, .rdp files, WSL distributions, Docker containers with their state; also kind `hyperv` (id `hyperv:<VM id>`, detail "Hyper-V"), a value the frozen comment does not list - a consumer shows a kind it does not know by its name |
| `files/1.0` | [files_1_0.rep](files_1_0.rep) | the user's files by name, from the system's index: search, more about one (type, size, a picture), open, show in folder; only for plugins with `files: ["home"]` |
| `timeuse/1.0` | [timeuse_1_0.rep](timeuse_1_0.rep) | where my day went: today's time per app and the last seven days, kept only on this computer, off until turned on |
| `power/1.0` | [power_1_0.rep](power_1_0.rep) | battery, power source, battery saver |
| `recent/1.0` | [recent_1_0.rep](recent_1_0.rep) | the files an app opened lately (its jump list), for the apps a consumer watches |
| `recent/1.1` | [recent_1_1.rep](recent_1_1.rep) | 1.0 plus the app's own tasks and categories (Windows), desktop actions (Linux) |
| `recent/1.2` | [recent_1_2.rep](recent_1_2.rep) | 1.1 plus the files pinned in the jump list (Windows, read only) and each file's type icon |
| `machine/1.0` | [machine_1_0.rep](machine_1_0.rep) | this machine at a glance: host, user, domain, addresses, system, boot, a pending restart, a remote session |
| `machine/1.1` | [machine_1_1.rep](machine_1_1.rep) | 1.0 plus the model, the build alone, when the user signed in, gateways, DNS servers, why a restart waits |
| `machine/1.2` | [machine_1_2.rep](machine_1_2.rep) | 1.1 plus the sign-in before the current one: when and from where |
| `office/1.0` | [office_1_0.rep](office_1_0.rep) | the VPN connections, the network drives, the printers and their queues |
| `security/1.0` | [security_1_0.rep](security_1_0.rep) | antivirus, firewall, disk encryption, updates waiting: ok, warning, off |
| `brightness/1.0` | [brightness_1_0.rep](brightness_1_0.rep) | displays whose brightness can be set (laptop panel, DDC/CI monitors) |
| `workspaces/1.0` | [workspaces_1_0.rep](workspaces_1_0.rep) | virtual desktops or a tiling manager's workspaces: per monitor, shown, focused, windows, urgent; switch, step, create, rename, send the window in front |
| `aiusage/1.0` | [aiusage_1_0.rep](aiusage_1_0.rep) | AI services this month: tokens and cost per service and model, a plan's limit and when it resets |
| `aiusage/1.1` | [aiusage_1_1.rep](aiusage_1_1.rep) | 1.0 plus a service's several limits (tokens, cost, requests or percent; the five hours and the week) and the cost in the account's currency |
| `notifications/1.0` | [notifications_1_0.rep](notifications_1_0.rep) | Windows' notification list as it is now, and the access to it (the Store package and the user's yes); the shell keeps the history |
| `notifications/1.1` | [notifications_1_1.rep](notifications_1_1.rep) | 1.0 plus taking one out of Windows' list (`remove`: what the shell does when the user dismisses it in its centre, or clears the centre; only while access is allowed; no answer - the list sent next says what is left; the shell's own call, widgets cannot make it) |
| `network/1.0` | [network_1_0.rep](network_1_0.rep) | the connection (wired, Wi-Fi, mobile; how far it reaches, signal, metered), the Wi-Fi networks in reach while watched, joining one Windows has a profile for or an open one (never a password: `connectFinished` says "needsSettings" and the consumer opens Windows' own list), leaving, the Wi-Fi and Bluetooth radios' switches |

Not a service: `providerauth/1.0`
([providerauth_1_0.rep](providerauth_1_0.rep)) is the handshake every
provider process publishes first, so that it and the core prove to each
other that they belong together ([plugin-api.md](../../docs/plugin-api.md),
"Provider authentication"). Plugins never implement it and widgets cannot
ask for it; `ushellnt-provider` does it for every provider.

Planned next, in the order of [ROADMAP.md](../../ROADMAP.md):

- `badges/1` — unread counts and progress on app icons
- `power/1.1` — Bluetooth batteries, power mode
- `calendar/1` — events from Google, Outlook, iCloud and ICS
- `weather/1`

## Rules

Why the versions are frozen: a Qt Remote Objects static replica refuses a
source whose signature differs in any way — even one added property ends in
`SignatureMismatch` — and dynamic replicas do not work in QML bindings. See
[prototypes/service-handle](../../prototypes/service-handle/README.md).

1. **A released version never changes.** Adding members means a new minor
   version: copy `media_1_0.rep` to `media_1_1.rep`, rename the class to
   `MediaV1_1` and add members — only add, never remove, rename or retype.
   Anything else is a new major version (`media_2_0.rep`).
2. **A provider publishes every minor version it supports.** One object,
   published once per API: `enableRemoting<MediaV1_0SourceAPI>(&obj)` and
   `enableRemoting<MediaV1_1SourceAPI>(&obj)`. The manifest lists them
   (`"provides": [{"service": "media", "version": "1.1"}]` means 1.0 and 1.1).
3. **The core picks the highest version both sides know** and hands QML that
   static replica, behind a proxy that also has `available`. A widget written for
   1.1 that runs against a 1.0 provider sees the 1.1 members as `undefined`,
   so new members are optional: check them before use.
4. **A provider may implement several majors** (`media/1.x` and `media/2.x`)
   during a transition.
5. **Nothing heavy over IPC.** Images go through files in the provider's cache
   folder and are passed as `file:` URLs. Fast-changing values that a
   consumer can compute itself — like a track's position — are sent as a
   value plus the time it was taken.
6. **Demand-driven.** Providers sample only while a service has consumers
   (the registry tells them). Rates come from the core's scheduler, not from
   the provider.
7. Every `.rep` file starts with the SPDX and MPL-2.0 header.

## Common conventions

- IDs are opaque to consumers. `windowId` is a native window handle on
  Windows, but a widget must not rely on that.
- `appId` is the app's AppUserModelID when it has one, else its executable's
  full path in lowercase on Windows, and the desktop file ID on Linux.
- Sizes are bytes (`quint64`), rates are bytes per second, ratios are `double`
  from 0 to 1, temperatures are °C. An unknown number is `-1`.
- Times are `QDateTime` in UTC.
- Icons are extracted at the exact pixel size each screen's DPI needs (or the
  largest available, 256 px), never upscaled from a small one — blurry
  taskbar icons are a known Windows 10/11 complaint.
- Words for the screen. A provider runs without the shell's translator, so
  a name or status it makes up itself ("System sounds", "BitLocker on C:")
  would stay English. In a map (a `QVariantList` of `QVariantMap`s), send
  next to the English text in `<field>` a code in `<field>Id` and its
  arguments in `<field>Args`. An argument can be a string or number, a map
  `{id, args, text}` (translated the same way), or a list (each element
  translated, joined with ", "). The shell shows it in the user's language
  (core/host/providertext.h; widgets call `Shell.providerText(entry, field,
  scope)`), and consumers that predate a code still show `<field>`. Codes are
  `<provider>.<what>` from the table in core/host/providertext.cpp: add
  codes, never change what one says. Text from the system (a device's name,
  Windows' own error message) is already in the user's language and needs
  no code. Plain string properties and signal arguments in frozen versions
  (machine's `rebootReasons`, processes' `failed` reason) cannot carry a
  code: the shell recognises their known English texts instead
  (`Shell.providerTextOf(text, scope)`).
