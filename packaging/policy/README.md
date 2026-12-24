# Administrative templates

`uShellNT.admx` with `en-US/uShellNT.adml` and `pl-PL/uShellNT.adml`
describe the values µShellNT reads from `Software\Policies\uShellNT`
under `HKEY_LOCAL_MACHINE` and `HKEY_CURRENT_USER`
(`core/host/policy.{h,cpp}`); a value set for the computer wins:

| Policy (in the editor)                 | Value                  | Type           |
|----------------------------------------|------------------------|----------------|
| Lock the layout                        | `LockLayout`           | REG_DWORD 1/0  |
| Default layout for new users           | `DefaultLayout`        | REG_SZ (path)  |
| Layout for everyone (read only)        | `ForceLayout`          | REG_SZ (path)  |
| Locked settings (JSON)                 | `Settings`             | REG_SZ (JSON)  |
| Do not open the welcome by itself      | `DisableWelcome`       | REG_DWORD 1/0  |
| Restart for updates while locked       | `UpdateWhenLocked`     | REG_DWORD 1/0  |
| Plugins > Turn off plugins             | `DisablePlugins`       | REG_MULTI_SZ   |
| Plugins > Allow only these plugins     | `AllowPlugins`         | REG_MULTI_SZ   |
| Plugins > Do not let users add plugins | `DisablePluginInstall` | REG_DWORD 1/0  |

They show under Computer Configuration and User Configuration >
Administrative Templates > µShellNT. The shell reads them again a moment
after they change (gpupdate, an Intune sync); the two layout files apply
at the next start. Kiosk mode is set through "Locked settings" (`"kiosk"`),
and the Windows policies that go with it (Task Manager, the Run box,
Control Panel) come from Windows' own templates - see `docs/deployment.md`,
which also says what each policy does.

## Installing them

- One computer: copy `uShellNT.admx` to `C:\Windows\PolicyDefinitions` and
  the language folders to `C:\Windows\PolicyDefinitions\en-US` and
  `...\pl-PL`, then open `gpedit.msc`.
- A domain: copy the same files to the central store,
  `\\<domain>\SYSVOL\<domain>\Policies\PolicyDefinitions`, and edit a GPO
  with the Group Policy Management Console.
- Intune: Devices > Configuration > Create > Windows 10 and later >
  Templates > Imported Administrative templates: import `uShellNT.admx` and
  `en-US/uShellNT.adml`, then create a profile from it. The template
  depends on no other ADMX file.

`tools/check-sources.py` (and `tests/tst_deployment.cpp`,
`admxMatchesPolicy`) check that the template names exactly the values
`policy.cpp` reads and that both ADML files carry every string and box. A
new policy value goes into `policy.cpp`, the ADMX, both ADML files and
`docs/deployment.md` together, with the template's `revision` raised.
