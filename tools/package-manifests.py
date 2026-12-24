#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""The GitHub edition's winget and Scoop manifests for one release.

Reads the release zip(s) tools\\package-github.cmd wrote, checks each holds
the folder the manifests point into (uShellNT-<version>-<arch>/bin/ with
ushellnt.com and ushellnt-guard.exe), and writes from the templates in
packaging/winget and packaging/scoop:

  <out>/winget/manifests/<l>/<Publisher>/<Package>/<version>/<id>.yaml
                                                      <id>.installer.yaml
                                                      <id>.locale.en-US.yaml
  <out>/scoop/ushellnt.json

with the version, the download addresses and each zip's SHA-256 (winget
in capitals, Scoop in small letters, as each project writes them). Neither
format has a size field: the size is printed. Then it checks what it wrote
(the fields docs/packages.md relies on; a small YAML reader, no packages
needed). No network, nothing published: the winget-pkgs pull request and
the bucket commit are the maintainer's (docs/packages.md). The real check of
the winget files is `winget validate --manifest <folder>` on Windows (the
VM), and `winget install --manifest <folder>` on a clean account.

Usage:
  python3 -I tools/package-manifests.py --version 1.0.0 --zip <x64 zip>
      [--arm64-zip <arm64 zip>] --repo <owner>/<name> --publisher <name>
      --package-id <Publisher>.uShellNT [--out dist/packages]
      [--allow-placeholders]
  python3 -I tools/package-manifests.py --check     (the templates only)
  python3 -I tools/package-manifests.py --self-test

Without --repo, --publisher and --package-id the PLACEHOLDER values stay,
and the tool refuses (exit 3) unless --allow-placeholders: manifests with
placeholders are for looking at, never for a pull request.
"""

import hashlib
import json
import pathlib
import re
import sys
import tempfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
MANIFEST_VERSION = "1.10.0"
PLACEHOLDER_ID = "PLACEHOLDER-Publisher.uShellNT"
PLACEHOLDER_REPO = "PLACEHOLDER-owner/PLACEHOLDER-repo"
PLACEHOLDER_PUBLISHER = "PLACEHOLDER-Publisher"
WINGET_TEMPLATES = {"version": "version.yaml.in",
                    "installer": "installer.yaml.in",
                    "defaultLocale": "locale.en-US.yaml.in"}
# winget-pkgs' own patterns (manifest schema 1.10.0).
ID_RE = re.compile(r'^[^\.\s\\/:\*\?"<>\|\x01-\x1f]{1,32}(\.[^\.\s\\/:\*\?"<>\|\x01-\x1f]{1,32}){1,7}$')
VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+$")
SHA_RE = re.compile(r"^[A-Fa-f0-9]{64}$")
REPO_RE = re.compile(r"^[A-Za-z0-9-]+/[A-Za-z0-9._-]+$")
BINARIES = ("ushellnt.com", "ushellnt-guard.exe")


class Refused(Exception):
    pass


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 16), b""):
            digest.update(block)
    return digest.hexdigest()


def check_zip(path, version, arch):
    """The folder the manifests point into must be in the zip."""
    top = f"uShellNT-{version}-{arch}"
    try:
        with zipfile.ZipFile(path) as z:
            names = set(n.replace("\\", "/") for n in z.namelist())
    except (OSError, zipfile.BadZipFile) as e:
        raise Refused(f"{path}: not a readable zip ({e})")
    for name in BINARIES:
        if f"{top}/bin/{name}" not in names:
            raise Refused(f"{path}: no {top}/bin/{name} - is it the {version} {arch} zip?")
    tops = {n.split("/", 1)[0] for n in names}
    if tops != {top}:
        raise Refused(f"{path}: expected one folder {top}/, found {', '.join(sorted(tops))}")


# --- a small reader for the YAML these templates are -------------------------

def read_yaml(text):
    """Mappings, lists of mappings or scalars, block scalars (|-), comments.
    Enough for winget manifests as written here; refuses what it cannot read."""
    lines = []
    for raw in text.splitlines():
        if not raw.strip() or raw.lstrip().startswith("#"):
            lines.append(None)
            continue
        if "\t" in raw[: len(raw) - len(raw.lstrip())]:
            raise Refused(f"a tab in the indentation: {raw!r}")
        lines.append(raw)
    pos = 0

    def indent(s):
        return len(s) - len(s.lstrip(" "))

    def skip():
        nonlocal pos
        while pos < len(lines) and lines[pos] is None:
            pos += 1

    def scalar(v):
        v = v.strip()
        if len(v) >= 2 and v[0] == v[-1] and v[0] in "'\"":
            return v[1:-1]
        return v

    def block(level):
        nonlocal pos
        skip()
        if pos >= len(lines):
            return None
        if lines[pos].lstrip().startswith("- "):
            return seq(indent(lines[pos]))
        return mapping(indent(lines[pos]))

    def literal(level):
        nonlocal pos
        out = []
        while pos < len(lines):
            raw = text.splitlines()[pos]
            if raw.strip() and indent(raw) <= level:
                break
            out.append(raw[level + 2:] if raw.strip() else "")
            pos += 1
        return "\n".join(out).rstrip("\n")

    def entry(line, level, into):
        nonlocal pos
        m = re.match(r"^([A-Za-z0-9_#]+):(?:\s+(.*))?$", line.strip())
        if not m:
            raise Refused(f"not a key: {line!r}")
        key, value = m.group(1), m.group(2)
        if key in into:
            raise Refused(f"{key} twice")
        pos += 1
        if value is None:
            into[key] = block(level)
        elif value in ("|", "|-", ">", ">-"):
            into[key] = literal(level)
        else:
            into[key] = scalar(value)

    def mapping(level):
        nonlocal pos
        out = {}
        while True:
            skip()
            if pos >= len(lines) or indent(lines[pos]) < level:
                return out
            if indent(lines[pos]) > level:
                raise Refused(f"unexpected indentation: {lines[pos]!r}")
            if lines[pos].lstrip().startswith("- "):
                return out
            entry(lines[pos], level, out)

    def seq(level):
        nonlocal pos
        out = []
        while True:
            skip()
            if pos >= len(lines) or indent(lines[pos]) != level or not lines[pos].lstrip().startswith("- "):
                return out
            rest = lines[pos].lstrip()[2:]
            if re.match(r"^[A-Za-z0-9_]+:(\s|$)", rest):
                item = {}
                inner = level + 2
                lines[pos] = " " * inner + rest
                while True:
                    skip()
                    if pos >= len(lines) or indent(lines[pos]) != inner or lines[pos].lstrip().startswith("- "):
                        break
                    entry(lines[pos], inner, item)
                out.append(item)
            else:
                out.append(scalar(rest))
                pos += 1

    result = mapping(0)
    skip()
    if pos < len(lines):
        raise Refused(f"cannot read from: {lines[pos]!r}")
    return result


# --- checks ------------------------------------------------------------------

def check_winget(docs, version, archs, placeholders_ok):
    problems = []
    need = {
        "version": ["PackageIdentifier", "PackageVersion", "DefaultLocale", "ManifestType", "ManifestVersion"],
        "installer": ["PackageIdentifier", "PackageVersion", "InstallerType", "NestedInstallerType",
                      "Installers", "ManifestType", "ManifestVersion"],
        "defaultLocale": ["PackageIdentifier", "PackageVersion", "PackageLocale", "Publisher", "PackageName",
                          "License", "ShortDescription", "ManifestType", "ManifestVersion"],
    }
    ids = set()
    for kind, doc in docs.items():
        for key in need[kind]:
            if key not in doc or doc[key] in (None, ""):
                problems.append(f"{kind}: no {key}")
        if doc.get("ManifestType") != kind:
            problems.append(f"{kind}: ManifestType is {doc.get('ManifestType')!r}")
        if doc.get("ManifestVersion") != MANIFEST_VERSION:
            problems.append(f"{kind}: ManifestVersion {doc.get('ManifestVersion')!r}, not {MANIFEST_VERSION}")
        if doc.get("PackageVersion") != version:
            problems.append(f"{kind}: PackageVersion {doc.get('PackageVersion')!r}, not {version}")
        ids.add(doc.get("PackageIdentifier"))
    if len(ids) != 1:
        problems.append(f"PackageIdentifier differs between the files: {sorted(map(str, ids))}")
    pid = next(iter(ids)) if ids else ""
    if not ID_RE.match(str(pid)):
        problems.append(f"PackageIdentifier {pid!r} is not one winget takes")
    inst = docs.get("installer", {})
    if inst.get("InstallerType") != "zip" or inst.get("NestedInstallerType") != "portable":
        problems.append("installer: not a zip of a portable app")
    if inst.get("ArchiveBinariesDependOnPath") != "true":
        problems.append("installer: ArchiveBinariesDependOnPath must be true (the DLLs are beside the programs)")
    if docs.get("defaultLocale", {}).get("License") != "MPL-2.0":
        problems.append("defaultLocale: License is not MPL-2.0")
    found = []
    for item in inst.get("Installers") or []:
        arch = item.get("Architecture")
        found.append(arch)
        url = str(item.get("InstallerUrl", ""))
        if not url.startswith("https://"):
            problems.append(f"{arch}: InstallerUrl is not HTTPS")
        if not url.endswith(f"/uShellNT-{version}-github-{arch}.zip"):
            problems.append(f"{arch}: InstallerUrl does not end in uShellNT-{version}-github-{arch}.zip")
        if not SHA_RE.match(str(item.get("InstallerSha256", ""))):
            problems.append(f"{arch}: InstallerSha256 is not a SHA-256")
        files = item.get("NestedInstallerFiles") or []
        paths = [f.get("RelativeFilePath") for f in files if isinstance(f, dict)]
        for name in BINARIES:
            if f"uShellNT-{version}-{arch}\\bin\\{name}" not in paths:
                problems.append(f"{arch}: NestedInstallerFiles lacks bin\\{name}")
        aliases = [f.get("PortableCommandAlias") for f in files if isinstance(f, dict)]
        if "ushellnt" not in aliases:
            problems.append(f"{arch}: no PortableCommandAlias ushellnt")
    if sorted(found) != sorted(archs):
        problems.append(f"installer: architectures {found}, expected {archs}")
    problems += leftovers("winget", "\n".join(json.dumps(d) for d in docs.values()), placeholders_ok)
    return problems


def check_scoop(doc, version, archs, placeholders_ok):
    problems = []
    for key in ("version", "description", "homepage", "license", "architecture", "bin", "checkver", "autoupdate"):
        if key not in doc:
            problems.append(f"scoop: no {key}")
    if doc.get("version") != version:
        problems.append(f"scoop: version {doc.get('version')!r}, not {version}")
    if doc.get("license") != "MPL-2.0":
        problems.append("scoop: license is not MPL-2.0")
    names = {"x64": "64bit", "arm64": "arm64"}
    have = doc.get("architecture", {})
    if sorted(have) != sorted(names[a] for a in archs):
        problems.append(f"scoop: architectures {sorted(have)}, expected {[names[a] for a in archs]}")
    for arch in archs:
        entry = have.get(names[arch], {})
        if not str(entry.get("url", "")).endswith(f"/uShellNT-{version}-github-{arch}.zip"):
            problems.append(f"scoop {arch}: url does not end in uShellNT-{version}-github-{arch}.zip")
        if not re.match(r"^[a-f0-9]{64}$", str(entry.get("hash", ""))):
            problems.append(f"scoop {arch}: hash is not a lower-case SHA-256")
        if entry.get("extract_dir") != f"uShellNT-{version}-{arch}":
            problems.append(f"scoop {arch}: extract_dir is not uShellNT-{version}-{arch}")
    bins = json.dumps(doc.get("bin"))
    if "ushellnt.com" not in bins:
        problems.append("scoop: bin lacks bin\\ushellnt.com")
    if "persist" in doc:
        problems.append("scoop: persist - settings are in %LOCALAPPDATA%\\uShellNT, nothing in the app folder to keep")
    problems += leftovers("scoop", json.dumps(doc), placeholders_ok)
    return problems


def leftovers(what, text, placeholders_ok):
    problems = []
    if "{{" in text:
        problems.append(f"{what}: a template field was not filled: {re.findall(r'{{[A-Z0-9_]+}}', text)}")
    if not placeholders_ok and "PLACEHOLDER" in text:
        problems.append(f"{what}: PLACEHOLDER left (give --repo, --publisher and --package-id)")
    return problems


# --- writing -----------------------------------------------------------------

def fill(text, values):
    for key, value in values.items():
        text = text.replace("{{" + key + "}}", value)
    return text


def winget_text(template, values, kind, with_arm64):
    lines = template.splitlines()
    if with_arm64:
        out, inside = [], False
        for line in lines:
            if line.startswith("#  - Architecture: arm64"):
                inside = True
            if inside and line.startswith("#  "):
                out.append(line[1:])
                continue
            inside = False
            out.append(line)
        lines = out
    body = [l for l in lines if not l.lstrip().startswith("#")]
    head = f"# yaml-language-server: $schema=https://aka.ms/winget-manifest.{kind.lower() if kind != 'defaultLocale' else 'defaultLocale'}.{MANIFEST_VERSION}.schema.json"
    return fill("\n".join([head, "# Made by tools/package-manifests.py (uShellNT's sources).", ""] + body), values) + "\n"


def run(version, zips, repo, publisher, package_id, out, placeholders_ok, root=ROOT):
    if not VERSION_RE.match(version):
        raise Refused(f"version {version!r} is not x.y.z")
    if "x64" not in zips:
        raise Refused("the x64 zip is needed")
    if not REPO_RE.match(repo):
        raise Refused(f"--repo {repo!r} is not <owner>/<name>")
    if not ID_RE.match(package_id) or not package_id.endswith(".uShellNT"):
        raise Refused(f"--package-id {package_id!r}: <Publisher>.uShellNT, as winget takes it")
    archs = [a for a in ("x64", "arm64") if a in zips]
    hashes = {}
    for arch in archs:
        check_zip(zips[arch], version, arch)
        hashes[arch] = sha256_of(zips[arch])
    owner = repo.split("/")[0]
    values = {"PACKAGE_ID": package_id, "VERSION": version, "REPO": repo, "OWNER": owner,
              "PUBLISHER": publisher, "SHA256_X64": hashes["x64"].upper(),
              "SHA256_ARM64": hashes.get("arm64", "").upper()}

    publisher_part, package_part = package_id.split(".", 1)
    wdir = out / "winget" / "manifests" / publisher_part[0].lower() / publisher_part / package_part / version
    wdir.mkdir(parents=True, exist_ok=True)
    docs = {}
    for kind, template in WINGET_TEMPLATES.items():
        text = winget_text((root / "packaging" / "winget" / template).read_text(encoding="utf-8"),
                           values, kind, "arm64" in archs)
        name = {"version": f"{package_id}.yaml", "installer": f"{package_id}.installer.yaml",
                "defaultLocale": f"{package_id}.locale.en-US.yaml"}[kind]
        (wdir / name).write_text(text, encoding="utf-8", newline="\n")
        docs[kind] = read_yaml(text)

    scoop = json.loads((root / "packaging" / "scoop" / "ushellnt.json").read_text(encoding="utf-8"))
    scoop["##"] = "Made by tools/package-manifests.py from packaging/scoop/ushellnt.json (uShellNT's sources)."
    scoop["version"] = version
    names = {"x64": "64bit", "arm64": "arm64"}
    base = f"https://github.com/{repo}/releases/download/v{version}/"
    scoop["architecture"] = {names[a]: {"url": f"{base}uShellNT-{version}-github-{a}.zip",
                                        "hash": hashes[a], "extract_dir": f"uShellNT-{version}-{a}"}
                             for a in archs}
    if "arm64" in archs:
        scoop["autoupdate"]["architecture"]["arm64"] = {
            "url": f"https://github.com/{repo}/releases/download/v$version/uShellNT-$version-github-arm64.zip",
            "hash": {"url": "$url.sha256"}, "extract_dir": "uShellNT-$version-arm64"}
    text = json.dumps(scoop, indent=4, ensure_ascii=False).replace(PLACEHOLDER_REPO, repo) \
        .replace("PLACEHOLDER-owner", owner)
    scoop = json.loads(text)
    sdir = out / "scoop"
    sdir.mkdir(parents=True, exist_ok=True)
    (sdir / "ushellnt.json").write_text(text + "\n", encoding="utf-8", newline="\n")

    problems = check_winget(docs, version, archs, placeholders_ok) + check_scoop(scoop, version, archs, placeholders_ok)
    for arch in archs:
        print(f"{arch}: {pathlib.Path(zips[arch]).name}, {pathlib.Path(zips[arch]).stat().st_size} bytes, sha256 {hashes[arch]}")
    print(f"winget: {wdir}")
    print(f"scoop:  {sdir / 'ushellnt.json'}")
    return problems


def check_templates(root=ROOT):
    """The templates alone: fields there, readable once filled."""
    problems = []
    values = {"PACKAGE_ID": "Example.uShellNT", "VERSION": "9.9.9", "REPO": "example/ushellnt",
              "OWNER": "example", "PUBLISHER": "Example", "SHA256_X64": "A" * 64, "SHA256_ARM64": "B" * 64}
    for with_arm64 in (False, True):
        docs = {}
        for kind, template in WINGET_TEMPLATES.items():
            path = root / "packaging" / "winget" / template
            try:
                docs[kind] = read_yaml(winget_text(path.read_text(encoding="utf-8"), values, kind, with_arm64))
            except (OSError, Refused) as e:
                problems.append(f"{path}: {e}")
        if len(docs) == 3:
            problems += check_winget(docs, "9.9.9", ["x64", "arm64"] if with_arm64 else ["x64"], False)
    try:
        scoop = json.loads((root / "packaging" / "scoop" / "ushellnt.json").read_text(encoding="utf-8"))
        for key in ("version", "architecture", "bin", "shortcuts", "checkver", "autoupdate", "pre_uninstall"):
            if key not in scoop:
                problems.append(f"scoop template: no {key}")
        if "persist" in scoop:
            problems.append("scoop template: persist")
    except (OSError, ValueError) as e:
        problems.append(f"scoop template: {e}")
    return problems


# --- self-test ---------------------------------------------------------------

def make_zip(path, top, files=BINARIES, extra=()):
    with zipfile.ZipFile(path, "w") as z:
        for name in files:
            z.writestr(f"{top}/bin/{name}", b"MZ" + name.encode())
        z.writestr(f"{top}/README-first.txt", b"read me")
        for name in extra:
            z.writestr(name, b"x")


def self_test():
    failed = 0

    def case(name, ok):
        nonlocal failed
        print(("ok    " if ok else "WRONG ") + name)
        failed += 0 if ok else 1

    case("the templates pass on their own", check_templates() == [])
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        x64 = tmp / "uShellNT-1.2.3-github-x64.zip"
        make_zip(x64, "uShellNT-1.2.3-x64")
        arm = tmp / "uShellNT-1.2.3-github-arm64.zip"
        make_zip(arm, "uShellNT-1.2.3-arm64")
        out = tmp / "out"
        problems = run("1.2.3", {"x64": x64}, "example/ushellnt", "Example", "Example.uShellNT", out, False)
        case("a full release writes manifests that pass", problems == [])
        inst = (out / "winget/manifests/e/Example/uShellNT/1.2.3/Example.uShellNT.installer.yaml").read_text()
        case("winget carries the zip's SHA-256 in capitals", sha256_of(x64).upper() in inst)
        case("winget points into the zip's folder", "uShellNT-1.2.3-x64\\bin\\ushellnt.com" in inst)
        case("winget has no arm64 entry without its zip", "arm64" not in read_yaml(inst)["Installers"][0]["Architecture"]
             and len(read_yaml(inst)["Installers"]) == 1)
        scoop = json.loads((out / "scoop/ushellnt.json").read_text())
        case("scoop carries the hash in small letters", scoop["architecture"]["64bit"]["hash"] == sha256_of(x64))
        case("scoop's owner and repo filled everywhere", "PLACEHOLDER" not in json.dumps(scoop)
             and scoop["checkver"]["github"] == "https://github.com/example/ushellnt")
        case("scoop autoupdate keeps $version", "$version" in json.dumps(scoop["autoupdate"]))

        out2 = tmp / "out2"
        problems = run("1.2.3", {"x64": x64, "arm64": arm}, "example/ushellnt", "Example", "Example.uShellNT", out2, False)
        inst2 = read_yaml((out2 / "winget/manifests/e/Example/uShellNT/1.2.3/Example.uShellNT.installer.yaml").read_text())
        case("arm64 given: both architectures, still passing",
             problems == [] and [i["Architecture"] for i in inst2["Installers"]] == ["x64", "arm64"])
        case("arm64 keeps its newer Windows", inst2["Installers"][1].get("MinimumOSVersion") == "10.0.22000.0")
        scoop2 = json.loads((out2 / "scoop/ushellnt.json").read_text())
        case("arm64 given: scoop has it too", sorted(scoop2["architecture"]) == ["64bit", "arm64"]
             and "arm64" in scoop2["autoupdate"]["architecture"])

        problems = run("1.2.3", {"x64": x64}, PLACEHOLDER_REPO, PLACEHOLDER_PUBLISHER, PLACEHOLDER_ID, tmp / "o3", False)
        case("placeholders refused for a release", any("PLACEHOLDER" in p for p in problems))
        problems = run("1.2.3", {"x64": x64}, PLACEHOLDER_REPO, PLACEHOLDER_PUBLISHER, PLACEHOLDER_ID, tmp / "o4", True)
        case("placeholders allowed when asked", problems == [])

        def refused(**kw):
            args = dict(version="1.2.3", zips={"x64": x64}, repo="example/ushellnt", publisher="Example",
                        package_id="Example.uShellNT", out=tmp / "o5", placeholders_ok=False)
            args.update(kw)
            try:
                run(**args)
            except Refused:
                return True
            return False

        other = tmp / "other.zip"
        make_zip(other, "uShellNT-1.2.4-x64")
        case("a zip of another version refused", refused(zips={"x64": other}))
        noguard = tmp / "noguard.zip"
        make_zip(noguard, "uShellNT-1.2.3-x64", files=("ushellnt.com",))
        case("a zip without the guard refused", refused(zips={"x64": noguard}))
        loose = tmp / "loose.zip"
        make_zip(loose, "uShellNT-1.2.3-x64", extra=("stray.txt",))
        case("a zip with more than its one folder refused", refused(zips={"x64": loose}))
        broken = tmp / "broken.zip"
        broken.write_bytes(b"not a zip")
        case("not a zip refused", refused(zips={"x64": broken}))
        case("a version that is not x.y.z refused", refused(version="1.2"))
        case("no x64 zip refused", refused(zips={"arm64": arm}))
        case("a package id winget refuses is refused", refused(package_id="Example uShellNT"))

    case("the reader refuses a key twice", _refuses("A: 1\nA: 2\n"))
    case("the reader refuses tabs", _refuses("A:\n\t- 1\n"))
    case("the reader reads lists of mappings", read_yaml("L:\n  - A: 1\n    B: 2\n  - A: 3\n") ==
         {"L": [{"A": "1", "B": "2"}, {"A": "3"}]})
    case("the reader reads |- blocks", read_yaml("D: |-\n  one\n  two\nE: x\n") == {"D": "one\ntwo", "E": "x"})
    print("self-test: " + ("every case as expected" if not failed else f"{failed} case(s) wrong"))
    return 1 if failed else 0


def _refuses(text):
    try:
        read_yaml(text)
    except Refused:
        return True
    return False


def main(argv):
    if argv[:1] == ["--self-test"]:
        return self_test()
    if argv[:1] == ["--check"]:
        problems = check_templates()
        for p in problems:
            print("problem: " + p)
        print("templates: " + ("ok" if not problems else f"{len(problems)} problem(s)"))
        return 1 if problems else 0
    opts = {"--version": None, "--zip": None, "--arm64-zip": None, "--repo": PLACEHOLDER_REPO,
            "--publisher": PLACEHOLDER_PUBLISHER, "--package-id": PLACEHOLDER_ID, "--out": "dist/packages"}
    allow = False
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == "--allow-placeholders":
            allow = True
        elif a in opts and args:
            opts[a] = args.pop(0)
        else:
            print(__doc__)
            return 2
    if not opts["--version"] or not opts["--zip"]:
        print(__doc__)
        return 2
    zips = {"x64": opts["--zip"]}
    if opts["--arm64-zip"]:
        zips["arm64"] = opts["--arm64-zip"]
    try:
        problems = run(opts["--version"], zips, opts["--repo"], opts["--publisher"], opts["--package-id"],
                       pathlib.Path(opts["--out"]), allow)
    except Refused as e:
        print("refused: " + str(e))
        return 1
    for p in problems:
        print("problem: " + p)
    if any("PLACEHOLDER" in p for p in problems):
        return 3
    if problems:
        return 1
    print("next: winget validate --manifest <the winget folder> on Windows (docs/packages.md)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
