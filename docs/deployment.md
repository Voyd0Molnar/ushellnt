# Deploying µShellNT in an organisation

For organisations µShellNT comes in one form: the package from the
Microsoft Store (MSIX). There is no MSI and no separate "enterprise"
build. A zip on GitHub Releases also exists, but it is unsigned, has no
updates and is meant for individuals (`packaging/github/README-first.txt`);
this page does not cover installing it (it reads the same policies).
Everything an administrator sets goes
through Windows' own tools: the Store app is
installed with Intune, winget or Configuration Manager, and it is
configured with Group Policy or Intune through the administrative template
in `packaging/policy`.

## 1. Installing the app

The Store's product id is written as `<product id>` below (a 12-character
id that starts with `9`; it is on the app's Store page and in
`winget search ShellNT --source msstore`).

### Intune

Apps > Windows > Add > **Microsoft Store app (new)**, search for µShellNT,
and assign it. Choose the install context:

- **User**: installed for each assigned user when they sign in.
- **System**: installed for every user of the device.

Intune installs and updates it through winget and the Store; the device
needs access to the Store's services, but the Store app itself can be
hidden from users (the "Turn off the Store application" policy does not
stop installs made by Intune or winget).

### winget (scripts, Configuration Manager, other tools)

```powershell
winget install --id <product id> --source msstore --accept-package-agreements --accept-source-agreements
```

Run as SYSTEM, winget installs the package for every user of the device
(the "System" context above); run as the user, for that user. The same
command works from a Configuration Manager script deployment, a
Configuration Manager "Microsoft Store app" (current branch), or any other
tool that runs a command on the device. `winget upgrade --id <product id>`
updates it; the Store updates it by itself too.

### What cannot be done

- **No MSI, no installer outside the Store.** The package is published only
  through the Store; an offline copy of the MSIX is not offered. Devices
  need the Store's services (directly or through Intune).
- **No per-machine install in Program Files.** A Store package lives in
  `C:\Program Files\WindowsApps` and is registered per user; "System"
  context means Windows registers it for each user, not a classic
  machine-wide installation.
- **Starting at sign-in is the user's choice.** The package declares a
  startup task; Windows lets the user turn it on or off (Settings > Apps >
  Startup, or `ushellnt msg autostart on`). An administrator cannot force
  it through the package.
- **Portable mode does not apply.** A file called `portable` next to the
  program keeps settings beside it in the GitHub zip and developer builds;
  the Store package's
  folder is read-only and its data lives in the package's own folders, so
  the packaged app leaves the file out (and says so in its log).
- **The shell does not set Windows policies.** Kiosk mode reports what it
  cannot enforce (Task Manager, the desktop, the account type) but writes
  no Windows policy itself (see section 4).

## 2. The administrative template

`packaging/policy/uShellNT.admx` and its `en-US` / `pl-PL` ADML files
describe every value µShellNT reads from `Software\Policies\uShellNT`.
Each policy can be set for the computer (`HKEY_LOCAL_MACHINE`, Computer
Configuration) or for users (`HKEY_CURRENT_USER`, User Configuration); a
value the computer sets wins over the same value set for a user, the
locked settings key by key, and both plugin lists that turn plugins off
apply. Installing the template: `packaging/policy/README.md`. The Store
package and the GitHub zip read the same values the same way.

| Policy (ADMX name)                                   | Value                  | Type          | Not set            | What it does |
|------------------------------------------------------|------------------------|---------------|--------------------|--------------|
| Lock the layout (`LockLayout`)                       | `LockLayout`           | DWORD 1/0     | users decide       | 1: no edit mode, the layout cannot be unlocked. |
| Default layout for new users (`DefaultLayout`)       | `DefaultLayout`        | REG_SZ path   | machine layout.json | A layout file for users who have none yet. Next start. |
| Layout for everyone, read only (`ForceLayout`)       | `ForceLayout`          | REG_SZ path   | none               | Every user's layout; locked, nothing saved. A copy is kept for when the file cannot be read. Next start. |
| Locked settings (JSON) (`Settings`)                  | `Settings`             | REG_SZ JSON   | none               | Layout values that win over each user's and cannot be changed. |
| Do not open the welcome by itself (`DisableWelcome`) | `DisableWelcome`       | DWORD 1/0     | opens once         | 1: no welcome at a user's first start (the bar's menu still opens it). |
| Restart for updates while locked (`UpdateWhenLocked`) | `UpdateWhenLocked`    | DWORD 1/0     | users decide (on)  | Store edition: 1 restarts into a downloaded update while the session is locked, 0 waits for the next start. |
| Turn off plugins (`DisablePlugins`)                  | `DisablePlugins`       | REG_MULTI_SZ  | none               | Plugin ids not loaded and not installable. |
| Allow only these plugins (`AllowPlugins`)            | `AllowPlugins`         | REG_MULTI_SZ  | any plugin         | The only plugins besides µShellNT's own (`ushellnt.*`) that load or install. |
| Do not let users add plugins (`DisablePluginInstall`) | `DisablePluginInstall` | DWORD 1/0    | users may add      | 1: no "Add" in the plugin list, `ushellnt install` refuses; removing still works. |

Useful locked settings: `theme`, `accent`, `colors`, `fonts`, `language`,
`replaceTaskbar` (the taskbar choice), `offerOtherScreens` (`false`: never
offer the bars on the other screens), `shellSounds` (`false`: the shell
plays no sounds), `shortcuts` (the system-wide keys),
`kiosk` (section 4). A value set there is shown in the welcome, the
Settings window and the panels as "Set by your organisation", with the
control disabled (with `LockLayout` or `ForceLayout`, every choice about
the bars and the look), and `ushellnt msg` commands that would change it
refuse with "set by the administrator's policy". `ushellnt msg taskbar give-back`
is never refused: it is the way back to Windows' taskbar.

**Changes apply without a restart.** The shell watches
`Software\Policies` in both hives and reads the policy again half a
second after it changes (after `gpupdate`, an Intune sync or a `.reg`
import): fixed values, the lock and the plugin lists take effect at once;
a default or forced layout file at the next start. `ushellnt msg policy
refresh` reads it again on the spot. Without Group Policy or Intune the
same values can be set with a `.reg` file: `tools/deploy/policy-example.reg`.

**Intune.** Devices > Configuration > Create > Windows 10 and later >
Templates > Imported Administrative templates: import `uShellNT.admx`
with `en-US/uShellNT.adml`, then create a profile from it. The same
policies can be set as custom OMA-URI settings after ADMX ingestion
(`./Device/Vendor/MSFT/Policy/ConfigOperations/ADMXInstall/uShellNT/Policy/uShellNT`
with the ADMX text, then
`./Device/Vendor/MSFT/Policy/Config/uShellNT~Policy~uShellNT/LockLayout`
and so on - the plugin policies under `uShellNT~Policy~uShellNT~uShellNT_Plugins`,
`./User/...` for a user's part - each `<enabled/>` or `<disabled/>`, with
`<data id="..." value="..."/>` for a text or list); the imported template
is simpler.

The policy key is read from the real registry: a Store package's registry
virtualisation applies to what the package writes, not to the
`Software\Policies` keys it reads. µShellNT collects no telemetry, so
there is no policy to turn it off; the only network use is what a plugin
the user turned on asks for (the AI usage card's keys stay in Windows'
credential store; turn that plugin off with `DisablePlugins` if needed).

## 3. A default layout for everyone

1. Set up the bars on one computer and export them:
   `ushellnt msg layout export C:\temp\office-layout.json`.
2. Put the file where every user can read it - for example
   `C:\ProgramData\uShellNT\office-layout.json`, copied by an Intune
   script or Configuration Manager, or a file on a share.
3. Set **Default layout for new users** to that full path (environment
   variables such as `%ProgramData%` are not expanded).

Without the policy, `%ProgramData%\uShellNT\layout.json` is used when it
exists. Users who already have a layout keep it; a user's first change to
the default layout makes it their own. To keep everyone on the same
layout, also enable **Lock the layout**.

## 4. Kiosk mode by policy

Kiosk mode (only the listed apps, an allowed app that closes is started
again, a reset at a set hour or after idle time) can be set for the whole
machine in **Locked settings (JSON)**:

```json
{"kiosk": {"apps": ["Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"],
           "code": "<hash>", "resetAt": "03:00", "resetAfterIdle": 600}}
```

`apps` are the apps' AppUserModelIDs, the ids Windows groups windows by
(`Get-StartApps` in PowerShell lists them; a desktop program without one is
named by its executable's path in lowercase). `code` is a salted, slow
hash of the code that leaves kiosk mode on the device (Ctrl+Alt+Shift+K):
`pbkdf2-sha256$<iterations>$<salt>$<key>` - PBKDF2-HMAC-SHA256 over the
code's UTF-8, a random 16-byte salt and a 32-byte key, both in base64, and
200000 iterations. A short code cannot be read back from a copy of the
policy in reasonable time. This makes one in Windows PowerShell 5.1 (the
`Rfc2898DeriveBytes` constructor with a hash algorithm needs .NET Framework
4.7.2, which Windows 10 1809 and later have) and in PowerShell 7:

```powershell
$code = '1234'   # your code, four characters or more
$salt = New-Object byte[] 16
[Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($salt)
$kdf = New-Object Security.Cryptography.Rfc2898DeriveBytes -ArgumentList $code, $salt, 200000, ([Security.Cryptography.HashAlgorithmName]::SHA256)
'pbkdf2-sha256$200000$' + [Convert]::ToBase64String($salt) + '$' + [Convert]::ToBase64String($kdf.GetBytes(32))
```

Each run gives a different string (a new salt) for the same code; any of
them works. The older form - the bare SHA-256 hex of `ushellnt-kiosk:`
followed by the code - is still accepted, but `ushellnt msg kiosk limits`
asks for a new hash: it is found from a copy in moments. Five wrong codes in
a row make the prompt wait 30 s, then twice as long each time.

Set by policy, kiosk mode cannot be left with the code from a script
(`ushellnt msg kiosk off` refuses); removing the policy ends it at the
next start.

The bars lead nowhere else while kiosk mode is on: links, folders and pages
of Settings do not open, the notification area, the dock's Downloads and
Recycle Bin and the Control Center's button are not shown, the network's
card stays closed, and only the listed apps start.

The shell is not a security boundary by itself. Lock the rest down with
Windows' own policies for the kiosk users (User Configuration in Group
Policy, or the matching Intune settings): "Remove Task Manager"
(`DisableTaskMgr`), "Remove Run menu from Start Menu" (`NoRun`),
"Prohibit access to Control Panel and PC settings" (`NoControlPanel`),
"Hide and disable all items on the desktop" (`NoDesktop`) and "Remove File
Explorer's default context menu" (`NoViewContextMenu`) - the desktop behind
the apps is Windows' own, its icons open whatever they point to - and give
kiosk users standard accounts. `ushellnt msg kiosk limits` says what kiosk
mode cannot enforce on the device, the Task Manager and desktop policies
and the account type among it. An example: `tools/deploy/kiosk-example.reg`.

## 5. Checking a device

- `ushellnt msg policy`: what the administrator set, as the shell goes by it
  now (`ushellnt msg policy refresh`: read it again first; `ushellnt msg
  policy json`: the merged values).
- `ushellnt msg kiosk limits`: what kiosk mode can and cannot enforce here.
- `ushellnt msg bug`: a problem report folder with the log, which includes
  the line "administrator's policy from ...".
