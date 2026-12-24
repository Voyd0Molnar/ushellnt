# Microsoft Store compliance, feature by feature (December 2026)

µShellNT ships in two editions from one code base:

- **store**: the MSIX in the Microsoft Store. This is the main edition and
  is kept strictly to the Store's policies.
- **github**: a zip on the project's GitHub Releases. It has everything the
  Store edition has, plus what the Store would refuse.

The switch is CMake's `USHELLNT_EDITION` (`store` by default). What only the
GitHub edition does is one table in `core/common/edition.h`. Once Microsoft
answers a question below, a feature can move from one edition to both by
changing one line there.

This page checks every feature against the Microsoft Store Policies, version
7.20 (effective 22 October 2026) [pol]. It also checks the capabilities the
package declares [caps]. It builds on the earlier spike,
[research/2026-12-store-policy.md](research/2026-12-store-policy.md), which
covers the packaging mechanics: virtualised AppData and HKCU, the startup
task, the VC runtime and the execution alias.

## How to read the verdicts

- **OK**: nothing in the policies speaks against it, and the package
  declares what it needs.
- **Conditional**: allowed when something is true: a consent step, a
  sentence in the listing or the certification notes, a privacy-policy
  entry, or a capability justification. The table says whether the code
  already meets the condition.
- **Refused → GitHub**: the policy text rules it out, as read here. It is
  compiled out of, or never reached in, the Store edition.
- **Unknown**: the policy text does not settle it, or only a test in the VM
  can. The table names the question for Microsoft or the test.

Each verdict also has a basis:

- **E** (explicit): the policy or capability documentation says so in
  words.
- **I** (inference): our reading of the policy's text or intent, or a
  precedent: another app in the Store that does the same.

Section numbers move between policy versions, as the change history shows.
The numbers here are those of 7.20 as the 2026-12 research read it.

### The policy texts this rests on

- **10.1** (distinct function and accurate representation): the listing
  must describe what the product does.
- **10.2.2**: a product must not change or extend its *described*
  functionality through dynamic inclusion of code in a way that breaks the
  policies. Its example: downloading a remote script and then running it.
  The rule is about changing what was described, not about loading code at
  all. A product whose described function is plugins does not change by
  loading plugins.
- **10.2.4**: drivers and NT services need an exception. We have neither.
- **10.2.8**: changing the user's Windows settings, preferences, settings UI
  or overall experience needs a supported method and the user's consent.
  Unsupported methods "include but are not limited to" accessibility APIs
  and "undocumented or unsupported APIs in unsupported ways".
- **10.5** (personal information): a product that collects or sends
  personal information needs a privacy policy, with its URL in Partner
  Center.
- **10.8** (financial transactions): digital content and features are sold
  through the Store's commerce.
- **11.16** (generative AI transparency, added in 7.19): applies only if a
  generative feature ships. None does today; "Widget from a description"
  would need it.
- **Restricted capabilities**: `runFullTrust` is approved from a written
  justification at submission [caps].
  - We declare **none** of `allowElevation`, `unvirtualizedResources`,
    `packageManagement`, `appDiagnostics`, `inputInjectionBrokered`,
    `uiAccess` or `broadFileSystemAccess`.
  - `unvirtualizedResources` is documented as meant for some PC games and
    "not intended to be used for other scenarios" [flex].

## The verdicts

| # | Feature | Mechanism | Verdict | Basis | Condition / reason | Met? |
|---|---|---|---|---|---|---|
| 1 | The shell as a desktop program | `runFullTrust`, Win32 | Conditional | E (caps) | A justification on the Submission options page. Its draft (research §1) says that programs the user picks to run as administrator ask Windows for elevation through UAC (#19). | Yes |
| 2 | Start at sign-in | `desktop:StartupTask Enabled="false"`, `RequestEnableAsync` from the welcome | OK | E 10.2.8 | Consent first | Yes |
| 3 | Reserving the bar's room; a bar that hides automatically | `SHAppBarMessage` (AppBar; `ABM_SETAUTOHIDEBAREX` for the auto-hidden bar's own edge) | OK | E (documented API) | Only our own bar's registration; Explorer's taskbar is not touched (that is #4) | – |
| 4 | Hiding Explorer's taskbar ("replace the taskbar") | `ABM_SETSTATE` auto-hide on Explorer's taskbar | Conditional | E 10.2.8 | A documented call. It must be the user's own choice, never the default, and undone when the shell quits. | Yes (research §10) |
| 5 | Notification area (tray) | A topmost window of the class `Shell_TrayWnd` (`ushellnt.win.tray`). `Shell_NotifyIcon` reaches it first; every message is passed on to Explorer. | Conditional, by precedent | I | On paper, 10.2.8's "undocumented APIs" clause could apply. But Seelen UI, a shell in the Store, ships a tray widget, and the open-source spy-window technique (systray-util) is this same pattern. Conditions: every message goes on to Explorer unchanged, so Explorer's own tray keeps working; it is described in the listing and the certification notes; Q1 is confirmed with Microsoft. | Pass-through yes; Q1 open |
| 6 | Tray balloons as our notifications | Removed for 1.0 (2026-12-16): balloons go on to Explorer unchanged (#5) | – | – | – | – |
| 7 | Progress, badges and thumbnail buttons **taken from Explorer** | Writing the `TaskbandHWND` property on **Explorer's own** taskbar window; passing the apps' taskbar calls on to Explorer's taskband with its private messages and `SHAllocShared` copies; the layout's `progressNextToExplorer` | **Refused → GitHub** | I, from E 10.2.8 | It changes the state of another program's window through undocumented messages and memory. That is "undocumented or unsupported APIs in unsupported ways", and no precedent is known. The Store edition receives those calls only on the tray provider's **own** `Shell_TrayWnd`, while Explorer's taskbar is hidden or gone (the same class as #5). It passes nothing on to Explorer and has no "next to Explorer" switch: the apps widget's menu shows it unavailable, with a note saying why. No public API lets another program watch a copy of those calls while Explorer receives them. | Gated (`explorer-taskband`) |
| 8 | Pressing a thumbnail button | `WM_COMMAND` to the app, per the `ITaskbarList3` contract | OK | I | Only buttons the app itself sent us | Yes |
| 9 | Managing windows (activate, minimise, close, place, scratchpads, slide in) | `ShowWindow`, `SetWindowPos`, `WM_CLOSE` | OK | E (documented) | User actions only; hidden windows come back when the shell quits | Yes |
| 10 | Bringing a window to the front | `AllowSetForegroundWindow` | OK | E | – | – |
| 11 | Win+1…0 | `WH_KEYBOARD_LL` hook (`winnumbers.cpp`) | Conditional | I | No text forbids it, but certification may read a global hook as a key logger. The certification notes say it looks only at these key combinations and keeps and sends nothing (Q3). It is installed only while a bar has the apps widget (or kiosk mode is on); there is no separate switch for it yet. | Yes (certification notes) |
| 12 | Global shortcuts | `RegisterHotKey` | OK | E | – | – |
| 13 | Virtual desktops | Reading Explorer's registry values (undocumented, read only); switching with the user's own Ctrl+Win+arrow keys via `SendInput` | Conditional / Unknown | I | Reading changes nothing. `SendInput` is documented and sends only shortcuts Windows gives every user. Q5. | Q5 open |
| 14 | Keyboard layout switch | `WM_INPUTLANGCHANGEREQUEST` to the front window | OK | E (documented) | – | – |
| 15 | Default audio output | `IPolicyConfig::SetDefaultEndpoint` (undocumented COM) | Conditional, by precedent | I | The interface is undocumented, which 10.2.8 names. But EarTrumpet, in the Store for years, switches devices this way. The user picks the device, so consent is given. Ask with Q1 to be sure; moving it to `edition.h` is one entry plus a guard in `audio.cpp`. | Precedent |
| 16 | Per-app volume, mute, microphone | WASAPI session and endpoint APIs | OK | E | – | – |
| 17 | Cursor themes | – | – | – | Cut for 1.0 (2026-12-16): the shell no longer changes Windows' cursors | – |
| 18 | Fonts | Inter and Symbols Nerd Font in the package, loaded by the shell for itself; no `windows.sharedFonts` (Partner Center refused it for this account, 2026-12-24) | OK | E | Installing them into the user's Windows is the GitHub edition's (`fonts-install`, below) | Yes |
| 18a | Nerd Fonts downloaded by the fonts panel | – | – | – | Cut for 1.0 (2026-12-16): the panel no longer downloads fonts; a Nerd Font the user installs in Windows shows up in it like any other | – |
| 19 | An app's "Run as administrator" (its menu, Ctrl+Shift+click; windows/1.6 `launchElevated`) | `ShellExecuteEx runas`: Windows shows UAC each time | Conditional | I | The package itself never elevates and declares no `allowElevation`. Each one is a program the user picks and confirms in UAC; packaged apps are never offered, kiosk mode refuses it. The certification notes and the full-trust justification draft (research §1) say so. | Yes (certification notes) |
| 20 | Ending a process (task manager) | `TerminateProcess`, `Stop-Process` | OK | I | The user asks for it and confirms | Yes |
| 21 | Kiosk mode | `WH_KEYBOARD_LL` blocks the Windows key; apps closed at the set reset; Windows policies only read (IT sets them by GPO or Intune) | Conditional | I + E (HKCU virtualised) | It is turned on by the machine's owner or IT, and the limits are shown. The certification notes must mention the hook (#11). Writing per-user policies is the GitHub edition's only (`kiosk-policies`, below). | Yes |
| 22 | Get apps | `winget install --source winget`, started by the Install button beside the shown licence; never the msstore source's terms | Conditional | I | winget is Microsoft's own documented tool. Install only on a click, licence shown, terms of the msstore source never accepted for the user. The listing must say the panel installs apps from winget (10.1). Q6. | Yes; Q6 open |
| 23 | Plugin installer | From a folder or archive the user has. Nothing downloaded, no index online. Permissions in words, then the user says yes. | Conditional, by precedent | E 10.2.2 + I (Seelen UI) | 10.2.2 refuses code that changes the *described* function. Seelen UI is in the Store with widgets, plugins and themes from its resource hub. Conditions: (a) the listing describes plugins (widgets, panels, cards, themes, providers) as the product's function; (b) the install is started by the user, with the permissions shown and agreed; (c) nothing is fetched by the shell itself; (d) plugins run inside the shell's permission gates (`launch`, `processes`, `windows`, network allow-list, secrets). QML/JS plugins meet all four. **Third-party native providers** (a DLL loaded by `ushellnt-provider`) run outside those gates, with full trust: Q2. | (b)(c)(d) yes; (a) listing to write; Q2 open |
| 24 | Script widget, `Shell.command`, command palette commands | The user's own commands, run by the core's `Command`. Plugins need `processes`; non-official plugins an allow-list. | Conditional | E 10.2.2 | 10.2.2's example is a *remote* script downloaded and run. Nothing here is fetched from the network: commands are typed by the user or come with a plugin they installed (#23). Condition: it stays that way, and the listing mentions command widgets. | Yes |
| 25 | Remote hosts | Opens ssh, wsl, docker, `vmconnect`, Remote Desktop; `Start-VM` only when the user may | OK | I | User actions; no UAC, no prompts of ours | Yes |
| 26 | Windows' notifications in our centre | `userNotificationListener` capability; `RequestAccessAsync` when the user presses Allow | Conditional | E | The capability is declared and Windows asks the user | Yes |
| 27 | Price, trial, licence | `StoreContext` | OK | E 10.8 | Store commerce only | Yes |
| 28 | AI usage | Counts from other tools' local logs (never prompts or answers); admin keys in Credential Manager; HTTPS to the OpenAI and Anthropic APIs | Conditional | E 10.5 | A privacy-policy entry. The listing names the services only to describe them, implying no affiliation. | Policy page to write |
| 29 | Weather, calendars, meetings | Through the netgate, after the user sets them up | Conditional | E 10.5 | A privacy-policy entry: the weather location and calendar addresses | Policy page to write |
| 30 | Privacy indicators | Read-only: `ConsentStore`, Core Audio sessions | OK | I | Local, read only | Yes |
| 31 | Terminal theming | Removed for 1.0 (2026-12-16): the shell writes nothing for Windows Terminal or PowerShell | – | – | – | – |
| 32 | Wallpaper and glass | Reading the wallpaper; `DwmSetWindowAttribute` on our own windows | OK | E | – | – |
| 33 | Soundtrack | Removed for 1.0 (2026-12-16) | – | – | – | – |
| 34 | Presets, sharing, layout and YASB import | Files the user picks; nothing executed | OK | I | – | Yes |
| 35 | Deployment by policy | HKLM policies read; ADMX templates | OK | E | – | Yes |
| 36 | `ushellnt msg` | `uap5:AppExecutionAlias` (`ushellnt.exe`, console subsystem) | OK | E | – | Yes |
| 37 | Bug report bundle | A local zip the user sends themselves | OK | I | Mention it in the privacy policy (what the bundle holds) | Policy page |
| 38 | Telemetry | None. Nothing goes online unasked. | OK | E 10.5 | – | Yes |
| 39 | VPN, network drives, printers | `rasphone` (asks for credentials itself), `WNetAddConnection2` with saved credentials, `EnumPrinters` | OK | E (documented) | User actions | Yes |
| 40 | Workspaces from GlazeWM or komorebi | Their own IPC | OK | I | – | – |
| 41 | Files dropped on an app button open with that app (windows/1.7 `launchWithFiles`) | Desktop app: `ShellExecuteEx` with its .exe and each path quoted (never a script, never a command shell); Store app: `IApplicationActivationManager::ActivateForFile` | OK | E (documented) | Only the files the user dropped, only existing local or share paths, only the app they were dropped on (no fallback to another app); refused in kiosk mode | Yes |
| 42 | Workspace grid (experimental): virtual desktops laid out and moved through as a grid, its overview | The rows and switching of #13 and #40, nothing more: the grid is only how the widget orders them and which one a step goes to. Ctrl+Win+arrows through the `WH_KEYBOARD_LL` hook of #11, only while the user turned on the grid's keys and the shell replaces the taskbar; the provider's own Ctrl+Win+Left/Right (`SendInput`, injected) pass on to Explorer | Conditional (as #11 and #13) | I | No undocumented virtual-desktop interface is used, so both editions have it and nothing new is gated. The certification notes' entry for the hook (#11) must add these four keys. Off by default (no grid, no keys). | Notes to write |
| 43 | A Store update while the shell runs (Store edition only) | `PackageCatalog.OpenForCurrentPackage().PackageStaging` (complete) hears that the Store staged an update; a quiet offer (Restart now / Later), or with the layout's `updateWhenLocked` (on unless false, never in kiosk mode) a restart once the session has been locked for two minutes; the shell's providers and host end (exit code 74) and the guard asks the Store to install: `StoreContext.GetAppAndOptionalStorePackageUpdatesAsync` then `TrySilentDownloadAndInstallStorePackageUpdatesAsync`; Windows restarts the guard through `RegisterApplicationRestart` | OK | E | The Store's own update, through the Store's API: nothing of ours downloads or installs anything, no capability is needed, the user's apps are never closed and nothing is forced (core/host/packageupdate.h, core/guard/storeupdate.h). The GitHub edition compiles none of the Store calls. | – |
| 44 | `ushellnt dev <folder>`: a plugin author's folder loaded into the running shell for the session, reloaded on every save (core/host/devmode.cpp) | Nothing installed or copied; the folder is the user's own, started by them on the command line; the same gates as #23 (policy, permissions, `ushellnt.*` refused) | Conditional | E 10.2.2 + I | The same QML/JS code #23 installs, only from a folder in place of a copy. To keep it away from anyone who is not writing a plugin, the Store edition does it only with Windows' Developer Mode on (`AppModelUnlock\AllowDevelopmentWithoutDevLicense`, which an administrator can turn off); otherwise it refuses and names `ushellnt install`. The GitHub edition always. Providers are not reloaded (they load at start) | Yes |
| 45 | Safe mode asked for: the way-out key Ctrl+Alt+Shift+F11 and `ushellnt msg safe-mode` (docs/support.md) | `RegisterHotKey` (#12), held by the guard; the command is #36 | OK | E (`RegisterHotKey`) | No Start menu entry of its own: that took a second `<Application>`, and packages with several do not pass Store certification (Microsoft's page on the manifest's `Applications` element; WACK "Application count", 2026-12-22) | WACK |
| 46 | Network widget: the connection, Wi-Fi networks in reach and joining one, the Wi-Fi and Bluetooth switches (plugins/ushellnt.win.network, ushellnt.widget.network) | Documented APIs only: `NetworkInformation` (connection profile, connectivity level, signal bars, cost) on its `NetworkStatusChanged`; the Native Wifi API (`WlanScan`, `WlanGetAvailableNetworkList`, `WlanConnect` with Windows' own profile or an open network, `WlanDisconnect`, `WlanRegisterNotification`); `Windows.Devices.Radios.Radio` (`RequestAccessAsync`, `SetStateAsync`). The `radios` and `location` device capabilities | Conditional | E | No password ever passes through the shell: a secured network without a profile opens Windows' own list (`ms-availablenetworks:`). An open network is joined only after a warning. Networks are scanned only while the list is open. The `location` capability is there because Windows 11 24H2 gives Wi-Fi names only to apps allowed location: the certification notes explain both; a privacy-policy line says the names are read locally and never sent. Without location the list says so and links to its settings | Yes (VM check of the 24H2 prompt still to do) |
| 47 | Window previews on hover (core/host/windowpreview.cpp, plugins/ushellnt.widget.apps) | Documented API only: `DwmRegisterThumbnail`, `DwmUpdateThumbnailProperties`, `DwmQueryThumbnailSourceSize`. Windows draws the picture into our own window; the shell never gets its pixels, keeps or sends nothing | OK | E | The official apps widget's alone: `WindowPreview` stays empty in other plugins | Yes |
| 48 | Files in the search (plugins/ushellnt.win.files) | Documented API only: the Windows Search index over OLE DB (`Search.CollatorDSO`, read only by design), `IShellItemImageFactory` for a preview the user asks for, `ShellExecuteEx` and `SHOpenFolderAndSelectItems` for what the user chooses | OK | E | Names only, only while the user types in the search; nothing leaves the computer; a switch in Settings | Yes |
| 49 | "Search the web" in the search (core/host/websearch.h, `Shell.searchWeb`) | `AssocQueryString` finds the user's own default browser, which is started with the words and uses its own search engine; a browser that cannot be asked so gets an https address (duckduckgo.com) | OK | E | Only when the user chooses that line; nothing is sent while typing; a switch in Settings | Yes |
| 50 | The desktop while Explorer does not run (core/host/noexplorer.h, wallpaper.h, appbar.cpp) | Documented API only: `GetShellWindow`, `SPI_SETWORKAREA` for the session, `SetWinEventHook` (minimised windows; the window list), `SetWindowPos`, `RegisterHotKey`, the hook of #11 for the Windows key alone and Win+arrows, `GetPackagesByPackageFamily` and an app's own execution alias, `explorer.exe` started when the user asks | OK | I | Nothing here ends Explorer, replaces it in Windows (no Winlogon `Shell` value, no Shell Launcher) or tells the user to; with Explorer running none of it is on. Desktop only the user's own wallpaper; no setting is written | Yes (certification notes: the hook) |

## What changes in the Store edition today

Only #7 is refused. It is gated under the name `explorer-taskband`:

- **`plugins/ushellnt.win.windows/windows.cpp`**:
  - It never writes `TaskbandHWND` on Explorer's window, only on the tray
    provider's own `Shell_TrayWnd`, and only while Explorer's taskbar is
    hidden or gone.
  - It passes no taskbar call on to Explorer's taskband.
  - `setProgressNextToExplorer` stays off.
  - Without the tray provider running, or while Explorer's taskbar shows,
    our buttons get no progress, badges or thumbnail buttons. Explorer's
    buttons have them.
- **`core/host/shell.cpp`** and **`host.cpp`**:
  `Shell.progressNextToExplorer` is always false, the setter refuses, and
  the provider is only ever told "off".
- **`plugins/ushellnt.widget.apps/Apps.qml`**: Start's menu item "Progress
  and badges here too" is hidden.
- Two writes the Store's package cannot make (not refused by policy, but
  they would stay inside the package) are gated the same way:
  `fonts-install` (`core/host/fonts.cpp`; the fonts panel's
  install row is hidden) and `kiosk-policies` (`core/host/kiosk.cpp`; the
  kiosk set-up's check box is hidden, `msg kiosk on --policies` refuses
  and a `"policies"` in the layout does nothing). Their registry and font
  writes are compiled into the GitHub edition only.
- **`Shell.edition`** and **`Shell.editionAllows(name)`**: for QML.
  **`Edition::allows`**: for C++.

Packaging:

- **`tools\package-windows.cmd`**: takes `store|github`. Both editions are
  unpackaged-capable builds of the same sources.
- **`tools\msix-windows`**: refuses to pack a stage whose `bin\edition` says
  `github`.
- **The Store manifest**: declares nothing only the GitHub edition needs.
  The GitHub edition is not packaged at all, so it needs no capability.
- **`tools/check-msix-manifest.py`** (run by `tools/check-sources.py`):
  every capability the manifest can declare is explained in
  `packaging/store/certification-notes.md`, none the Store would not grant
  is there, the start-up task is off until the user turns it on, and every
  picture, program, font and folder it names exists.
- **`packaging/store/README.md`**: what only the maintainer can do (the
  name, the identity, the privacy policy's address, the listings).

## The GitHub edition

```
tools\package-github.cmd x64
```

This leaves `%LOCALAPPDATA%\ushellnt-package-github\stage` and, beside
it, `uShellNT-<version>-github-x64.zip` with its `.sha256`. The zip is what
goes on a GitHub Release, one per architecture; docs/releasing.md has the
steps.

- **Install**: unpack it anywhere and run `bin\ushellnt-guard.exe`. The VC
  runtime comes inside (there is no Store framework outside a package).
- **Settings**: by default they go to %LOCALAPPDATA%\uShellNT like any
  unpackaged program. An empty file named `portable` next to the program
  keeps them beside it instead.
- **Signing**: the zip is not signed, so SmartScreen warns the first time
  it starts. The `.sha256` published beside it is how a user checks it;
  `tools\zip-deterministic.ps1` packs the same stage into the same bytes,
  so the hash is stable.
- **Updates**: none built in. The Store edition updates through the Store.
  The GitHub edition is updated by downloading the next zip.
- **Removing it**: `Uninstall.cmd` beside `bin\` (`packaging/github/`):
  `msg cleanup now` and `msg quit` while the shell runs, the taskbar back,
  the `Run` value removed when it is this copy's or a dead one's, the
  settings only if asked. It and `Restore-taskbar.cmd` work with Windows'
  own tools when the program cannot run.
- **Notices**: `bin\THIRD-PARTY-NOTICES.txt`, written by
  `tools\third-party-notices.ps1` from the files the stage holds.
- **Release notes**: `packaging/github/RELEASE-NOTES-1.0.md` compares the
  two editions for users.

What the GitHub edition has that the Store's does not:

- **Today**: #7. That is progress, badges and thumbnail buttons with
  Explorer's taskbar showing, passed on to Explorer and taken from Explorer's
  window, plus "Progress and badges here too". Also the two writes listed
  below.
- **Automatically, being unpackaged**: real paths for the settings folder.
- **Back from the Store-only decision** (research §5; the Store's package
  cannot write these, its HKCU and AppData writes stay in the package). Each
  is behind `Edition::allows("…")`, its registry code compiled into the
  GitHub edition only, and each keeps what was there before and puts it
  back:
  - `fonts-install`: the fonts panel's "Install in Windows" copies Inter and
    Symbols Nerd Font into `%LOCALAPPDATA%\Microsoft\Windows\Fonts` with
    their HKCU Fonts values (what Windows' own per-user Install does), so
    terminals and editors keep them. "Remove from Windows" takes out the
    files it copied and puts back any value it replaced
    (`<state>/fonts-installed.json`).
  - `kiosk-policies`: the kiosk set-up's "Also switch off Task Manager, the
    Run box and Control Panel" (or `msg kiosk on <code> --policies …`)
    writes `DisableTaskMgr`, `NoRun` and `NoControlPanel` under HKCU
    Policies. When kiosk mode ends each value goes back to what it was,
    removed if it was not there. A crash puts them back at the next start
    with kiosk mode off (`<state>/kiosk-policies.json`).

`tools/check-sources.py` holds this list and `core/common/edition.h`'s
`githubOnly[]` to each other (the same names here and there), checks that
each name is asked for in the shell (`Edition::allows`,
`Shell.editionAllows`), and refuses a name asked for that the list lacks -
`Edition::allows` answers yes to names it does not know, so a typo would
switch a GitHub-only feature on in the Store's build. `tst_githubedition`
asks `Edition::allowsIn` for both columns in either build.

Tests run the Store edition (the default). Building with
`-DUSHELLNT_EDITION=github` runs the GitHub path of the same tests:
`tst_thumbbuttons`' `progressNextToExplorerSetting`,
`tst_widgets`' `fontsInstallGitHubOnly` and `tst_kiosk`'s
`policiesGitHubOnly` check both. They use stand-ins only:
`USHELLNT_FONTS_DRYRUN` and `USHELLNT_KIOSK_POLICIES_DRYRUN`.

## Questions for Microsoft

Ask Partner Center support before the first submission. Q1–Q5 repeat and
refine the 2026-12 research; Q6 is new.

1. **Tray and audio**:
   - A shell that hosts the notification area by registering a window of
     the class `Shell_TrayWnd` and passing every message on to Explorer: is
     this acceptable under 10.2.8? (Seelen UI in the Store shows a tray.)
   - May the shell also receive the apps' `ITaskbarList3` calls (progress,
     badges, thumbnail buttons) on that window while Explorer's taskbar is
     hidden?
   - Is the default audio device set through `IPolicyConfig` acceptable, as
     EarTrumpet does?
   - If the answer to all three is yes, #7 could come to the Store as well.
2. **10.2.2 and plugins**:
   - With plugins described as the product's function and installed only
     by the user from files they have, are third-party QML/JS plugins fine?
     We believe so, given the Seelen UI precedent.
   - Are third-party **native** provider libraries (DLLs loaded into our
     own helper process) acceptable too? Or must the Store edition accept
     only QML/JS plugins from third parties?
3. **Keyboard hook**: a global low-level keyboard hook for Win+digit
   shortcuts and for kiosk mode. Is it acceptable with an explanation in the
   certification notes?
4. **`unvirtualizedResources`**: is it ever granted to a desktop
   customisation app, for the per-user Fonts key only? If not, that stays
   in the GitHub edition.
5. **Virtual desktops**: is reading the virtual desktop list from
   Explorer's registry values (read only) acceptable?
6. **Installing other apps**: a panel that installs and updates other apps
   with winget (`--source winget`, the app's licence shown, Install pressed
   by the user). Is that acceptable for a non-store product under 10.1 and
   10.2?

## What the shell leaves behind

Every change the shell makes in Windows, and how it is undone on each way
the shell can end (quit, crash, kills, sign-out, Store update, uninstall,
safe mode), is one table in
[system-changes.md](system-changes.md). It is what #4's "undone when the
shell quits" rests on.

## What has to be done before submission

- [ ] Run the VM checks in [system-changes.md](system-changes.md): the
      taskbar after kills, a Store update and safe mode.
- [ ] Write the certification notes: #5 tray pass-through, #11 and #21
      keyboard hook, #13 desktops, #15 audio device, #19 UAC actions, #22
      winget, #23 plugins, #24 commands.
- [x] Fix the full-trust justification (#1, #19): research §1 updated.
- [ ] Write the listing (10.1): plugins and command widgets as the
      product's function (#23, #24), Get apps (#22), and the AI usage
      services named only descriptively (#28).
- [ ] Publish a privacy-policy page (10.5): weather location, calendar
      addresses, AI admin keys and calls, what the bug report bundle holds.
      No telemetry.
- [ ] Send Q1–Q6 to Microsoft. On each answer, move features between the
      columns in `core/common/edition.h`.

[pol]: https://learn.microsoft.com/en-us/windows/apps/publish/store-policies
[caps]: https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/app-capability-declarations
[flex]: https://learn.microsoft.com/en-us/windows/msix/desktop/flexible-virtualization

Also: [Store policies change history](https://learn.microsoft.com/en-us/windows/apps/publish/store-policies-change-history),
[Seelen UI](https://github.com/eythaann/Seelen-UI) and its
[Store listing](https://www.microsoft.com/en-us/p/seelen-ui/9p67c2d4t9fb),
[systray-util](https://lib.rs/crates/systray-util) (the spy-window tray
technique).
