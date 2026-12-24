# The plugin API

What a plugin may use, and how long it can count on it. Core API version
**0.1** (`Shell.apiVersion`; a manifest says `"api": "^0.1"`).

Start a plugin with `ushellnt new` (below) - or with the 15-minute
[tutorial-first-widget.md](tutorial-first-widget.md);
[writing-widgets.md](writing-widgets.md) is the guide to a widget that fits
every theme and bar, [sdk/interfaces](../sdk/interfaces/README.md) has the
services, and [examples/](../examples/example.pomodoro/README.md) a whole
widget written from outside the shell.

## Stability

Every entry below carries one of these:

| Marker | Meaning |
|---|---|
| **frozen** | Never changes. A service interface's `.rep` file once released: more members come as a new minor version, a new file. |
| **stable** | Public. Follows the core API's semantic version (the manifest's `api`): before 1.0 it changes only in a new minor version, said in the release notes, and a manifest that asks `^0.1` is refused by a core it would not work with; from 1.0 only in a new major version. |
| **preview** | Public, but still settling: it may change in any 0.x minor version. Use it, and expect to follow a change. |
| **internal** | The shell's own bars and panels use it. Not for plugins: it changes whenever the shell needs, without notice. |

What is not listed here is internal. The official plugins are the test of
this page: they use only the public API, so a change that breaks them
breaks third-party plugins too ([ARCHITECTURE.md](../ARCHITECTURE.md#api-stability)).

## Stability promise

From 1.0 the core API's major version is a promise to plugin authors: a
plugin that works with 1.x works with every later 1.x, unchanged. What that
covers, and what it does not:

| Frozen at 1.0 - changes only in a new major version (2.0), if ever | |
|---|---|
| Service interfaces | every released `sdk/interfaces/<name>_<major>_<minor>.rep`, byte for byte: more members come as a new minor version (a new file, the old one kept and still served); a different meaning is a new major version. A provider of `power/1.0` and a widget asking for `power/1` keep working |
| The manifest | every key in [plugin.schema.json](../sdk/schema/plugin.schema.json) marked stable below, with its meaning and the values it takes; `"manifest": 1` stays readable. New keys are optional, so an older plugin.json stays valid; a key never becomes required |
| Permissions | the names (`network`, `secrets`, `launch`, `processes`, `windows`, `files`, `system`) and what each allows. A permission may be split or made stricter only where the old one turned out to let a plugin reach what the user did not agree to - said in the release notes, with the old name still asking for what it asked |
| Theme tokens | the names in the stable rows of [Theme](#theme---stable) (`Theme.colors.text`, `Theme.metrics.spacing` ...) and the keys of a theme's `tokens.json`: a theme made for 1.0 still loads, a widget's binding still finds its token. New tokens come with a fallback from the old ones, as `link` and `focus` did |
| QML singletons | `Services`, `Shell`, `Theme` and the types listed **stable** below: their names, members' names, arguments and what they return. A member may be deprecated (it keeps working and says so in the log) and goes only in the next major version |
| The provider ABI | `UShellNT::ProviderPlugin` (IID `org.ushellnt.ProviderPlugin/1`) and the headers in [sdk/include/ushellnt](../sdk/include/ushellnt); a provider built against 1.0 loads in every 1.x built with the same Qt minor version |
| The command line | `ushellnt new`, `check`, `install`, `remove` and their options; the SDK's `find_package(UShellNT 1 COMPONENTS SDK)`, `UShellNT::sdk` and `ushellnt_add_provider()` |

| May change in a minor version (1.x) | |
|---|---|
| **preview** entries | as now: they settle or go, said in the release notes |
| **internal** entries, and anything not on this page | whenever the shell needs |
| What the shell draws around a plugin | the bars, the edit mode, the Control Center's layout, the sizes it offers, its animations |
| The checks | `ushellnt check`, `tools/check-plugin.py` and the shell may refuse more broken plugins (a reserved word, a file outside the folder, a call without its permission) - never a plugin the schema and this page allow |
| The Qt version | a minor version of the shell may move to a newer Qt 6: QML plugins keep working; a native provider is rebuilt against the SDK of that version (the SDK's `UShellNT_QT_VERSION` says which) |
| Defaults | a setting's default, a token's value in the shell's own themes |

The official plugins use only what is frozen, stable or preview, so they
are the test of this promise: each release runs them, the templates and
[examples/](../examples/example.pomodoro/README.md) against the SDK it
ships.

## Making a plugin

`ushellnt` on the command line - the Store package offers it, and it needs
neither the running shell nor a development setup:

```
ushellnt new <kind> <id> [--name <text>] [--into <folder>] [--license <spdx>]
ushellnt check [<folder>...]
ushellnt dev <folder> | off
```

| Kind | Makes |
|---|---|
| `widget` | a widget for the bars: `Widget.qml`, a setting, shared state, a popover |
| `panel` | a window opened on demand: `Panel.qml` |
| `card` | a widget with a Control Center card (`Widget.qml`, `Card.qml`), sharing one switch |
| `theme` | `tokens.json` with every token at the shell's defaults |
| `provider` | a native provider of `power/1.0` (`provider.cpp`, `CMakeLists.txt`), built against the SDK ([below](#building-outside-the-source-tree)) or in the source tree |

`new` writes `<id>/` into your plugin folder - where µShellNT looks at its
next start; it prints the folder (in the Store package, the one an editor
sees) - or into `--into`. Every plugin gets a `plugin.json` with a
`permissions` object that asks for nothing yet, and a `README.md`. The
templates ([tools/templates](../tools/templates/README.md)) are CC0-1.0:
what you make from them is yours, under the licence you choose.

`check` reads a plugin as the shell does, plus what the schema adds, and
lists what it asks to do in words: `ok`, or a `problem` per line (the shell
would refuse it) and `warning`s. Exit code 0 when there is no problem.
Ids in `ushellnt.*` are for the plugins that come with µShellNT: `new`
refuses them.

### Trying a plugin while you write it

`ushellnt dev <folder>` checks the folder as `check` does, then has the
running shell load the plugin from there - nothing installed or copied -
and load it again half a second after every save: its widgets on the bars,
its cards, its panel (closed, to open anew), its theme if it is the one in
use, its translations. `ushellnt dev` alone says what is being tried and
how the last load went (`loaded`, or why not); `ushellnt dev off` ends it,
as do the end of the session and another folder. The folder wins over an
installed copy of the same plugin while it is tried.

It is a plugin like any other: its permissions, the administrator's policy
(`DisablePluginInstall`, `AllowPlugins`, `DisablePlugins`) and the shell's
checks apply, and `ushellnt.*` ids are refused. A provider's library is
loaded when the shell starts, so `dev` does not reload a provider: put its
folder's parent in `USHELLNT_PLUGIN_PATH` and restart the shell
(`ushellnt msg restart`), or `ushellnt install` it. Plugins cannot run `dev`
through `Shell.command()`, nor can anyone in kiosk mode.

The Store edition tries a folder only with Windows' Developer Mode on
(Settings > System > For developers), the switch Windows itself asks of
anyone who runs code they are writing; the GitHub edition and Linux always
([store-compliance.md](store-compliance.md)).

### Checking a plugin offline

`tools/check-plugin.py <folder>...` (in the SDK: `<SDK>/tools/check-plugin.py`)
needs only Python 3 - no shell, no Qt. It checks what `ushellnt check` does
and what only reading the code can tell:

- `plugin.json` against [plugin.schema.json](../sdk/schema/plugin.schema.json)
  (the `jsonschema` package when it is there, a built-in subset when not),
  the id's form, the `api` range against the SDK's core API;
- every service in `requires`, `optional` and `provides` against the
  frozen `.rep` files, and every QML file the manifest names, inside the folder;
- permissions declared against permissions used: `Qt.openUrlExternally`
  needs `launch`, `Processes` `processes`, `Secrets`
  `secrets`, window calls `windows`, an `XMLHttpRequest` to a host the
  `network` list does not name - and plain `http://` - are refused, as the
  shell refuses them;
- the QML rules of the shell's own sources (shared with `tools/check-sources.py`):
  words Qt 6.8 reserves used as names, a handler set twice, popups that are
  never destroyed, hex colours that high contrast cannot change, shown text
  outside `qsTr()`.

A `problem` is what the shell would refuse; a `warning` what works but
should not ship (`--strict` counts warnings as problems, as the plugin
index does). Exit code 0 when nothing was refused.

### Building outside the source tree

QML plugins (widgets, panels, cards, themes) need no build. A provider is
built against the SDK, which a release ships next to the shell and a
source build installs with:

```
cmake --install <build> --component sdk --prefix <folder>
```

`<folder>/sdk` then holds `include/ushellnt`, the frozen `interfaces/*.rep`,
`schema/plugin.schema.json`, `tools/check-plugin.py`, `templates/` and
`lib/cmake/UShellNT` - the package config for CMake:

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Core RemoteObjects)
find_package(UShellNT 0.1 REQUIRED COMPONENTS SDK)   # CMAKE_PREFIX_PATH: "<Qt>;<folder>/sdk"
ushellnt_add_provider(my_provider SOURCES provider.cpp INTERFACES power_1_0)
```

`ushellnt_add_provider()` checks that each interface is one the SDK has,
runs Qt's `repc` on its `.rep` (the `rep_<name>_source.h` headers), links
`UShellNT::sdk` and Qt Remote Objects, and puts the library next to
`plugin.json`, where the shell looks for it. The package says
`UShellNT_VERSION` and `UShellNT_API_VERSION` (the core API, `0.1.0`) and
`UShellNT_QT_VERSION` (the Qt the shell was built with: build a provider
with the same minor version). `ushellnt new provider` writes a
`CMakeLists.txt` that does exactly this, and also builds inside the
source tree.

## Adding and removing a plugin

```
ushellnt install <folder or archive> [--yes]
ushellnt remove <id> [--yes]
```

`install` takes a plugin folder, a folder with one plugin folder in it, or
an archive of either (.zip, .tar, .tar.gz ...), checks it as `check` does,
says what it is and what it asks to do, and copies it into your plugin
folder once you say yes (`--yes` for scripts). A plugin of yours with the
same id is replaced. `remove` moves one of yours aside, to
`<plugins>/.removed/<id>`: `install` that folder to put it back. The
plugin index panel does the same ("Add from a folder…", "Add from an
archive…", "Remove", "Put back"). A running shell picks the change up at
once - widgets, panels, cards and themes; a provider removed stops, one
added starts when first asked for (at the next start if its service was
asked for while there was none). Turning a plugin off or on in the plugin
index counts at once in the same way, without a restart. Only files on this computer: there is no online plugin index, as
µShellNT goes nowhere online and the Store limits code fetched at run time.
Ids in `ushellnt.*` cannot be installed, and one copied into your plugin
folder by hand is not loaded: it may not stand in for an official plugin.

| | |
|---|---|
| `ushellnt new`, `ushellnt check` | **stable** (the options above) |
| `ushellnt dev` | **preview** |
| `tools/check-plugin.py`, the SDK's CMake package (`UShellNT::sdk`, `ushellnt_add_provider`) | **preview**; stable from 1.0 |
| `ushellnt install`, `ushellnt remove` | **stable** |
| `ushellnt-sandbox <folder>` (one widget in a window, reloaded on save) | **preview**; from a source build - the Store package offers only `ushellnt` on the command line |

## The manifest

`plugin.json`, described by [sdk/schema/plugin.schema.json](../sdk/schema/plugin.schema.json)
(`"manifest": 1`). The format is **stable**; keys added since 0.1 are
**preview**:

| Key | Status |
|---|---|
| `manifest`, `id`, `name`, `description`, `version`, `api`, `kind`, `license`, `authors`, `homepage`, `platforms`, `entry`, `requires`, `settings` | stable |
| `widget` (`sizes`, `surfaces`, `category`; `popover` is internal) | stable |
| `panel` (`width`, `height`, `minWidth`, `minHeight`, `frameless`, `closeOnDeactivate`, `drop`) - the size for text at 100 %: it grows with the user's text size (and the width with the root item's `implicitWidth`, when it sets one), never past what the bars leave free on its monitor; fitted again while open when the monitor or the text size changes, closed when its monitor goes. Content that may not fit scrolls (`FocusInView`, `ScrollHint`). With `drop` a frameless panel opened from a bar's widget drops from it, as tall as its root's `implicitHeight` | stable; `keep`, `drop` preview |
| `provides`, `process` (providers) | stable |
| `permissions` | stable, see below |
| `optional` (services used when present) | preview |
| `cards` (Control Center cards) | preview |
| `surface` (new kinds of bar) | preview |
| kinds `command`, `language` | preview: the manifest accepts them, the shell does little with them yet |

### Permissions

What a plugin may do beyond drawing itself. The plugin index shows each in
plain words ("Connects to api.example.com"); ask only for what you use.

| Key | Allows | Enforced today |
|---|---|---|
| `network: [hosts]` | HTTPS to these hosts (`*.example.com` for subdomains) | yes: the shell's network gate allows only HTTPS, only to hosts some installed plugin names (one engine for all plugins - per plugin when plugins get engines of their own) |
| `secrets: true` | its own API keys and tokens (`secret` settings), in the secrets store (Credential Manager on Windows) | yes: without it the store gives nothing; a plugin sees, sets and takes out only its own and those of the providers of the services it names in `requires`/`optional` (the AI usage widget: its provider's API keys); the core's pages - a widget's settings - may for any; QML never reads a value back (`Secrets`, `SecretsForm`); a native provider reads its own with `Secrets::Store` |
| `launch: true` | opening apps, files and URLs | yes: `Qt.openUrlExternally()` (web, files, mail, calls, meeting apps, the Store, Settings - Windows' privacy pages need nothing) and the services' calls that start something - `windows.launch()`, `windows.launchElevated()` (windows/1.6, also refused in kiosk mode; Windows asks the user through UAC), `windows.launchWithFiles()` (windows/1.7, files dropped on an app's button; also refused in kiosk mode), `recent.open()`, `recent.runTask()`, `remotes.open()`, `files.open()`, `files.reveal()` - start nothing without it (a service's object hands out no replica to call past the check) |
| `processes: true` | running programs and reading their output (`Command`) | yes: `Command.run()`, `Command.runScript()` (0, and `refused(reason)`), `Shell.startJob()`, `Shell.stopJob()` |
| `windows: true` | acting on other apps' windows through the `windows` service | yes: `minimize()`, `restore()`, `maximize()`, `close()`, `place()`, `setHidden()`, `slideIn()`, `slideAway()` and `clickThumbButton()` do nothing without it; `terminate()` (ending the window's process) needs `processes` as well. Reading the windows, their progress, badges and buttons, `activate()` and `cycle()` - what a click on a taskbar button does - need nothing |
| `files: [folders]` | reading `home`, `documents`, `downloads`, `pictures`, `music`, `videos`, `config` | `home`: the `files` service (files/1: the names of the user's files, from Windows' index) - `Services.get("files", 1)` gives nothing without it. QML has no way to read what is in them: `XMLHttpRequest` reads no files in the shell, whatever the environment says; for native providers (full trust) it is what they declare for review |
| `system: [switches]` | Windows privacy switches it needs on: `location`, `microphone`, `camera`, `notifications` | shown; the welcome's "What is missing" lists those that are off, and opens their Settings page - the user turns them on, never the shell |

In kiosk mode some calls do nothing whoever makes them, permission or not:
no link opens, `windows.launch()` starts only the kiosk's own apps, and what
leads out of them or changes the computer is refused - the tray's clicks,
`recent.open()` and `runTask()`, `remotes.open()`, everything of `files`, Wi-Fi and radios, VPN and
print jobs, pages of Settings, ending processes, pinning (the table is in
`core/host/serviceregistry.cpp`). A widget that would only do that hides
itself with `visible: !Shell.kiosk`.

How the shell knows who asks: the plugins whose code is on the JavaScript
stack when the call reaches the core - the engine's own record of the files
the running functions came from, not anything a plugin passes. Every
plugin on it must hold the permission (calling another plugin's function or
a core component does not borrow its rights). Only a real address counts:
a `qrc:` file compiled into the shell is the core's, a file that exists in
a plugin's folder is that plugin's; code that is no plugin's - `eval`,
`new Function`, `Qt.createQmlObject()` with no address or a made-up one,
a file outside every plugin's folder, the network - is refused. A refusal
is logged once per plugin and permission (category `ushellnt.permissions`),
and the plugin index shows it ("Tried to start programs without asking").
`Shell.may(permission)` tells a plugin beforehand.
A panel opened from another plugin's click is made inside that click, so
that plugin is on the stack too: what a panel takes at its start and needs a
permission for (`Services.get("files", 1)`), it takes in a turn of its own -
`Qt.callLater()` from `Component.onCompleted`.

What this page marks **internal** is refused to every plugin that does not
come with the shell (an id in `ushellnt.*` outside the user's plugin
folder - the user's folder takes no such id), whatever it asks for: the
layout's editing, presets, kiosk, modes, fonts, the
trial, the Control Center's order, the plugin
index, the user's own cards, the notification history and its rules, the
language, the Store's rating and buying, starting with Windows, the
scratchpads in the edit menu, and the services' calls only the shell makes
- `windows.setProgressNextToExplorer()`,
`notifications.requestAccess()`, `notifications.remove()` (notifications/1.1:
taking one out of Windows' list when the user dismisses it in the
centre) (kind `internal` in the plugin
index: "Tried to use what the shell keeps for its own bars and panels").
`Shell.command()` runs, for such a plugin, only what reads: `schemes`,
`themes`, `panels`, `widgets`, `keys` (`keys tsv`: in the shell's language), `shortcuts` (`shortcuts tsv`: the table of docs/shortcuts.md with the keys in effect), `missing`, `plugins`,
`jobs`, `mode`, `profile`, `policy`, `store`, and `palette open|close`;
anything else is refused (kind `shell`). There is no permission that
opens either: a plugin that needs more asks for a public call.

Code loads from three places only: the shell (`qrc:`), Qt's modules (the
engine's import paths) and the plugins' folders. QML, JavaScript or a
`qmldir` anywhere else on the disk, on a share or on the network fails to
load (logged once); pictures, fonts and sounds are not code and are not
held back by this.

It is not a sandbox: QML is not a security boundary
([ARCHITECTURE.md, Trust](../ARCHITECTURE.md#trust-and-permissions)).
Code given the address of a real file - a plugin's own, or one compiled
into the shell - still counts as that file's, and (off Windows) a link
whose scheme the shell does not watch goes straight to the system; the
plugin index's review refuses a plugin that does either.

### What the shell stops

Widgets, cards and panels run in the shell's own process, next to every
bar. What one of them can break, the shell limits:

| What | What happens |
|---|---|
| A script that never ends (`while (true)`, in a handler, a timer or a binding) | The watchdog interrupts the engine after 10 s; the plugin whose file was running turns into error tiles ("Stopped: its script ran too long"). A plugin that does not come with the shell stays stopped across restarts (`stopped-plugins.json` in the state folder) until the user picks **Try again** on its tile or the plugin is updated. Stuck outside JavaScript for a minute: the shell ends and the guard starts it again. |
| Errors without end (a binding loop, a timer that throws) | More than 200 in 10 s from one plugin's files (one that does not come with the shell): its widgets stop for the session ("Stopped: too many errors"); **Try again** loads them again. |
| An exception thrown while the widget starts (an `Error` its own code throws, e.g. in `Component.onCompleted`) | Its tiles (a plugin that does not come with the shell) become error tiles ("Stopped: it failed while starting"). A failed binding (`TypeError`, `ReferenceError`) while data is still on its way does not count. |
| QML that does not load, or a root that is not an item | An error tile in its place; the rest of the bar goes on. |
| `Qt.quit()`, `Qt.exit()` | Nothing (logged once): only the shell ends the shell. |
| `Qt.openUrlExternally()` | Needs `launch` (above). Refused whatever the manifest asks: schemes that run code, install packages or search the disk (`ms-msdt:`, `search-ms:`, `ms-officecmd:`, `ms-appinstaller:`, `javascript:`, `data:` ...), files on another computer (`file://host/...`), and programs or scripts a click would run (`.exe`, `.bat`, `.cmd`, `.ps1`, `.vbs`, `.lnk`, `.msi`, `.url` ...). On Windows every URL protocol the system knows goes through the same check. |
| `XMLHttpRequest` | No `file:` reads or writes; the network only through the network gate (`network` permission, HTTPS). |
| `import`, `Qt.createQmlObject()`, `Qt.createComponent()` | Code loads only from the shell, Qt's modules and the plugins' folders; code with no real address is no one's, and what it calls is refused. |
| Pictures | Qt decodes no picture over 256 MB (`QImageReader`'s limit); set `sourceSize` on an `Image` so a large file is decoded at the size shown. |

What it does not stop: memory a script keeps (a `Repeater` with ten
million items, an array that grows without end) - the shell cannot tell
a big model from a runaway one. Test a widget with the data a real user
has.

## QML module `UShellNT`

`import UShellNT`

### Services - **stable**

```qml
readonly property var stats: Services.get("sysstats", 1, ["cpu", "memory"])
Text { text: stats.available ? Math.round(stats.cpuLoad * 100) + " %" : "-" }
```

`Services.get(name, major, interest = [], owner = null)` returns the service
at once - null only for an interface this core does not know - with the
interface's defaults until the provider answers; `available` says whether
one is connected. `interest` tells providers which parts to sample (the
interface's comments name them); with an `owner` that interest ends when
the owner is destroyed. The members are the interface's: newer minor
versions' members are `undefined` against an older provider, so check them.

Game mode asks for quiet. A widget that polls on its own (a timer, a
download) reads `Shell.quiet` (stable): while it is true it skips the work
and does it once when it turns false (`onModeChanged`). A native provider
whose interface has `setInterest` finds the group `"quiet"` next to the
groups it was asked for while Game is on - sample less often, never more
(stable; a provider that ignores it is still correct).

The interfaces are **frozen**, one file per version, in
[sdk/interfaces](../sdk/interfaces/README.md); `requires` in the manifest
names those a plugin cannot work without (`{"media": "^1"}`).

### Shell

| Member | What it is | Status |
|---|---|---|
| `version`, `apiVersion`, `platform` | the shell's version, the core API's (`0.1.0`), `windows` or `linux` | stable |
| `packaged` | running from the Store package | stable |
| `state(file, key, fallback)`, `setState(file, key, value)`, `stateRevision` | small state kept between runs, shared by every instance; bind through `stateRevision`; values come back as strings | stable |
| `openPanel(id[, from])`, `closePanel(id)`, `togglePanel(id[, from])`, `isPanelOpen(id)` | panels (plugins of kind `panel`); `from`, an item of the widget that opens it, keeps an auto-hidden bar out while the panel is open | stable |
| `woke(reason)` signal | back from sleep, unlocked, the clock set: read the time again, refresh what went stale | stable |
| `unseen` | nobody can see the bars now (the session locked or disconnected, the displays dark): stop endless animations and timers that only keep something moving for the eye; `woke` follows when the user is back | preview |
| `powerSaving` | on battery, or battery saver / energy saver on: poll half as often and stop endless animations that only decorate ([power.md](power.md)) | preview |
| `editMode` (read), `canEdit` | the bars are being edited | stable |
| `mode`, `modeSince`, `modeUntil` | `cinema`, `game`, `presentation`, `dnd` or ""; since when; when it ends by itself (invalid: it does not) | preview |
| `timeZone(zone, at)` | a time zone for clocks (IANA id, Windows name or `UTC+05:30`): `{ valid, id, city, offset }`, offset in seconds east of UTC | preview |
| `playSound(name)` | one of the shell's sounds through Windows' sound scheme (Control Panel > Sound), by name: `message-new-instant`, `complete`, `dialog-warning`, `dialog-error`, `dialog-information`, `window-question`, `screen-capture`, `audio-volume-change`, `bell` (core/host/sounds.h has the Windows event each plays); false when the user turned shell sounds off, the name is not one of these, or the scheme has no sound for it. Nothing plays off Windows | preview |
| `edition`, `editionAllows(name)` | `"store"` or `"github"`; whether this build has a feature only the GitHub edition carries (`explorer-taskband`, `fonts-install`, `kiosk-policies`; docs/store-compliance.md) | preview |
| `safeMode`, `blamedPlugin` | safe mode after repeated crashes, and the plugin blamed | preview |
| `explorerMissing` | Windows' Explorer does not run ([system-changes.md](system-changes.md), "Without Explorer"): apps from the Store and Windows' Settings cannot start | preview |
| `command(args)` | a shell command, as `ushellnt msg <args>`: `{ ok, output }`; for a plugin that does not come with the shell only those that read (see Permissions) | preview |
| `reportProblem()` | writes a problem report folder, returns its path | preview |
| `may(permission, detail)` | whether the plugin calling may (`launch`, `processes`, `windows`, `secrets`, `files` with a folder): its manifest asks for it | preview |
| everything else (layout editing, presets, kiosk, modes, fonts (and the GitHub edition's font install), licences, settings pages, `loading`, `widgetsFor`, `pluginOff`, `pluginsRevision`, `openStartMenu`, `permissionNeeds`, `openSettingsPage`, `openSystemSettings`, `autostart`, the trial, the keyboard in the bars: `takeKeys`, `keysItem`, `giveKeysBack`, `keyboardBar`, `physicalPoint`, `replacesTaskbar`, ending the shell: `quitShell`, `restartShell`, the bar's menu: `openBarMenu`, `showDesktop`) | | internal - what changes or opens something is refused to plugins that do not come with the shell |

### Command - **preview**

Runs a program for the plugin and hands it the output line by line; needs
`processes`. `run(program, arguments, { elevated })`, `runScript(script)`
(PowerShell on Windows, `sh -c` elsewhere), `stop(id)`; signals
`started(id, commandLine)`, `output(id, line)`, `finished(id, exitCode)`,
`refused(reason)` (no `processes`: `run` returned 0); `running`. Every run
is logged.

### Secrets - **preview**

The plugin's `"type": "secret"` settings in the secrets store (needs
`secrets`): `fields(pluginId)` → `[{ key, title, description, set,
hint }]`, `set(pluginId, key, value)`, `forget(pluginId, key)`,
`keepersFor(pluginId)`, `where`; signal `changed(pluginId)`. There is no
way to read a value back from QML, and a plugin's `pluginId` is its own
or a provider's of a service it names: another's gives nothing (the core's
own pages and the official plugins act for any). A secret setting marked
`"required": true` - the plugin does nothing useful without it - is listed
by the welcome's "What is missing" and `ushellnt msg missing` while it is
not set, with a field to give it; leave optional keys unmarked. `SecretsForm { plugin: "…" }` is the
page for them (a hidden field, then "Set: ••••3fA9", Replace, Remove); a
widget's settings page shows it by itself for the widget and for the
providers of the services it requires. A native provider reads its own:
`Secrets::Store store(manifest); store.read("apiKey")` with the manifest
`start()` was given (core/common/secrets.h, linked from `ushellnt_common`).

### Internal

`ControlCenter` (the Control Center's order and hidden cards - a plugin
offers cards through `cards` in its manifest instead), `PluginIndex`,
`MyCards`, `NotificationCenter` (its history reads empty to other plugins),
`Language`, `Shell.storeLicence`, `WinNumbers`, `WindowPreview` (other programs'
windows, drawn by Windows - it stays empty in other plugins), and the QML
types `WidgetSlot`, `ErrorTile`, `SandboxFrame`,
`EditControls`, `ModePill`, `TrialBar`, `KioskExit`, `PresetThumbnail`,
`SettingsForm`, `Osd`.

A core type declared in a plugin's file acts for that plugin: who made the
object counts as calling, not only the code on the stack (a `SecretsForm`
in a plugin touches only that plugin's secrets, an internal type refuses
what is kept for the shell's own). The bar holding a widget is not the
widget's maker: a widget in the dock keeps its own rights, and does not
lose them for the dock's. `ushellnt msg` is the same user's only
(on Windows a client checks that the pipe's server runs as that user), and
in kiosk mode it only reads or leaves kiosk mode with the code. A layout
imported from a file brings no commands, paths, addresses, secrets or
kiosk mode - what an export leaves out is left out on the way in too.

## QML module `UShellNT.Theme`

`import UShellNT.Theme`

### Theme - **stable**

Every colour, size, font and duration a plugin draws with. Read them; never
hard-code what a token gives, so every theme, colour scheme, high contrast
and "no animations" reaches the plugin.

| Member | What it is | Status |
|---|---|---|
| `colors` | `surface`, `surfaceBorder`, `highlight`, `text`, `textSecondary`, `accent`, `onAccent`, `shadow`, `error`, `success`, `warning`, `background`, `card` | stable |
| `colors` (more) | `link`, `focus` (the keyboard's ring), `disabled`, `button`, `onButton`: every theme has them (from `accent`, `textSecondary`, `card` and `text` when it does not name them) | preview |
| `metrics` | `radius`, `radiusSmall`, `spacing`, `padding`, `borderWidth`, `focusWidth`, `iconSize` | stable |
| `motion` | `fast`, `normal`, `slow` (ms; 0 when the user turned animations off) | stable |
| `fonts` | `ui`, `display`, `mono` | stable |
| `glass` | `blur`, `refraction`, `gloss`, `highlight`, `glow`, `reflection` | stable |
| `shapes` | `startButton` | preview |
| `id`, `dark`, `colorScheme` | the theme, light or dark, the colour scheme's name | stable |
| `reduceTransparency`, `highContrast`, `reduceMotion` | what the system asks for | stable |
| `legible` | false when even a fully tinted surface cannot keep text readable | preview |
| `environmentColor` (read) | the environment tag's colour; invalid for none | preview |
| `glassRevision`, `glassOver()`, `backdrop()` | planning the glass over the wallpaper | internal (use `GlassSurface`) |

### High contrast

With one of Windows' contrast themes on (Aquatic, Desert, Dusk, Night sky)
`Theme.highContrast` is true and every token in `Theme.colors` is one of the
system's own colours, re-read the moment the user changes theme:

| Token | System colour |
|---|---|
| `surface`, `background`, `card`, `highlight` | window (`highlight`, a hover fill under text, gets no colour of its own) |
| `text`, `textSecondary`, `surfaceBorder`, `success`, `warning`, `error` | window text |
| `accent`, `focus` | selection (highlight) |
| `onAccent` | selection text |
| `link` | hyperlink (hot-track) |
| `disabled` | disabled text (gray text) |
| `button`, `onButton` | button face, button text |
| `shadow` | clear |

The glass is solid with no gloss, highlight, glow, reflection, refraction or
blur, `metrics.borderWidth` is 1 to 2 and `metrics.focusWidth` at least 2,
and `shapes.startButton` is `"tiles"`. A widget that draws only with these
tokens follows by itself. What a widget must do:

- Never write a colour into its QML. `tools/check-sources.py` warns on a
  `"#rrggbb"` in a plugin's QML unless the same line reads
  `Theme.highContrast` (`color: Theme.highContrast ? Theme.colors.text :
  "#3b9ae1"`) or its comment says why it never shows in high contrast.
- Never say something with colour alone: `success`, `warning` and `error`
  are all the text colour here. A state also changes a shape, adds a mark
  or says it in text (the VPN lock's body is hollow while connecting, a
  lost network drive is struck through, the battery saver adds a mark).
- Draw a focus ring `metrics.focusWidth` wide in `colors.focus`.
- A symbolic (one-colour) icon takes `colors.text`; an app's own icon stays
  as it is.

### Types

| Type | What it is | Status |
|---|---|---|
| `BarTip` | the name under the pointer for what sits on a bar, used like a `ToolTip` (`visible`, `text`): 8 px off the bar, in its own window, plain text; the next one comes at once. `middle` and `reach` for something that grows out of its bar | preview |
| `IconWave` | the places of icons that grow under the pointer and make room for each other: `lay(places)` gives `grown`, `extra`, `shift`, `before`, `after` | preview |
| `WidgetGlyph` | a widget's sign from its manifest: `path`, `size`, `color` | preview |
| `Popover` | a card next to a widget in its own window: `Popover { id: pop; content: Component { … } }`, `pop.openNear(item)`; `gap`, `edge`; from the keyboard `pop.openNear(item, focusBack)` with `keyboardItem` (the templates in `tools/templates` show it); from a menu's entry `pop.openFromMenu(item)`, a moment after the menu went (opened at once it goes with the menu when another program is in front). `content` builds the card on its first opening (or `prewarmAfter` ms after the widget shows, 6000 by default, 0 never; `made`, `madeItem`, `make()`); ids inside it are the card's own, so a `keyboardItem` inside is set from the card (`Component.onCompleted: pop.keyboardItem = x`). Kept to its monitor: never larger than the free room beside its widget (`maxWidth`, `maxHeight`, `margin`); a `content` card taller than that scrolls (`scrolls`; wheel, PageUp/PageDown, the keyboard's item kept in view; `showItem(item)` for a list that moves a highlight of its own), and so does a card built with the popover given as `card: ColumnLayout { id: list; … }` (ids inside reachable from outside, as with `contentItem`; with a `card`, a `content` is never built); the older `contentItem: …`, built with the widget, is cut at the room's edge; placed again when the text size or its monitor changes, closed when its monitor goes; a click past the card closes it and still presses what it was on, but a left click on the widget it was opened from only closes it (`openerCloses: false`: that one is passed on too) | stable |
| `PopoverLink` | a popover's way elsewhere ("Sound settings", "Network settings…"): `PopoverLink { text: qsTr("…"); onClicked: … }` - a 32 px row in the accent colour, in line with the card's words, a soft tint on hover. Popovers have one padding (16) and sit 6 px (`gap`) off their bar: leave `padding` alone so every card lines up | preview |
| `IconTheme` | kept for compatibility: `IconTheme.revision >= 0 ? IconTheme.forApp(appId, iconUrl, 48) : iconUrl` keeps working and gives the app's own icon (`forApp` returns `iconUrl`, `lookup(name, size)` an empty url, `name` is "", `revision` 0) - icon themes are not part of 1.0; new plugins use `iconUrl` directly | stable (deprecated) |
| `FocusInView` | keeps the keyboard's item in view in a scrolling area of a panel and pages it: `FocusInView { id: inView; flickable: area.contentItem }` beside a `ScrollView { id: area; Keys.onPressed: (e) => inView.pageKey(e) }` (PageUp/PageDown, Ctrl+Home/End) | preview |
| `ScrollHint` | the slim scroll indicator of popovers, for a Flickable or ListView of one's own: `ScrollIndicator.vertical: ScrollHint {}` | preview |
| `TouchHold` | a finger held on a touch screen, the right click it stands for: `TouchHold { onHeld: p => menu.popup(parent, p.x, p.y) }` beside a widget's own TapHandler; never set off by a mouse or a pen; a MouseArea beside it skips its click while `fired` (docs/touch.md) | preview |
| `Capsule` | a small rounded background for a badge or a pressed state; `active` | preview |
| `Glow` | the light under the pointer in themes that have it: `Glow { anchors.fill: parent; on: hover.hovered }` | preview |
| `GlassSurface` | the glass bars and popovers stand on - for new kinds of bar (`surface` plugins); widgets never draw one | preview |

## What the shell gives a plugin's root item

Set only where the item declares the property.

| Plugin | Properties | Status |
|---|---|---|
| widget | `settings` (its instance's, defaults filled in), `vertical`, `compact`, `screen` | stable |
| widget | `edge`, `barIconSize`, `magnify` (the bar's own settings, followed live) | preview |
| widget | `wavePoint`, `waveAmount` (the pointer along the widget and how much of the dock's wave there is now); the widget gives back `waveBefore`, `waveAfter` and `waveHold` | preview |
| panel | `pluginId`, `settings`; a `reopened()` function is called when a `keep` panel shows again | stable; `reopened()` preview |
| card | none: the Control Center sets its width, the card its `implicitHeight`; a card with nothing to show now (no battery, nothing playing) sets its own `property bool empty: true` and is left out until it has | preview |
| command | `pluginId` | preview |

## Command plugins (kind `command`) - **preview**

Entries for the shell's search. The manifest's `entry.qml` is a
`QtObject` (no item, no window); the palette makes it once, just after
itself, and reads two things from it - a plugin needs at least one of them
(`tools/check-plugin.py` refuses one with neither):

- `property var commands`: a list of `{ id, title, subtitle, keywords,
  iconUrl, remember, boost }` plus either `run` (a function, called on
  Enter) or `job` (`{ program, arguments }` or `{ script }`: PowerShell on
  Windows, `sh -c` elsewhere). A job runs in the shell, not in the palette: it goes
  on when the palette hides, shows as "Stop: …" in the palette while it
  runs, and ends in one of the shell's own notifications - the last line of
  its output when it worked, the exit code and that line when it did not,
  "Stopped" when stopped. Quiet modes hold that notification like any
  other. A job needs `"processes": true`; without it the palette says so
  and the core refuses (`Shell.startJob`). A `job` may also be
  `{ timer: seconds }`, one second to a day: it runs nothing, so it needs
  no permission; the palette shows when it ends, and the notification at
  the end has the entry's title. At most eight run at once. Changing
  `commands` refreshes the palette.
- `function search(query)`: called on each keystroke with what is typed
  (cut at 128 characters); returns a list of entries of the same shape,
  at most 10 are used. They match whatever their letters. It runs on the
  palette's thread, so it must be quick and local: an answer later than
  **50 ms** is dropped for that keystroke (a plugin's first answer, which
  pays for compiling its code, may take 1 s; a late one is asked again
  a moment later, up to three times per query), and a plugin late or throwing
  **5 times in a row** is not asked again until the shell restarts (the
  user gets one notification saying so). A good answer clears the count.
  Do network or disk work in a provider or a job, never here.

What the user picks is learnt per entry (`plugin:<plugin id>:<entry id>`)
like the palette's own entries; `remember: false` keeps an entry out of
that (a calculator's answer, a "Stop" entry). `boost`, 0 or less, places
an entry lower than its match would (a start of the title is worth 100 and
more, the start of a word in it 80); more than 0 counts as 0. A command
plugin has the same rights as a widget: its calls go through the same
permission checks and URL gate, nothing more. There is no "run any program" permission of its own:
programs run only as jobs, with `processes`, and are logged. Both editions
treat command plugins alike.

The shell's own command plugins are examples: `ushellnt.command.system`
(two jobs, and a `run` that copies the versions) and `ushellnt.command.calc` (a `search` that parses sums and
unit conversions without `eval`, and copies the answer); smaller ones are
`ushellnt.command.dates`, `.symbols`, `.colors`, `.settings`, `.timer` (a
`search` whose answer is a timer) and `.clipboard`. An answer
of `search` stands above most apps, so answer only what is surely meant:
half a word is as likely the start of an app's name. This API is
**preview** for 1.0: the shape above keeps working, but the budget and the
job's fields may still be tuned from what plugin authors run into. Remote
hosts in the palette come from the `remotes/1` service, not from command
plugins.

## Providers (native)

A provider is a Qt plugin implementing `UShellNT::ProviderPlugin`
([sdk/include/ushellnt/provider.h](../sdk/include/ushellnt/provider.h),
IID `org.ushellnt.ProviderPlugin/1` - **stable**), loaded in its own
process; `start()` publishes one object per service and minor version. The
interfaces it implements are **frozen**. A new interface is a change to the
SDK: propose its `.rep` file first. Native plugins have full trust: the
process protects the shell's stability, not the computer; third-party ones
are listed only after a review, signed.

### Polling at the machine's pace

A provider runs all day, often on a battery. Read on events where the
system has them; for what has none, put the timer on
[ushellnt/pace.h](../sdk/include/ushellnt/pace.h) -
`UShellNT::pace(m_timer, 2000, [this] { read(); })` - and it looks half as
often on battery or with energy saver on, and not at all while nobody sees
the session (the lock screen), coming back at the first look after.
`PaceFlag::Always` keeps the work going unseen, for what records or guards.
A property set to the value it has sends nothing to the core (the generated
setters compare); a list model written again on every look sends only the
rows that changed with
[ushellnt/modelrows.h](../sdk/include/ushellnt/modelrows.h). Providers that
take `setInterest` also hear the group `"saving"` next to what was asked,
as they hear `"quiet"` in game mode. [power.md](power.md) lists what the
shell's own providers do.

### Provider authentication

The provider process and the core prove to each other that they belong
together before any service counts, so a process that took the
provider's pipe name cannot pass for the provider. The core makes a fresh 32-byte secret for every
launch (the system's secure random generator) and writes it, as one line of
hex, to the process's standard input, which it then closes - never on the
command line or in the environment, which other processes may read. The
process first publishes only the frozen handshake interface
`providerauth/1.0`
([providerauth_1_0.rep](../sdk/interfaces/providerauth_1_0.rep)) with a
nonce of its own; the core answers with `HMAC-SHA256(secret,
"ushellnt-auth/1 host" 0x00 providerNonce)` and a nonce of its own, and the
process returns `HMAC-SHA256(secret, "ushellnt-auth/1 provider" 0x00
hostNonce)` - one round trip. Only after the core's proof is right does the
process call the plugin's `start()`; the core counts the services only once
the process's answer is right. A wrong answer or a service offered before the
handshake gets the process ended and the provider reported as failed (not
started again); no answer within 2 s gets it ended and started again, like a
crash. Every provider plugin gets this for
nothing from `ushellnt-provider`
([ushellnt/providerauth.h](../sdk/include/ushellnt/providerauth.h),
[ushellnt/authproof.h](../sdk/include/ushellnt/authproof.h)); a plugin does
nothing for it, and `start()` sees no difference.
