# tools/

- `deploy/` — example administrator's policies for uShellNT: a `.reg` file
  for HKLM\Software\Policies\uShellNT and the Linux `policy.json`
  (see core/host/policy.h)

- `build-windows.cmd` — builds and tests uShellNT with MSVC and Qt; at most
  two tests that start a whole host run at once (`ctest-resources.json`,
  cmake/UShellNTTests.cmake), the results go to `<build>\ctest.xml`, and
  `test-summary.py` ends the run with one screen of causes
- `test-summary.py` — a ctest run in a few lines: writes
  `<build>/failures.txt` (each failed test, its first failure line, the
  Actual/Expected under it, where it failed relative to the sources) and
  prints it with the slowest tests:
  `python tools/test-summary.py <build> [<sources>] [--slowest N]`
- `package-windows.cmd` — a Release build staged for the package: the
  programs, the plugins and themes, and one copy of Qt deployed by
  windeployqt for all of them; the PDBs apart (packaging/windows/ has its
  qt.conf). `store` (the default) or `github` picks the edition
  (docs/store-compliance.md); `github` also zips the stage for GitHub
  Releases, with the VC runtime inside, unsigned:
  `tools\package-windows.cmd x64 github` →
  `%LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip`
  and its `.sha256`. `msix-windows.cmd` refuses a GitHub edition's stage.
  docs/releasing.md has both editions' releases step by step.
- `package-github.cmd` — the GitHub Releases zip in one step
  (`package-windows.cmd <arch> github`): the stage with the VC runtime and
  README-first.txt (packaging/github/), checked by `check-staged.cmd`
  before it is zipped, then the zip and its SHA-256. Never signed.
- `package-manifests.py` — the GitHub edition's winget and Scoop manifests
  for one release, from the templates in `packaging/winget` and
  `packaging/scoop`: checks each zip holds the folder they point into,
  fills in the version, addresses and SHA-256, and checks what it wrote
  (no network, nothing published). `--check` reads the templates alone,
  `--self-test` runs its cases on made-up zips. docs/packages.md
- `check-staged.cmd` — checks a staged folder with no Qt on `PATH`: missing
  DLLs, missing QML modules, the edition's own rules (the Store stage
  without the VC runtime, the GitHub stage with it and with
  README-first.txt; the licence files in both), and a start of
  `ushellnt --list-plugins`;
  first `check-sources.py` on the sources, when Python is installed
- `check-sources.py` — a static read of the C++ sources (no build, a few
  seconds) for what moc and MSVC trip over: raw string literals in files moc
  reads (Qt 6.8's moc misreads them: a `"slots"` inside one, or a class left
  without its meta-object - LNK2001 on `metaObject`), a raw string ended
  early by an inner `)"`, a Q_OBJECT class in a `.cpp` without its
  `#include "<name>.moc"` or inside a function, one test class name in two
  tests, non-ASCII outside strings and comments; a plain string literal
  that ended early (a newline inside it, or JSON, a backslash or a name
  that is not a macro right after it - MSVC run 7's fonts key); a test
  calling a member its class declares only under private or protected (run
  7's `Osd::show`: reach a slot with `QMetaObject::invokeMethod`), as a
  warning since the receiver's class is a best guess. Run with no arguments
  it also reads every CMakeLists for the build wiring: a `.cpp` nothing lists
  or includes, a Q_OBJECT header AUTOMOC never sees, an `#include "x.h"`
  that is nowhere (a warning when only another target's folder has it), a
  `rep_<name>_*.h` with no `sdk/interfaces/<name>.rep`, a `tests/tst_*.cpp`
  with no `qt_add_executable` or no `add_test`, and a QML type used by name
  but missing from its module's `QML_FILES`. Errors fail it (exit
  1); warnings and notes only report. A few seconds; run it before pushing a
  branch to the VM: `python3 -I tools/check-sources.py` (or name files and
  folders). `--self-test` runs it on the real breakages of runs 6 and 7, on
  small broken repositories for the build wiring, and on code that must stay
  quiet
- `syntax-check.py` — compiles C++ sources for syntax only
  (`g++ -fsyntax-only -w`, or `clang++`), several at once, with this
  machine's Qt 6 headers, the QtRO headers `repc` makes from
  `sdk/interfaces/*.rep` and empty stubs for the `.moc` includes. Prints
  only the errors and `N files: E errors, S skipped`; exit 1 on an error.
  Run it before handing code to the VM:
  `python3 -I tools/syntax-check.py --changed-since main` (or name files;
  no arguments checks every source under core/, plugins/, tests/ and
  tools/, which is slow on a laptop). `--jobs N` sets the parallelism.
  Windows-only code is not compiled: `#ifdef Q_OS_WIN` branches, sources
  CMake adds only inside `if(WIN32)` and files that include a Windows
  header are skipped (docs/testing.md, "Compile before the VM").
  `--self-test` checks two broken files from runs 20 and 22 and a good one
- `msix-windows.cmd` — packs the staged folder into an MSIX for the Store:
  the pictures from one square SVG or PNG (`msix-assets/`, built by
  `package-windows.cmd`), the manifest from
  `packaging/windows/AppxManifest.xml.in`, MakePri and MakeAppx from the
  Windows SDK; signed only with a local test certificate when given one
  (the Store signs the real package). What the Store allows a shell to do:
  [docs/research/2026-12-store-policy.md](../docs/research/2026-12-store-policy.md)

- `msix-bundle.cmd` — the x64 and arm64 MSIX of one version bundled into
  one `.msixbundle`, and the `.msixupload` Partner Center takes (the bundle
  and each architecture's PDBs as an `.appxsym`)
- `pe.ps1` — which processor a program is built for and which Windows runs
  on, for the scripts above (an arm64 stage is never packed as x64)

- `measure-windows.ps1` — memory and CPU at rest of uShellNT (started
  fresh from a stage or build, optionally with `-Preset`, or `-Attach` to
  the running one) or of another running shell, sampled after its services
  answer and a settle time; JSON per run, a CSV of the samples and one
  markdown table (method: [docs/lightness.md](../docs/lightness.md)); also
  the private working set, handles, threads, GDI and USER objects, each
  process on its own and, with `-Gpu` / `-Wakeups`, GPU memory and context
  switches; `-DryRun` checks it on made-up processes (the manual test
  `measure-dry-run`)
- `compare-measurements.py` — the runs of several folders as one markdown
  table (median of runs, their range), refusing different machines or
  builds unless `--force`; `--budget` checks each run against
  [perf/budget.json](../perf/budget.json)

- `templates/` — what `ushellnt new <kind> <id>` makes a plugin from
  (widget, panel, card, theme, provider), embedded in the program; CC0-1.0,
  see [LICENSING.md](../LICENSING.md) and [templates/README.md](templates/README.md).
  `ushellnt check <folder>` checks a plugin as the shell reads it; the API
  a plugin may use: [docs/plugin-api.md](../docs/plugin-api.md)
- `check-manifests.py` — every official plugin's `plugin.json`, and every
  template's once filled in, against [the schema](../sdk/schema/plugin.schema.json)
  and the frozen interfaces (needs the `jsonschema` Python package); the
  built-in presets too, with a text in each of the five languages

The widget sandbox, `ushellnt-sandbox` (one widget in a window, reloaded on
save, with mock services on Linux), is built with the shell:
[docs/writing-widgets.md](../docs/writing-widgets.md).

## x64 and ARM64

The Store package carries both: Windows installs the one for the machine.
Both are built on an x64 Windows; ARM64 is cross-built.

    tools\package-windows.cmd               (x64:   %LOCALAPPDATA%\ushellnt-package)
    tools\package-windows.cmd arm64         (arm64: %LOCALAPPDATA%\ushellnt-package\arm64)
    tools\check-staged.cmd %LOCALAPPDATA%\ushellnt-package\arm64\stage
    tools\msix-windows.cmd -Arch x64
    tools\msix-windows.cmd -Arch arm64
    tools\msix-bundle.cmd                   (%LOCALAPPDATA%\ushellnt-package\bundle)

The x64 package comes first: it builds `ushellnt-msix-assets`, which makes
the pictures for both (an arm64 program does not run on x64 Windows).

What the build machine needs for arm64, beside what x64 needs:

- **Visual Studio's ARM64 compiler**: in the Visual Studio Installer, the
  C++ workload's "MSVC v143 - VS 2022 C++ ARM64/ARM64EC build tools
  (Latest)" (component `Microsoft.VisualStudio.Component.VC.Tools.ARM64`).
- **Qt for ARM64, next to the x64 one of the same version**: in the Qt
  Maintenance Tool, Qt 6.8.3 → "MSVC 2022 ARM64" (it is cross-compiled and
  needs "MSVC 2022 64-bit" installed too), with the same additional modules
  (Qt Remote Objects, Qt Shader Tools). It lands in
  `C:\Qt\6.8.3\msvc2022_arm64`. With aqtinstall the arch is
  `win64_msvc2022_arm64_cross_compiled` (`aqt list-qt windows desktop
  --arch 6.8.3` shows the exact name). The x64 Qt's tools (moc, qmlcachegen,
  windeployqt) do the arm64 build's work: `USHELLNT_QT_HOST` names that Qt
  if it is not `msvc2022_64` beside the arm64 one.
- Nothing more for packing: MakeAppx and MakePri from the Windows SDK pack
  every architecture.

What an x64 Windows (the build VM) cannot check: running the arm64
programs. `check-staged.cmd` reads an arm64 stage there (every DLL present,
every file built for arm64, the QML modules deployed) but does not start
it; the tests and a real start need Windows 11 on an ARM64 machine (or an
ARM64 virtual machine on one), where the x64 package can be checked too,
under emulation.

## Packaging in the VM

In a `cmd` window in the Windows VM, from the source folder (a share is
copied to a local folder first). Each step stops with a message naming what
is missing.

1. Stage the Store edition (Release build, `cmake --install`, windeployqt;
   needs Qt's Linguist tools - a package is never built in English only):

       tools\package-windows.cmd x64 store

2. Check the stage with no Qt on `PATH` (missing DLLs or QML modules, a
   start of `ushellnt --list-plugins`):

       tools\check-staged.cmd %LOCALAPPDATA%\ushellnt-package\stage

3. Pack it, signed with a local test certificate (made once for
   `CN=uShellNT Test` in `Cert:\CurrentUser\My`; needs the Windows SDK's
   makeappx and makepri - the Visual Studio Installer's "Windows 11 SDK"
   component):

       tools\msix-windows.cmd -TestSign

   It ends with the two commands that install the package: trusting the
   `.cer` in an elevated PowerShell (`Import-Certificate ...
   Cert:\LocalMachine\TrustedPeople` - the user's step, once), then
   `Add-AppxPackage` with the VC runtime framework as `-DependencyPath`.
   Remove it again with `Get-AppxPackage uShellNT.Test | Remove-AppxPackage`.

4. The GitHub Releases zip (the GitHub edition, the VC runtime beside the
   programs, README-first.txt, checked before it is zipped, unsigned):

       tools\package-github.cmd x64

   leaves `%LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip`
   and `...zip.sha256`, with one folder `uShellNT-<version>-x64\` in the
   zip; unpack it anywhere and start `bin\ushellnt-guard.exe` (SmartScreen
   asks at the first start). `msix-windows.cmd` refuses this stage.
   docs/releasing.md has the whole release of both editions.

The version comes from `project(ushellnt VERSION x.y.z)` in CMakeLists.txt
for both (the MSIX adds `.0`).
