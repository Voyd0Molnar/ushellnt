<!-- SPDX-License-Identifier: MPL-2.0 -->
# winget and Scoop

Both editions can be installed from a package manager. Nothing here is
published by a tool: the winget-pkgs pull request and the bucket commit are
the maintainer's, by hand, after the release (docs/releasing.md).

| Edition | winget | Scoop |
|---|---|---|
| Store (signed by the Store, updated by it) | `winget install --source msstore <ProductId>` | no |
| GitHub (the zip: unsigned, no updater) | `winget install <Publisher>.uShellNT` | `scoop install <bucket>/ushellnt` |

## What still has to be filled in

These are placeholders until the maintainer decides them; no tool here
makes them up:

- **`<ProductId>`** - the Store's 12-character id (9N…), known once the
  name is reserved in Partner Center (packaging/store/README.md).
- **`<Publisher>`** and the package identifier `<Publisher>.uShellNT` - the
  name the maintainer publishes under on winget-pkgs (`--publisher`,
  `--package-id`).
- **`<owner>/<name>`** - the GitHub repository the releases are on
  (`--repo`; also Scoop's `checkver` and `autoupdate`).
- **The bucket** - a repository of the maintainer's own for Scoop (Scoop's
  Extras bucket takes popular apps only, so start with an own bucket).

Until they are given, `tools/package-manifests.py` writes `PLACEHOLDER`
values and refuses (exit 3) unless `--allow-placeholders`: such files are
for looking at, never for a pull request.

## The Store edition through winget

Nothing to make: winget's `msstore` source lists every free or paid app in
the Store by its product id, once the Store has published it.

    winget install --source msstore <ProductId>

Updates come from the Store, as for any Store app. The Store page's own
"Get" button and this command install the same package.

## The GitHub edition through winget

The zip is installed as a *portable* app: winget downloads it, checks its
SHA-256 against the manifest, unpacks it under
`%LOCALAPPDATA%\Microsoft\WinGet\Packages\<Publisher>.uShellNT_<source>\`
and puts its `bin\` folder on the user's PATH (`ArchiveBinariesDependOnPath:
true`: the programs need the Qt and Visual C++ DLLs beside them, which a
link elsewhere would not find). Then:

    ushellnt-guard            starts the shell (and brings it back if it crashes)
    ushellnt msg ...          talks to the running shell

winget makes no Start menu entry for a portable app: the shell's own
"start at sign-in" (welcome window, or `ushellnt msg autostart on`) is the
way to start it each day.

### The manifests

Templates, filled per release:

- `packaging/winget/version.yaml.in`
- `packaging/winget/installer.yaml.in` - `InstallerType: zip`,
  `NestedInstallerType: portable`, the two programs in
  `NestedInstallerFiles` (`ushellnt.com` as `ushellnt`, `ushellnt-guard.exe`
  as `ushellnt-guard`), `MinimumOSVersion` 10.0.19045.0 (Windows 10 22H2,
  the release notes' oldest tested Windows). The ARM64 entry is there,
  commented out, until an ARM64 zip exists and has been tested on Windows
  on ARM (Windows 11 only, as Qt 6.8).
- `packaging/winget/locale.en-US.yaml.in` - the words from
  packaging/store/listing-en.md, licence MPL-2.0.

Manifest schema 1.10.0; when winget-pkgs moves on, raise
`MANIFEST_VERSION` in the tool and `ManifestVersion` in the templates
together.

### Making a release's manifests

After the GitHub Release exists, with its zip and `.sha256` attached:

    python3 -I tools/package-manifests.py --version <x.y.z> \
        --zip uShellNT-<x.y.z>-github-x64.zip \
        --repo <owner>/<name> --publisher "<Publisher>" \
        --package-id <Publisher>.uShellNT --out dist/packages

(add `--arm64-zip uShellNT-<x.y.z>-github-arm64.zip` once there is one). The
zip must be the published one, byte for byte: the hash in the manifests is
its hash. The tool refuses a zip that does not hold
`uShellNT-<x.y.z>-<arch>/bin/ushellnt.com` and `ushellnt-guard.exe` - the
paths the manifests point into - and checks the files it wrote.

Then, on Windows (the VM):

    winget validate --manifest dist\packages\winget\manifests\<l>\<Publisher>\uShellNT\<x.y.z>
    winget settings --enable LocalManifestFiles
    winget install --manifest dist\packages\winget\manifests\<l>\<Publisher>\uShellNT\<x.y.z>

on a clean account: `ushellnt-guard` starts it, `ushellnt msg version`
answers. (`LocalManifestFiles` is a winget setting for testing; turn it off
again with `--disable`.)

### The pull request

A fork of github.com/microsoft/winget-pkgs, the three files in
`manifests/<l>/<Publisher>/uShellNT/<x.y.z>/`, one pull request per
version, by the maintainer. Microsoft's pipeline then checks the manifests,
downloads the zip, scans it and installs it in a sandbox; a person may
look at it too.

**Unsigned, on purpose.** The zip has no signature (docs/store-compliance.md:
the Store edition is the signed one), and winget-pkgs accepts unsigned
portable apps. What stands in for a signature is the SHA-256: winget refuses
a download that does not match it. The pipeline's malware scan and
SmartScreen judge a new, unsigned program by reputation, so a first release
can be held for a manual look; the pull request then waits for a moderator.
After installing, Windows may still warn at the first start, as it does for
the zip downloaded by hand (packaging/github/README-first.txt): "More info",
"Run anyway".

## The GitHub edition through Scoop

`packaging/scoop/ushellnt.json` is a complete manifest with placeholder
values; the tool writes the release's copy to `dist/packages/scoop/`:

- `url`, `hash` (lower case, as Scoop writes it) and `extract_dir`
  (`uShellNT-<x.y.z>-x64`, the zip's one folder);
- `bin`: shims for `ushellnt` (`bin\ushellnt.com`) and `ushellnt-guard`;
- `shortcuts`: a Start menu entry "uShellNT" for `bin\ushellnt-guard.exe`;
- `checkver` and `autoupdate` against the GitHub releases: `scoop update`
  finds a new version by the release tag and takes its hash from the
  `.sha256` file published beside the zip;
- `pre_uninstall`: quits a running shell and gives Windows' taskbar back
  (Scoop refuses to remove an app whose programs still run);
- no `persist`: settings are in `%LOCALAPPDATA%\uShellNT`, outside Scoop's
  folders, so they survive updates as they are. The portable mode
  (`bin\portable`, settings in `bin\data`) is not for Scoop installs: an
  update replaces the folder.

Commit it to the bucket repository by hand; users then:

    scoop bucket add <bucket> https://github.com/<owner>/<bucket repository>
    scoop install <bucket>/ushellnt

Start at sign-in from a Scoop install points at
`~\scoop\apps\ushellnt\current\bin\ushellnt-guard.exe`, which Scoop keeps
pointing at the newest version, so it survives updates. Quit the shell
(`ushellnt msg quit`) before `scoop update ushellnt`: files in use cannot be
replaced.

## Uninstalling

The zip installed nothing, and neither do the package managers beyond
unpacking it; what has to be undone is what the shell itself set up while
it ran (docs/system-changes.md: start at sign-in, fonts installed for the
account, kiosk policies, the taskbar). So, in this order:

1. `ushellnt msg cleanup now` while the shell runs - undoes those changes
   (`ushellnt msg cleanup` alone lists them first);
2. `ushellnt msg quit` - Windows' taskbar comes back when it quits; if it
   did not, `ushellnt restore-taskbar`;
3. `winget uninstall <Publisher>.uShellNT` or `scoop uninstall ushellnt` -
   removes the program's folder (and, for winget, its PATH entry; for
   Scoop, the shims and the Start menu entry).

The settings folder, `%LOCALAPPDATA%\uShellNT`, stays in every case:
delete it by hand to remove your layouts and settings too. (A zip unpacked
by hand has `Uninstall.cmd`, which does steps 1 and 2 and asks about the
settings: packaging/github/README.md.)

The Store edition uninstalls like any Store app; Windows removes the
package and the data kept inside it. Run `ushellnt msg cleanup now` first
there too if you turned on anything it lists.
