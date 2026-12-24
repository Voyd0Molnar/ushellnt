# What the Microsoft Store allows a shell (December 2026)

The early check from ROADMAP 1.0: what the Store's policies (version 7.20)
and an MSIX package allow µShellNT, a dock and menu bar that runs next to
Explorer's taskbar or in its place. Every finding is marked:

- **OK**: works packaged and passes the policies as far as the documents say;
- **RISK**: works, but certification may question it, or it needs a check in
  the Windows VM;
- **BLOCKER**: does not work in the package as the code stands; a decision
  is needed before the Store build.

The spike that goes with it: `packaging/windows/AppxManifest.xml.in`,
`tools/msix-windows.cmd` (+ `.ps1`), `tools/msix-assets/`, and
`ShellState::packaged()`.

## Summary

| # | Finding | Mark |
|---|---|---|
| 1 | Full trust (`runFullTrust`), justified at submission | OK |
| 2 | Start at sign-in with a startup task, after the user agrees | OK |
| 3 | The guard, host and providers as separate programs in one package | OK (check in the VM) |
| 4 | Nothing written next to the program; state and settings in AppData | OK |
| 5 | Writes to HKCU stay in the package: cursor scheme, per-user fonts, kiosk's per-user policies do nothing | **BLOCKER** for those three features - decided 2026-12-11, see §5 |
| 6 | HKLM read only (machine info, administrators' policies) | OK |
| 7 | No services, no drivers | OK |
| 8 | Low-level keyboard hooks (Win+1..0, kiosk's Windows key) | RISK |
| 9 | `RegisterHotKey`, AppBars (`SHAppBarMessage`) | OK |
| 10 | Hiding Explorer's taskbar (auto-hide) changes the user's Windows | RISK (only as the user's own choice) |
| 11 | The notification area: our window of Explorer's tray class | RISK, possibly BLOCKER |
| 12 | Virtual desktops: a documented interface plus undocumented registry values (read only) | RISK |
| 13 | Windows notifications in our centre (`UserNotificationListener`) | OK (optional capability) |
| 14 | Price, trial and licence through the Store (`StoreContext`) | OK (code to write) |
| 15 | Plugins: code loaded at run time | RISK |
| 16 | Network (weather, calendars), privacy policy, age rating | OK (a privacy policy page needed) |
| 17 | VC runtime from the Store's VCLibs framework | RISK (check in the VM) |
| 18 | `ushellnt msg` from a terminal: an execution alias | OK |
| 19 | Windows Terminal in the shell's colours: an app extension with fixed schemes; the live fragment only unpackaged | OK (check in the VM) |

## Findings

### 1. Full trust - OK

A desktop program in an MSIX declares the restricted capability
`runFullTrust`; the Store approves it from a text on the Submission options
page that says what the program does with it. It runs at the user's level,
not in an app container, so the Win32 APIs the shell uses keep working.
[Capability declarations][caps]; [Publish your packaged desktop app][dist].

Proposed justification:

> µShellNT is a desktop shell: a dock and menu bar that replace or sit
> beside the Windows taskbar. It is a Win32 program (Qt) that reserves
> screen space as an AppBar, lists and switches the user's windows,
> shows the notification area, and runs its parts (the shell, a guard
> that restarts it after a crash, and helper processes for system
> information) as separate programs in the package. This needs a full
> trust desktop process. The package itself never runs elevated and
> declares no `allowElevation`; it installs no services or drivers, and
> changes nothing outside the user's own session without the user
> choosing it in the shell's settings. Only when the user asks for it -
> "Run as administrator" on an app's button (or Ctrl+Shift+click) - it
> asks Windows to start that program elevated, and Windows' own UAC
> prompt lets the user confirm or refuse each time.

### 2. Startup task - OK

`desktop:StartupTask` starts the guard at sign-in. A packaged desktop app may
set `Enabled="true"` to start from the first launch, but policy 10.2.8 wants
the user's consent before the user's Windows changes, so the manifest says
`Enabled="false"` and the welcome panel asks (`StartupTask.RequestEnableAsync`,
not written yet). Once the user turns it off in Settings or Task Manager,
only the user can turn it on again. [StartupTask][startup];
[desktop:StartupTask][startupxml]; [packaging extensions][ext].

### 3. Helper programs - OK, check in the VM

All programs live in `bin\` of the package; the guard starts the host, the
host starts `ushellnt-provider` for each provider. Processes a packaged
desktop app starts run in its package context, with its identity and the
same virtualised view of AppData and HKCU [behind the scenes][behind].
To check: `Shell.packaged` true in the host and the providers' logs show
the same state folder.

### 4. Files - OK

The package folder (WindowsApps) is read-only: portable mode is off when
packaged (`ShellState::usePortable()`). New files under %LOCALAPPDATA% and
%APPDATA% go to a private per-user, per-package copy that is read back
first and removed with the package; files that already existed in AppData
are changed in place [behind the scenes][behind]. So the state and settings
folders keep their paths in our code. Outside the package it looks
different: Explorer (and a text editor the user opens layout.json with)
sees the files under %LOCALAPPDATA%\Packages\<family>\LocalCache\Local\...,
not at %LOCALAPPDATA%\uShellNT. So "open the settings folder" and the docs
must name the private copy when packaged (to do; check the exact folder in
the VM).

### 5. HKCU writes - BLOCKER for three features

Every write under HKCU from a packaged desktop app lands in a private
per-app copy; reads merge the real registry with that copy
[behind the scenes][behind]. What we write there to change Windows does
nothing for Windows:

- the cursor scheme (`core/host/cursors.cpp`: Control Panel\Cursors, then
  `SPI_SETCURSORS`, which reads the real key);
- per-user fonts (`core/host/fonts.cpp`: HKCU\...\Fonts);
- kiosk mode's per-user policies (`core/host/kiosk.cpp`: DisableTaskMgr,
  NoRun, NoControlPanel).

The way out the platform offers, the restricted capability
`unvirtualizedResources` with `desktop6:RegistryWriteVirtualization`
disabled (Windows 11 can limit it to some HKCU keys), is meant "for certain
types of desktop PC games" and is "not intended to be used for other
scenarios" [flexible virtualization][flex]; [desktop6 element][desktop6].
Approval is unlikely. **Decision needed** (not in ROADMAP): leave these
three out of the Store build (greyed, with why), or find supported calls
(e.g. `SetSystemCursor` lasts only for the session; fonts could be loaded
per session with `AddFontResourceEx`; kiosk policies belong to
administrators through HKLM policy, which we only read).

**Decided 2026-12-11**: one version, the Store's; nothing that needs
bending the Store's rules or setting up by hand. Fonts: Inter and Symbols
Nerd Font come in the package (loaded by the shell; `uap4:SharedFonts`
too until 2026-12-24, when Partner Center refused it for this account); installing font files into Windows is gone. Kiosk: no policies
written; IT sets them with Group Policy or Intune, the shell only reads
and reports them. Cursors: `SetSystemCursor` for the session, shown again
at every start and Windows reload, nothing written - kept only if it
works from the installed package in the VM, otherwise removed.

### 6. HKLM - OK

We only read it (Windows version, BIOS, reboot pending, administrators'
policies in HKLM\Software\Policies\uShellNT). A package cannot write HKLM;
we do not need to.

### 7. Services and drivers - OK

None. Policy 10.2.4 requires an exception for non-Microsoft drivers and NT
services [policies][pol]; we have neither.

### 8. Low-level keyboard hooks - RISK

`WH_KEYBOARD_LL` (Win+1..0 in `winnumbers.cpp`, the Windows key in kiosk
mode) works in a full trust process [hooks][hooks]. Certification may read a
global keyboard hook as a key logger: say in "Notes for certification" what
it watches (the Windows key with digits only), that nothing is stored or
sent, and that it can be turned off.

### 9. Hotkeys and AppBars - OK

`RegisterHotKey` and `SHAppBarMessage` (reserving the bar's room) are
documented and need nothing from the package.

### 10. Explorer's taskbar hidden - RISK

`ABM_SETSTATE` auto-hide on Explorer's taskbar (`core/common/taskbar.cpp`)
changes the user's Windows. Policy 10.2.8: "supported methods and user
consent" to change any Windows setting [policies 7.18][pol718]. It is a
documented call; keep it a choice the user makes (welcome, settings), never
the default, and restore it when the shell quits (already so).

### 11. The notification area - RISK, possibly BLOCKER

`ushellnt.win.tray` makes its own topmost window of Explorer's class
`Shell_TrayWnd`, so `Shell_NotifyIcon` from other apps reaches it first, and
passes every message on to Explorer. There is no documented API to host the
notification area; 10.2.8 names "undocumented or unsupported APIs in
unsupported ways" as unsupported methods [policies 7.18][pol718]. Seelen UI,
another shell with a tray, is listed in the Store [Seelen UI][seelen], so
shells do pass, but how it gets the icons is not documented there.
**Ask Microsoft** before relying on it; a fallback is the tray off in the
Store build (Explorer's tray stays) - a product decision.

### 12. Virtual desktops - RISK

`IVirtualDesktopManager` is documented; the list of desktops and the
current one come from undocumented registry values under HKCU (read only,
so the virtualised registry still shows the real ones). Reading is not
changing Windows, but it is an undocumented use: mention it in the notes.

### 13. Windows notifications - OK, optional

`UserNotificationListener` needs package identity and the
`userNotificationListener` capability; the app calls `RequestAccessAsync`
from a UI thread, the user can say no or take it back in Settings, and then
the calls just return nothing - check `GetAccessStatus` first
[notification listener][notif]; [RequestAccessAsync][notifapi]. In the
manifest by default now that the Control Center uses it
(ushellnt.notifications; `tools\msix-windows.cmd -NoNotifications` leaves
it out). The access is asked for only when the user presses "Allow…" in
the Control Center or the welcome's What is missing, never at start.

### 14. Price, trial, licence - OK, code to write

`StoreContext.GetAppLicenseAsync` gives `IsActive` and `IsTrial`; a desktop
app hands `StoreContext` its window through `IInitializeWithWindow` before
any Store dialog. Trials (time-limited or not) are set in Partner Center
[trial][trial]; [in-app purchases and trials][iap]. No licence code of our
own (ROADMAP 1.0). Our build outside the Store (from source) has no Store
licence: it must run as the full program then (the code is MPL-2.0).

### 15. Plugins - RISK

Policy 10.2.2: a product "must not attempt to fundamentally change or extend
its described functionality ... through any form of dynamic inclusion of
code" [policies][pol]. Our plugins are QML (and, for providers, native
libraries) loaded at run time, third-party ones included. The listing must
describe plugins as the product's function; third-party plugins come from
their authors, not from a store of ours inside the app. **Ask Microsoft**
whether user-installed third-party plugins (QML, and native provider
libraries) are acceptable, and whether the plugin index (ROADMAP) may link
to downloads.

### 16. Network, privacy, age rating - OK

Weather, calendars and meetings go online only after the user sets them up
(ARCHITECTURE.md goal 5). Policy 10.5: an app that accesses, collects or
transmits personal information needs a privacy policy, its URL given in
Partner Center [policies][pol]: we need a privacy policy page (what goes
online: the weather location, the user's calendar addresses; nothing else).
Age rating: the IARC questionnaire at submission (a utility: no content of
its own).

### 17. VC runtime - RISK, check in the VM

The package depends on `Microsoft.VCLibs.140.00.UWPDesktop` (the Store
installs it with the app; a sideloaded test needs it installed first)
[prepare to package][prep]. Its MinVersion comes from the Windows SDK's
SDKManifest.xml. The framework may be older than the MSVC toolset we build
with (VS 2022 17.x); a program built with a newer toolset than its runtime
can fail to start. Check: install the test package in the VM and start it.
Fallback: ship the runtime in the package (windeployqt without
`--no-compiler-runtime`, drop the dependency).

### 18. The command line - OK

`ushellnt.com` beside `ushellnt.exe` (a command prompt prefers .com) does not
work from a package: the package folder is not on PATH. An execution alias
`ushellnt.exe` for `bin\ushellnt-msg.exe` (console subsystem) puts
`ushellnt msg ...` on PATH [uap5:AppExecutionAlias][alias].

### 19. Windows Terminal's colours - OK, check in the VM

(2026-12-16: the terminal theming is removed for 1.0, so none of this
section ships; kept as the record of what was found.)

The terminal theming (ROADMAP 0.3; `TerminalPalette`, `TerminalSetup`,
the Terminal panel) writes a JSON fragment with the scheme "uShellNT"
into `%LOCALAPPDATA%\Microsoft\Windows Terminal\Fragments\uShellNT`, the
folder Windows Terminal reads for fragments of unpackaged programs
[fragments][wtfrag]. Packaged, that does not work: the folder (and our
file) is new under %LOCALAPPDATA%, so Windows keeps it in the package's own
copy (§4) - `...\Packages\<family>\LocalCache\Local\Microsoft\Windows
Terminal\Fragments\uShellNT\colors.json` - and Windows Terminal, another
package, never sees it. A file that already existed in the real folder
would be changed in place (§4), but the Store build cannot count on one,
and making one from outside the package would mean starting a process
that breaks away from the package - not for a Store product.
Turning virtualization off for that folder (flexible virtualization's
`ExcludedDirectories`) needs the restricted `unvirtualizedResources`
capability [flexible][flex] - the same request as §5, refused for this.

Windows Terminal's documented route for packaged apps is an app extension:
`uap3:AppExtension Name="com.microsoft.windows.terminal.settings"` with a
`PublicFolder` whose `Fragments\` holds the JSON [fragments][wtfrag]. That
folder is inside the read-only package, so its schemes are fixed: the
package carries "uShellNT Light" and "uShellNT Dark" from the default theme
(`packaging/windows/terminal/Fragments/uShellNT.json`, kept in step with
the theme by tst_core's `terminalStaticFragment`; installed to
`terminal\` of the package). The user picks one in a profile's
Appearance; Windows Terminal's own setting for a scheme per light and dark
mode switches between them with Windows.

What the code does: it writes the fragment as always, then, packaged, looks
for the package's copy (`TerminalSetup::redirected`); when Windows put it
there it removes the copy, writes no fragment for the rest of the run and
the Terminal panel says so. PowerShell's colours (`psreadline.ps1`) and
the oh-my-posh and Starship themes are still written and follow every
change; the profile line names them where they really are, in the
package's copy (`TerminalSetup::outside`) - other programs may read
there. Documents is not virtualized, so the line written into the user's
PowerShell profile is the one PowerShell reads.

The switch "Terminal follows the shell's colours" is off by default: it
changes another program's look (Windows Terminal's PowerShell, Windows
PowerShell and Command Prompt profiles, through the fragment's
`"updates"`, never its settings.json), which the user should ask for (the
policies' spirit of 10.2.x - no changes to the user's other software
without consent). It sets only `colorScheme`: PSReadLine's default colours
are the 16 console colours, so PowerShell's syntax colours follow without
touching its command line or $PROFILE. The fixed fragment in the package
updates no profile, since the user could not turn that off. The profile
line is added or removed only with a button, after the panel shows it;
the execution policy is only read (Windows PowerShell's default
"Restricted" runs no profile - the panel says so).

To check in the VM:
- Packaged (Developer Mode, `Add-AppxPackage`): Windows Terminal lists
  "uShellNT Light" and "uShellNT Dark" after it starts again, and its
  Extensions page names µShellNT; whether it wants the fragments in
  `<PublicFolder>\Fragments` (as here) or in the public folder itself.
- Packaged: the log line "Windows keeps ... in the package's own copy"
  appears once, and the copy under `LocalCache\Local\Microsoft\Windows
  Terminal` is gone again; the profile line's path (in LocalCache\Roaming
  or \Local) exists and PowerShell runs it.
- Unpackaged: with the switch on, a new Windows Terminal (all windows
  closed first) shows PowerShell, Windows PowerShell and Command Prompt in
  "uShellNT"; PowerShell 7's profile too when installed (its GUID); a
  colour scheme set on a profile in settings.json still wins.

## Questions for Microsoft (Partner Center support, before submitting)

(Superseded by [../store-compliance.md](../store-compliance.md), which
checks every feature, splits the Store and GitHub editions and asks
these again with Q6.)

1. A shell that hosts the notification area by registering a window of the
   class `Shell_TrayWnd` and forwarding every message to Explorer: does
   this pass 10.2.8, or is there a supported way to receive other apps'
   notification icons?
2. 10.2.2 and plugins: may users install third-party plugins (QML, and
   native libraries for system information) that the product loads at run
   time, if the listing describes plugins as the product's function?
3. A global low-level keyboard hook for Win+digit shortcuts and for a
   kiosk mode: acceptable with an explanation in the certification notes?
4. Is `unvirtualizedResources` (HKCU Control Panel\Cursors and the per-user
   Fonts key only) ever granted to a non-game desktop customisation app?
5. Reading the virtual desktop list from Explorer's registry values (read
   only): acceptable?

## Not covered yet

- `StoreContext` licence/trial code. (The startup task's consent step is
  now the welcome's Start page, `core/host/autostart.cpp`: C++/WinRT in
  the host, the task's state shown, Settings - Apps - Startup offered once
  the user turned it off there.)
- Opening the real settings folder when packaged.
- ARM64 (ROADMAP 1.0) and the translations' Store listings (the manifest
  declares en-us only).
- Signing for anything but a local test: the Store signs the real package.

[caps]: https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/app-capability-declarations
[dist]: https://learn.microsoft.com/en-gb/windows/apps/desktop/modernize/desktop-to-uwp-distribute
[startup]: https://learn.microsoft.com/en-us/uwp/api/windows.applicationmodel.startuptask
[startupxml]: https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-desktop-startuptask
[ext]: https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/desktop-to-uwp-extensions
[behind]: https://learn.microsoft.com/en-us/windows/msix/desktop/desktop-to-uwp-behind-the-scenes
[flex]: https://learn.microsoft.com/en-us/windows/msix/desktop/flexible-virtualization
[wtfrag]: https://learn.microsoft.com/en-us/windows/terminal/json-fragment-extensions
[desktop6]: https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-desktop6-registrywritevirtualization
[pol]: https://learn.microsoft.com/en-us/windows/apps/publish/store-policies
[pol718]: https://learn.microsoft.com/en-us/windows/apps/publish/store-policy-archive/store-policy-7-18
[hooks]: https://learn.microsoft.com/en-us/windows/win32/winmsg/about-hooks
[seelen]: https://github.com/eythaann/seelen-ui
[notif]: https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/notification-listener
[notifapi]: https://learn.microsoft.com/en-us/uwp/api/windows.ui.notifications.management.usernotificationlistener.requestaccessasync
[trial]: https://learn.microsoft.com/en-us/windows/uwp/monetize/implement-a-trial-version-of-your-app
[iap]: https://learn.microsoft.com/en-us/windows/uwp/monetize/in-app-purchases-and-trials
[prep]: https://learn.microsoft.com/en-us/windows/msix/desktop/desktop-to-uwp-prepare
[alias]: https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-uap5-appexecutionalias

Also: [MakeAppx](https://learn.microsoft.com/en-us/windows/msix/package/create-app-package-with-makeappx-tool),
[signing an MSIX](https://learn.microsoft.com/en-us/windows/msix/package/sign-msix-package-guide),
[Store policies change history](https://learn.microsoft.com/en-us/windows/apps/publish/store-policies-change-history).
