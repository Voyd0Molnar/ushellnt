# Notes for certification

Text for the "Notes for certification" field in Partner Center, and the
restricted-capability justification. Background: docs/store-compliance.md.

## What the app is

µShellNT is a desktop shell: a dock and a menu bar on the screen edges with
the user's apps, the notification area (tray), a clock and widgets. It
replaces or sits next to the Windows taskbar, at the user's choice.

## Capabilities at a glance

What the manifest (packaging/windows/AppxManifest.xml.in) declares, and the
text for Partner Center's "Why do you need the … capability?" fields. No
other capability is needed: the Store licence and updates
(`StoreContext`, `PackageCatalog.OpenForCurrentPackage`), the shared fonts,
the start-at-sign-in task, the media session controls and the policy keys
need none. Not declared on purpose: `allowElevation`,
`unvirtualizedResources`, `broadFileSystemAccess`, `packageManagement`.

| Capability | Kind | Used by | Text for Partner Center |
|---|---|---|---|
| `runFullTrust` | restricted | the whole shell (a Win32 desktop program) | µShellNT is a desktop shell: a dock and menu bar that reserve screen space as app bars, list and switch the user's windows, host the notification area for apps' tray icons, and start the programs the user picks. These need a full-trust desktop process; the app never elevates. |
| `userNotificationListener` | restricted (left out with `-NoNotifications`) | the notification centre (plugins/ushellnt.notifications, core/host/notices.cpp) | To show the user's Windows notifications in the shell's notification centre, and to remove one there when the user dismisses it. Used only after the user allows access in Windows' own prompt. |
| `internetClient` | general | weather, calendars, AI usage (all through core/host/netgate.cpp) | Only for features the user turns on: weather, calendars and AI usage. Listed in the privacy policy. |
| `radios` | device | the network widget's Wi-Fi and Bluetooth switches (plugins/ushellnt.win.network, `Windows.Devices.Radios.Radio`) | The shell replaces the taskbar, so its network button carries the quick settings the taskbar had: turning Wi-Fi and Bluetooth on and off. Only when the user flips the switch. |
| `location` | device | the names of the Wi-Fi networks in the network widget's list (plugins/ushellnt.win.network, the Native Wifi API) | Since Windows 11 24H2 Windows gives the names of nearby Wi-Fi networks only to apps allowed to use location. The shell reads them only while the user has its network list open, to show and join them; it never asks for a position, keeps nothing and sends nothing. Without the permission the list says so and links to Windows' location settings. |

## runFullTrust: why it is needed

A desktop shell has to work with other apps' windows and with Windows' own
desktop surfaces, which only a full-trust desktop process can do:

- **App bars**: the bars reserve screen space with `SHAppBarMessage`, like
  the Windows taskbar, so maximised windows do not cover them.
- **Windows of other apps**: listing, activating, minimising and previewing
  them (window list, DWM thumbnails).
- **Notification area**: the shell registers a window of the class
  `Shell_TrayWnd` and receives apps' tray icon messages, so their icons show
  on its bars. Every message is also passed on to Explorer, so nothing is
  lost when the shell quits.
- **Hiding the Windows taskbar** (only if the user turns it on): its window
  is hidden while the shell runs and shown again when the shell quits; a
  separate guard process restores it if the shell crashes.
- **Starting programs** the user picks (pinned apps, the apps list).

The package never elevates and declares no `allowElevation`. "Run as
administrator" on an app is offered only for desktop apps the user picks;
Windows shows its consent prompt (UAC) every time. Kiosk mode refuses it.

Other declared capabilities:

- `userNotificationListener`: to show the user's Windows notifications in
  the shell's notification centre; used only after the user allows access in
  Windows' prompt.
- `internetClient`: only for the features the user turns on (weather,
  calendars, AI usage, Get apps); see docs/privacy.md.
- `radios`: the Wi-Fi and Bluetooth switches on the network widget's card,
  only when the user flips one.
- `location`: only for the names of the Wi-Fi networks in reach, read
  while the user has the network list open (Windows 11 24H2 treats them as
  location data); no position is ever asked for, nothing is kept or sent.

## Programs it starts (Windows in S mode)

Remote connections start `powershell.exe` for commands the user picks, and
Get apps starts `winget.exe`. In S mode Windows does
not allow those two features; the rest of the shell works without them.

## Search

Alt+Space (`RegisterHotKey`) opens the shell's search, and a lens on the bar
does the same. Files are found by name through the Windows Search index
(its OLE DB provider, `Search.CollatorDSO`), only while something is typed
there and only on this computer; nothing in the files is read by the app.
"Search the web" opens the default browser with its own search engine, only
when the user chooses that line. Files and that list of recent items can be
turned off in Settings, "Start & search".

## Keyboard hook

A low-level keyboard hook (`WH_KEYBOARD_LL`) catches Win+1…0 (open the n-th
app) and, only while the shell replaces the taskbar, Win+T and Win+B (move
the keyboard into the bars). In kiosk mode it also blocks the Windows key
and the shell's own shortcuts. With the experimental workspace grid it also
takes Ctrl+Win+Left, Ctrl+Win+Right, Ctrl+Win+Up and Ctrl+Win+Down (move
through the grid of virtual desktops), and only while all of these hold: the
grid is on (the workspaces widget's "per row" setting above 0), the user
turned on that widget's "Ctrl+Win+arrows" setting (off by default), and the
shell replaces the taskbar; never in kiosk mode. The shell's own
Ctrl+Win+Left/Right, sent to switch desktops, are passed on to Windows
untouched. It looks only at these key combinations, logs
no keys and stores none. The hook exists only while a bar has the apps widget or kiosk
mode is on, or the grid's keys are taken as above; removing the widget or
turning the setting off removes it. Only while Windows Explorer does not run
(the app never ends it) the hook also takes the Windows key alone and
Win+Left, Right, Up and Down, which nobody answers then; they go back to
Windows when Explorer starts.

## Plugins (policy 10.2.2)

Plugins are part of the described product (see the listing). Built-in
plugins ship in the package. Third-party plugins are installed only by the
user, from a file on their computer, after the shell shows the permissions
the plugin asks for. The shell never downloads plugins or code. QML plugins
run inside the shell's permission gates (network hosts, launching,
processes, secrets, acting on other apps' windows).

## Get apps

A panel that runs Windows' own `winget` to search, install and update apps.
Each app's licence is shown, and nothing is installed until the user presses
Install.

## How to test

1. **First start**: start µShellNT from the Start menu. A short welcome
   lets you pick a look; the dock appears at the bottom and a menu bar at the
   top. The Windows taskbar stays unless you choose to hide it in the
   settings.
2. **Edit mode**: right-click a bar > edit; drag a widget; Ctrl+Z undoes it.
3. **Tray**: tray icons of running apps appear on the bar; click one.
4. **Quit and restore**: right-click the Start button on the bar and choose
   **Quit µShellNT** (also at the bottom of the Control Center); when the
   Windows taskbar was hidden for the shell, one more click confirms that it
   comes back. The bars close and the Windows taskbar is shown again.
   **Restart µShellNT** next to it starts the shell again. The same from a
   terminal: `ushellnt msg quit` / `ushellnt msg restart` (the app installs
   the `ushellnt` command alias).
5. **Crash safety**: if the shell crashes, the guard shows the Windows
   taskbar at once and starts the shell again; after three quick crashes it
   starts in safe mode (only built-in plugins, the default dock) and names
   the plugin that was loading. Safe mode can also be started on purpose,
   while the shell runs: the key **Ctrl+Alt+Shift+F11**, or
   `ushellnt msg safe-mode`. It then starts again in safe mode.
6. **Start with Windows**: off by default; turning it on uses the package's
   StartupTask, which Settings > Apps > Startup can turn off.

## Questions for Partner Center support

Asked before the first submission (docs/store-compliance.md, "Questions for
Microsoft"):

1. Our desktop shell hosts the notification area by registering a window of
   the class `Shell_TrayWnd` and passing every message on to Explorer. May it
   also receive apps' `ITaskbarList3` calls (progress, badges, thumbnail
   buttons) on that window while Explorer's taskbar is hidden, and set the
   default audio device through `IPolicyConfig`? Are these acceptable under
   policy 10.2.8?
2. Plugins are described as part of the product and installed only by the
   user from local files, with permissions shown. Are third-party QML/JS
   plugins acceptable under 10.2.2? Are third-party native libraries loaded
   into our own helper process acceptable too?
3. Is a global low-level keyboard hook for Win+number shortcuts and for kiosk
   mode acceptable with this explanation in the certification notes?
4. Is the `unvirtualizedResources` capability ever granted to a desktop
   customisation app for the per-user Fonts registry key only?
5. Is reading the virtual desktop list from Explorer's registry values (read
   only) acceptable?
6. Is a panel that installs and updates other apps with winget (the app's
   licence shown, Install pressed by the user) acceptable under 10.1 and
   10.2?
