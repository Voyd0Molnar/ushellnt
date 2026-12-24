# Releasing

µShellNT ships in two editions from one code base (`USHELLNT_EDITION`,
docs/store-compliance.md):

- **store**: the MSIX for the Microsoft Store, the main edition. It follows
  the Store's policies strictly; the Store signs and updates it.
- **github**: a zip on the project's GitHub Releases. It also carries what
  the Store would refuse. It is **not signed** - there is no signing
  outside the Store.

Both are built in the Windows build machine (the VM) from a `cmd` window in
the source folder, with what `tools\build-windows.cmd` needs plus Qt's
Linguist tools (a package is never built in English only). The version is
`project(ushellnt VERSION x.y.z)` in CMakeLists.txt for both; raise it there
first, once, for both editions.

## Before either

1. Everything is merged and the full test run in the VM is green
   (`tools\build-windows.cmd`; its last screen lists any failure).
2. `python tools\check-translations.py` passes (Polish, German, Danish and
   Russian are complete: every string translated and finished).
3. `python tools\check-sources.py` and `python tools\check-manifests.py`
   report no errors.

## The Store edition

1. Stage it, for each architecture:

       tools\package-windows.cmd x64 store
       tools\package-windows.cmd arm64 store

2. Check each stage with no Qt on `PATH` (missing DLLs or QML modules, no
   VC runtime inside - the package takes the VCLibs framework - and a start
   of `ushellnt --list-plugins`):

       tools\check-staged.cmd %LOCALAPPDATA%\ushellnt-package\stage
       tools\check-staged.cmd %LOCALAPPDATA%\ushellnt-package\arm64\stage

3. Pack each architecture. For a local install first, test-signed with
   the local test certificate (tools/README.md, "Packaging in the VM"):

       tools\msix-windows.cmd -Arch x64 -TestSign

   For the Store, unsigned (Partner Center signs what it accepts) and with
   the identity Partner Center gives the reserved name (Product identity
   page; packaging/store/README.md) - without it the packages carry the
   local test identity, which the Store refuses:

       tools\msix-windows.cmd -Arch x64 -Name <Name> -Publisher "<CN=...>" -PublisherDisplay "<publisher>"
       tools\msix-windows.cmd -Arch arm64 -Name <Name> -Publisher "<CN=...>" -PublisherDisplay "<publisher>"

4. Bundle both for the Store; this also writes the `.msixupload` with the
   symbols for the Store's crash reports:

       tools\msix-bundle.cmd

   It refuses packages of different identities and warns about the test
   identity.

5. Upload the `.msixupload` in Partner Center, with the listing
   (`packaging/store/listing-*.md`) and the certification notes
   (`packaging/store/certification-notes.md`) brought up to date for what
   changed.

## The GitHub edition

1. Build, stage, check and zip it, for each architecture:

       tools\package-github.cmd x64
       tools\package-github.cmd arm64

   This is `tools\package-windows.cmd <arch> github`: a Release build of
   its own in `%LOCALAPPDATA%\ushellnt-package-github` (`\arm64`), staged
   like the MSIX (Qt deployed once by windeployqt, our five languages
   only), plus:

   - the **VC runtime beside the programs** (app-local, from the Visual
     Studio toolset that built them - Microsoft's terms allow this for
     an app's own folder), since a zip has no Store framework to take it
     from: the zip runs on a clean Windows with nothing to install first;
   - **README-first.txt** at the top of the zip's folder
     (`packaging/github/README-first.txt`): how to start it, the
     SmartScreen warning and the checksum, where the settings live, and
     Uninstall.cmd before deleting the folder;
   - **Restore-taskbar.cmd** and **Uninstall.cmd** beside it
     (`packaging/github/`): the taskbar back and the way off the PC, both
     working with Windows' own tools when the program itself cannot run;
   - **bin\THIRD-PARTY-NOTICES.txt**, written by
     `tools\third-party-notices.ps1` from the files the stage holds (Qt,
     the VC runtime, the fonts). A library it does not know is
     printed as a WARNING and listed as "Not yet named": name it in the
     script before the release (`USHELLNT_NOTICES_STRICT=1` makes it fail).

   The stage is checked by `tools\check-staged.cmd` before anything is
   zipped (the VC runtime, README-first.txt, both scripts and the notices
   must be there); a stage that fails leaves no zip. The zip is written by
   `tools\zip-deterministic.ps1`: sorted entries, one fixed date
   (`SOURCE_DATE_EPOCH`, else the last commit), so the same stage gives the
   same zip and the same SHA-256. It ends with:

       %LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip
       %LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip.sha256

   The zip holds one folder, `uShellNT-<version>-x64\`, with `bin\` and
   README-first.txt in it.

2. Try the zip on a clean account or machine: unpack it, run
   `bin\ushellnt-guard.exe`, turn on start at sign-in, move the folder and
   start it again (the Run value follows), then run Uninstall.cmd: the
   taskbar is back, the Run value gone, nothing left that you turned on.

3. Make the GitHub Release by hand, tagged `v<version>`, with both zips and
   both `.sha256` files attached, and as its notes
   `packaging/github/RELEASE-NOTES-1.0.md` (for later versions: a copy with
   what changed) - what it is, how the editions differ, that the zip is
   unsigned, and how to check the checksum:

       Get-FileHash .\uShellNT-<version>-github-x64.zip -Algorithm SHA256

4. The winget and Scoop manifests for this release: docs/packages.md
   (`tools/package-manifests.py`, then a pull request to winget-pkgs and a
   commit to the bucket, both by the maintainer).

### Why the zip is unsigned, and what users see

Signing is left to the Store: the Store edition is signed by Microsoft when
it is published, and the project buys no code-signing certificate for the
zip. Windows' SmartScreen therefore warns at the zip's first start
("Windows protected your PC"; More info, Run anyway), and keeps warning
for each new release until it has seen it often enough. The `.sha256` file
published with each zip, and the same hash in the release notes, are how a
user checks that the zip is the one that was published. No tool here signs
anything for the GitHub edition, and none should be added.

### Where the GitHub edition keeps its data

It runs unpackaged, so its settings and state are in
`%LOCALAPPDATA%\uShellNT` like any unpackaged program's. An empty file named
`portable` in its `bin` folder keeps everything in `bin\data` instead. It
writes to the registry only for the features that say so in
docs/system-changes.md (starting at sign-in, the fonts installed for the
account), each turned on by the user
and undone by `ushellnt msg cleanup now`.
