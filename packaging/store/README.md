# The Microsoft Store submission

What goes to Partner Center, and what only the maintainer can do. The
package is made by `tools\package-windows.cmd <arch> store`, then
`tools\msix-windows.cmd -Arch <arch>` for x64 and arm64, then
`tools\msix-bundle.cmd` (docs/releasing.md has the steps). Policies:
docs/store-compliance.md.

## Files here

- `listing-en.md`, `listing-pl.md`, `listing-de.md`, `listing-da.md`,
  `listing-ru.md`: the Store listing texts. English is the reference; the
  others follow it and take their UI names from the app's translations
  (i18n/).
- `certification-notes.md`: the "Notes for certification" field and the
  restricted-capability justification (`runFullTrust`, and every other
  capability the manifest declares; `tools/check-msix-manifest.py` fails
  when one is missing there).
- The privacy policy is docs/privacy.md (one page for both editions).

Scripts for the submission, run in the Windows VM:

- `tools\run-wack.cmd`: the Windows App Certification Kit on the package,
  with a short summary (see "Certification kit" below).
- `tools\store-screenshots.ps1`: the listing screenshots, one folder per
  language (see "Screenshots" below).

`tools/check-sources.py` checks the listings against Partner Center's
limits (short description 1000 characters, description 10000, at most 20
features of 200 characters, at most 7 search terms of 30 characters and 21
words, "what's new" 1500), the reserved product name, and other companies'
product names in the listings and the privacy policy.

## The maintainer's checklist

Only the maintainer can do these; the scripts take the values as
parameters and never store them in the repository.

1. **Reserve the name** in Partner Center: `µShellNT`. The manifest's
   DisplayName must be exactly the reserved name; `tools\msix-windows.cmd`
   uses `µShellNT` unless `-DisplayName` says otherwise.
2. **Take the identity** from Product management - Product identity:
   - `Package/Identity/Name` → `-Name`
   - `Package/Identity/Publisher` (`CN=...`) → `-Publisher`
   - `Package/Properties/PublisherDisplayName` → `-PublisherDisplay`

   Then, for each architecture:

   ```
   tools\msix-windows.cmd -Arch x64 -Name <Name> -Publisher "<CN=...>" -PublisherDisplay "<display name>"
   tools\msix-windows.cmd -Arch arm64 -Name <Name> -Publisher "<CN=...>" -PublisherDisplay "<display name>"
   tools\msix-bundle.cmd
   ```

   Give every package `-Version <a.b.c.0>` with `a` at least 1: the Store
   takes no version whose first part is 0, and keeps the last part for
   itself (0.1.0 in CMakeLists.txt would make 0.1.0.0).

   `msix-bundle` refuses packages of different identities, and warns when
   they still carry the local test identity (`CN=uShellNT Test`).
3. **Justify `runFullTrust`** (and `userNotificationListener`, unless the
   packages were made with `-NoNotifications`) on the Submission options
   page, from `certification-notes.md`. The device capabilities `radios`
   and `location` (the network widget) are not restricted and have no such
   field; the notes for certification explain them.
4. **Ask the questions** in docs/store-compliance.md ("Questions for
   Microsoft") before the first submission; their answers can move a
   feature between the editions (core/common/edition.h).
5. **Publish the privacy policy** (docs/privacy.md) at a public address and
   give that address in Partner Center. It is required: the app can contact
   the network (weather, calendars, AI usage, Get apps).
5a. **Support contact**: the issues page, <https://github.com/Voyd0Molnar/ushellnt/issues>
   (docs/support.md and the listings name it).
6. **Listings for every language the package declares.** The manifest
   declares en-us, pl-pl, de-de, da-dk and ru-ru, so Partner Center asks for
   a listing in each. All five texts are here; the German, Danish and
   Russian ones are drafts, best read by a native speaker before the first
   submission. When listing-en.md changes, change the other four too.
7. **Screenshots** for each listing (at least one, 1366×768 or larger),
   and the app icon at 300×300 for the listing, from the logo.
8. **The icon** is the logo, assets/brand/ushellnt-logo.svg:
   `tools\msix-windows.cmd` makes every package picture from it
   (`-Icon <square.svg>` takes another one).
9. **Price and trial**: Pricing and availability. The shell reads the
   licence (core/host/storelicence.h), but limits nothing until a price model
   is decided.
10. **Age ratings** questionnaire (IARC): the answers are under "Age
    rating" below.
11. **Upload** the `.msixupload` from `tools\msix-bundle.cmd`, with the
    certification notes in their field.
12. **Product declarations** (Properties): the answers are under "Product
    declarations" below.
13. **Run the certification kit** on the signed test package first
    (`tools\run-wack.cmd`); its expected warnings are listed below.

## Already decided in the package

- Windows 10 1809 or later for x64; Windows 11 for ARM64 (Qt 6.8 supports
  Windows on ARM on Windows 11 only).
- Start at sign-in is off until the user turns it on (`StartupTask
  Enabled="false"`, then `RequestEnableAsync` from the welcome).
- No `allowElevation`, no `unvirtualizedResources`, no
  `broadFileSystemAccess`, no `packageManagement`.
- The VC runtime comes from the Store's `Microsoft.VCLibs.140.00.UWPDesktop`
  framework, not from the package.
- The GitHub edition is never packed into the MSIX: `msix-windows` refuses a
  stage whose `bin\edition` is not `store`.

## Certification kit

`tools\run-wack.cmd` (administrator's prompt in the VM, the package signed
with the trusted test certificate, VCLibs installed) runs what Partner
Center runs first. What to expect:

- **Binary analysis**: every program and library of ours is linked with
  `/DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /guard:cf`, and on x64 with
  `/CETCOMPAT` (CMakeLists.txt). Qt's own libraries come as Qt ships them;
  a warning naming only Qt6*.dll or Qt's plugins is Qt's build, not ours.
  `/Qspectre` is not used: it needs Visual Studio's optional
  Spectre-mitigated libraries.
- **Debug configuration**: the package is a Release build
  (`tools\package-windows.cmd`), deployed with `windeployqt --release`;
  no `*d.dll` and no debug runtime may be in it.
- **Blocked executables** (optional, for Windows in S mode): remote
  connections start `powershell.exe` for commands the user picks, and Get
  apps starts `winget.exe`. Expect this test to warn:
  in S mode Windows does not let those two features start them. The rest
  of the shell does not need them.
- **Application count**: one `<Application>` in the manifest, or the Store
  does not certify the package; `tools/check-msix-manifest.py` keeps it so.
- **Supported APIs**: run for app-container apps only; a full-trust desktop
  package skips it.
- **Package sanity and resources**: the manifest's pictures at every scale
  and target size come from the logo through `tools\msix-windows.cmd`
  (Assets\), so the "default images" check has nothing to object to.
- **Restricted capabilities**: `runFullTrust` and
  `userNotificationListener` are reported for review, not as failures;
  their justification is in `certification-notes.md`.

A required test that fails stops the submission: fix it before uploading.

## Screenshots

The Store needs at least one screenshot per listing language, 1366×768 or
larger, and shows up to 10. `tools\store-screenshots.ps1` makes them in the
VM at 1920×1080 (set the VM's screen first), into
`%LOCALAPPDATA%\ushellnt-build\store-shots\<language>\`. Suggested order:

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\store-screenshots.ps1 ^
    -Presets default,dock,taskbar,islands,gloss,nord-night
```

which gives, per language, ten shots:

1. the menu bar and dock (the default look);
2. the Control Center open over it;
3. the search (the lens on the bar), with a few letters typed;
4. the settings (not Get apps: its lists name other companies' products);
5. edit mode;
6. the dock alone;
7. taskbar mode;
8. islands;
9. the glossy theme;
10. a dark colour scheme (nord-night).

Before the run: a calm wallpaper, two or three app windows open, no
personal names, e-mail addresses or files in sight. Check every picture
before uploading: it is the screen as it was. Add the 300×300 app icon
for the listing from the logo (step 7 above).

## Age rating

The IARC questionnaire in Partner Center (category: app, not a game).
Expected result: suitable for everyone (3+ / Everyone).

| Question | Answer | Why |
|---|---|---|
| Violence, fear, sexual content, nudity, crude humour | No | A desktop shell |
| Bad language | No | |
| Drugs, alcohol, tobacco | No | |
| Gambling, simulated gambling | No | |
| Users interact or exchange content with each other | No | No chat, no sharing between users |
| Shares the user's location with other users | No | The weather widget sends only the place the user typed, to the weather service |
| Unrestricted internet access (a browser) | No | Links open in the user's own browser |
| Digital purchases | Only if a trial is set up | Buying the full app from a trial uses the Store's own purchase window; there are no add-ons |

## Product declarations

On the Properties page:

| Declaration | Answer | Why |
|---|---|---|
| Contains ads | No | None, anywhere |
| Allows purchases outside the Store's commerce system | No | The only purchase is the app itself, through the Store |
| In-app products (add-ons) | None | `core/host/storelicence.cpp` buys only the app's own Store ID, from a trial |
| Tested to meet accessibility guidelines | After the check | See "Accessibility" in each listing |
| Depends on non-Microsoft drivers or NT services | No | |
| Can be installed on alternate drives | Yes (default) | Nothing in the package needs the system drive |
| Data in automatic backups | No | The shell's data is in the package's local cache |

