#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Checks the Store package's manifest template before a Windows run does.

    python3 -I tools/check-msix-manifest.py [repository]
    python3 -I tools/check-msix-manifest.py --self-test

packaging/windows/AppxManifest.xml.in, against what fills and packs it:
- every @VALUE@ is one tools/msix-windows.ps1 fills;
- filled with sample values it is well-formed XML;
- every capability it can declare (also the ones msix-windows.ps1 puts in)
  is explained in packaging/store/certification-notes.md, so the
  restricted-capability justification never misses one;
- capabilities the Store would not grant this app are not there at all
  (allowElevation, unvirtualizedResources, broadFileSystemAccess,
  packageManagement);
- the start-at-sign-in task is off until the user turns it on
  (Enabled="false");
- every Assets\\ picture it names is one tools/msix-assets makes;
- every program it starts is one CMake installs, every shared font is in
  assets/fonts, and the app extension's public folder exists;
- desktop4:Subsystem sits on uap5:AppExecutionAlias (the schema's place);
- there is one Application (the Store certifies no package with several);
- every Application Id is unique, starts with a letter, holds only letters,
  digits and dots, and is at most 64 characters;
- no execution alias is declared twice (one alias, one program);
- the capabilities come in MakeAppx's order: the foundation's Capability,
  then the uap ones, then rescap, DeviceCapability last (with the one the
  script puts in for @NOTIFICATIONS@ where it lands).
tools/check-sources.py runs it on the whole repository.
"""

import os
import re
import sys
import tempfile
import xml.etree.ElementTree as ET

MANIFEST = "packaging/windows/AppxManifest.xml.in"
SCRIPT = "tools/msix-windows.ps1"
NOTES = "packaging/store/certification-notes.md"
ASSETS = "tools/msix-assets/main.cpp"
REFUSED = ("allowElevation", "unvirtualizedResources", "broadFileSystemAccess", "packageManagement")


def read(root, rel):
    path = os.path.join(root, rel)
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def installed_programs(root):
    """Names of the executables CMake builds and installs."""
    built, installed = set(), set()
    for d, dirs, files in os.walk(root):
        dirs[:] = [x for x in dirs if not x.startswith(".") and x not in ("build", "tests")]
        if "CMakeLists.txt" not in files:
            continue
        with open(os.path.join(d, "CMakeLists.txt"), encoding="utf-8", errors="replace") as f:
            text = f.read()
        built.update(re.findall(r"(?:qt_add_executable|add_executable)\s*\(\s*([A-Za-z0-9_.-]+)", text))
        for args in re.findall(r"install\s*\(\s*TARGETS\s+([^)]*)\)", text):
            installed.update(w for w in args.split() if not w.isupper())
    return built & installed


def check(root, out):
    """Calls out(level, path, line, message) for each problem; returns their count."""
    errors = 0

    def err(path, line, msg):
        nonlocal errors
        errors += 1
        out("ERROR", path, line, msg)

    text = read(root, MANIFEST)
    if text is None:
        return 0  # no Store package in this tree
    script = read(root, SCRIPT) or ""
    notes = read(root, NOTES)

    # The values msix-windows.ps1 fills.
    filled = set(re.findall(r"'(@[A-Z_]+@)'\s*=", script)) | set(re.findall(r"Replace\('(@[A-Z_]+@)'", script))
    for m in re.finditer(r"@[A-Z_]+@", text):
        if m.group(0) not in filled:
            err(MANIFEST, line_of(text, m.start()), f"{m.group(0)} is not filled by {SCRIPT}")

    # What the script can put in for @NOTIFICATIONS@ and the like: capabilities too.
    extra = re.findall(r"<(?:\w+:)?Capability\s+Name=\"(\w+)\"", script)
    sample = re.sub(r"@[A-Z_]+@", "x", text)
    sample = re.sub(r"<!--.*?-->", "", sample, flags=re.S)
    try:
        ET.fromstring(sample.encode("utf-8"))
    except ET.ParseError as e:
        err(MANIFEST, e.position[0] if e.position else 1, f"not well-formed XML once filled: {e}")

    caps = [(m.group(1), line_of(text, m.start()))
            for m in re.finditer(r"<(?:\w+:)?Capability\s+Name=\"(\w+)\"", text)]
    caps += [(c, 1) for c in extra]
    for cap, ln in caps:
        explained = notes is not None and re.search(r"\b" + cap + r"\b", notes) is not None
        if cap in REFUSED:
            err(MANIFEST, ln, f"{cap}: the Store does not grant it to this app (packaging/store/README.md)")
        elif not explained:
            err(MANIFEST, ln, f"capability {cap} is not explained in {NOTES} ")
    for name in REFUSED:
        m = re.search(r"\b" + name + r"\b", re.sub(r"<!--.*?-->", lambda c: " " * len(c.group(0)), text, flags=re.S))
        if m and not any(c == name for c, _ in caps):
            err(MANIFEST, line_of(text, m.start()), f"{name}: the Store does not grant it to this app")

    # Start at sign-in only after the user says so.
    for m in re.finditer(r"<desktop:StartupTask\b[^>]*>", text):
        if not re.search(r"\bEnabled=\"false\"", m.group(0)):
            err(MANIFEST, line_of(text, m.start()), "StartupTask must be Enabled=\"false\" (the user turns it on)")

    # desktop4:Subsystem only on uap5:AppExecutionAlias.
    for m in re.finditer(r"<([\w:]+)\b[^>]*\bdesktop4:Subsystem=", text):
        if m.group(1) != "uap5:AppExecutionAlias":
            err(MANIFEST, line_of(text, m.start()), f"desktop4:Subsystem on {m.group(1)}: it belongs on uap5:AppExecutionAlias")

    # Application ids: unique, a letter first, letters, digits and dots, <= 64.
    ids = {}
    for m in re.finditer(r"<Application\s+Id=\"([^\"]*)\"", text):
        app, ln = m.group(1), line_of(text, m.start())
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9]*(\.[A-Za-z0-9]+)*", app) or len(app) > 64:
            err(MANIFEST, ln, f"Application Id {app!r}: a letter first, then letters, digits and dots, at most 64")
        if app in ids:
            err(MANIFEST, ln, f"Application Id {app!r} twice (also line {ids[app]})")
        ids.setdefault(app, ln)
        if len(ids) == 2 and app != next(iter(ids)):
            err(MANIFEST, ln, "a second Application: the Store certifies no package with several (the kit's \"Application count\")")

    # One alias, one program.
    aliases = {}
    for m in re.finditer(r"<uap\d*:ExecutionAlias\s+Alias=\"([^\"]+)\"", text):
        alias, ln = m.group(1).lower(), line_of(text, m.start())
        if alias in aliases:
            err(MANIFEST, ln, f"execution alias {m.group(1)} declared twice (also line {aliases[alias]})")
        aliases.setdefault(alias, ln)

    # The capabilities' order, with what the script fills in where it lands.
    fills = dict(re.findall(r"\$text\.Replace\('(@[A-Z_]+@)',\s*\$(\w+)\)", script))
    block = re.search(r"<Capabilities>(.*?)</Capabilities>", text, flags=re.S)
    if block:
        body = re.sub(r"<!--.*?-->", lambda c: " " * len(c.group(0)), block.group(1), flags=re.S)
        def rank(tag):
            if tag.endswith("DeviceCapability"):
                return 3, "DeviceCapability"
            if ":" not in tag:
                return 0, "the foundation's Capability"
            prefix = tag.split(":")[0]
            if prefix.startswith("uap"):
                return 1, "a uap capability"
            return 2, f"a {prefix} capability"
        seen = []
        for m in re.finditer(r"<([\w:]*Capability)\b|(@[A-Z_]+@)", body):
            tag = m.group(1)
            if m.group(2):
                var = fills.get(m.group(2))
                put = re.search(r"\$" + var + r"\s*=.*?<([\w:]*Capability)\b", script) if var else None
                if not put:
                    continue
                tag = put.group(1)
            seen.append((rank(tag), line_of(text, block.start(1) + m.start())))
        for i in range(1, len(seen)):
            (r_prev, what_prev), _ = seen[i - 1]
            (r_now, what_now), ln = seen[i]
            if r_now < r_prev:
                err(MANIFEST, ln, f"capabilities out of order: {what_now} after {what_prev} "
                                  "(the foundation's Capability, then uap, then rescap, DeviceCapability last)")

    # The pictures msix-assets makes.
    assets_src = read(root, ASSETS) or ""
    made = set(re.findall(r"QStringLiteral\(\"(\w+)(?:\"|\.)", assets_src))
    for m in re.finditer(r"Assets\\(\w+)\.png", text):
        if m.group(1) not in made:
            err(MANIFEST, line_of(text, m.start()), f"Assets\\{m.group(1)}.png is not made by {ASSETS}")

    # Paths inside the package: the schema's ST_FileName pattern, relative
    # (MakeAppx refuses "\\bin\\x" or "bin\\x." with error C00CE169).
    relative = re.compile(r"([^/\\]*[^./\\]+)(\\[^/\\]*[^./\\]+)*|([^/\\]*[^./\\]+)(/[^/\\]*[^./\\]+)*")
    for m in re.finditer(r"\b(File|Executable)=\"([^\"@]*)\"", text):
        if not relative.fullmatch(m.group(2)):
            err(MANIFEST, line_of(text, m.start()), f"{m.group(1)}=\"{m.group(2)}\" is not a path relative to the package")

    # A console execution alias needs its Application to allow several
    # instances (MakeAppx: "cannot declare the attribute Subsystem with value
    # console without ... SupportsMultipleInstances").
    for m in re.finditer(r"<Application\b([^>]*)>(.*?)</Application>", text, re.S):
        if 'desktop4:Subsystem="console"' in m.group(2) and 'desktop4:SupportsMultipleInstances="true"' not in m.group(1):
            err(MANIFEST, line_of(text, m.start()), "an Application with a console execution alias needs desktop4:SupportsMultipleInstances=\"true\"")

    # Programs, fonts, public folders.
    programs = installed_programs(root)
    for m in re.finditer(r"Executable=\"bin\\([\w.-]+)\.exe\"", text):
        if m.group(1) not in programs:
            err(MANIFEST, line_of(text, m.start()), f"bin\\{m.group(1)}.exe is not a program CMake installs")
    for m in re.finditer(r"<uap4:Font\s+File=\"bin\\fonts\\([^\"]+)\"", text):
        if not os.path.exists(os.path.join(root, "assets", "fonts", m.group(1))):
            err(MANIFEST, line_of(text, m.start()), f"font {m.group(1)} is not in assets/fonts")
    for m in re.finditer(r"PublicFolder=\"([\w-]+)\"", text):
        if not os.path.isdir(os.path.join(root, "packaging", "windows", m.group(1))):
            err(MANIFEST, line_of(text, m.start()), f"public folder {m.group(1)}: no packaging/windows/{m.group(1)}")
    return errors


# --- self-test ------------------------------------------------------------------

GOOD = {
    MANIFEST: """<?xml version="1.0" encoding="utf-8"?>
<!-- a comment with allowElevation in it is fine -->
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
  xmlns:uap5="http://schemas.microsoft.com/appx/manifest/uap/windows10/5"
  xmlns:desktop="http://schemas.microsoft.com/appx/manifest/desktop/windows10"
  xmlns:desktop4="http://schemas.microsoft.com/appx/manifest/desktop/windows10/4"
  xmlns:uap4="http://schemas.microsoft.com/appx/manifest/uap/windows10/4"
  xmlns:uap3="http://schemas.microsoft.com/appx/manifest/uap/windows10/3"
  xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities">
  <Identity Name="@NAME@" Version="@VERSION@" />
  <Properties><Logo>Assets\\StoreLogo.png</Logo></Properties>
  <Applications>
    <Application Id="Shell" Executable="bin\\app-guard.exe" desktop4:SupportsMultipleInstances="true">
      <Extensions>
        <desktop:Extension Category="windows.startupTask" Executable="bin\\app-guard.exe">
          <desktop:StartupTask TaskId="t" Enabled="false" />
        </desktop:Extension>
        <uap4:Extension Category="windows.sharedFonts"><uap4:SharedFonts>
          <uap4:Font File="bin\\fonts\\Sans.ttf" /></uap4:SharedFonts></uap4:Extension>
        <uap3:Extension Category="windows.appExtension">
          <uap3:AppExtension Name="n" Id="i" PublicFolder="terminal" /></uap3:Extension>
        <uap5:Extension Category="windows.appExecutionAlias" Executable="bin\\app-guard.exe">
          <uap5:AppExecutionAlias desktop4:Subsystem="console"><uap5:ExecutionAlias Alias="a.exe" /></uap5:AppExecutionAlias>
        </uap5:Extension>
      </Extensions>
    </Application>
  </Applications>
  <Capabilities>
    <Capability Name="internetClient" />
    @NOTIFICATIONS@
    <rescap:Capability Name="runFullTrust" />
  </Capabilities>
</Package>
""",
    SCRIPT: """$capability = '<uap3:Capability Name="userNotificationListener" />'
$values = @{ '@NAME@' = $Name; '@VERSION@' = $Version }
$text = $text.Replace('@NOTIFICATIONS@', $capability)
""",
    NOTES: "`runFullTrust`, `userNotificationListener`, `internetClient`\n",
    ASSETS: 'scaled(QStringLiteral("StoreLogo"), QSize(50, 50), 1.0);\n',
    "CMakeLists.txt": "qt_add_executable(app-guard main.cpp)\ninstall(TARGETS app-guard RUNTIME DESTINATION bin)\n",
    "assets/fonts/Sans.ttf": "",
    "packaging/windows/terminal/Fragments/x.json": "{}\n",
}

SELF_TESTS = [
    ("a good manifest stays quiet", {}, []),
    ("a capability the notes do not explain",
     {NOTES: "`runFullTrust`, `internetClient`\n"}, ["userNotificationListener is not explained"]),
    ("a start-up task that turns itself on",
     {MANIFEST: GOOD[MANIFEST].replace('Enabled="false"', 'Enabled="true"')}, ["StartupTask must be"]),
    ("a picture msix-assets does not make",
     {MANIFEST: GOOD[MANIFEST].replace("Assets\\StoreLogo.png", "Assets\\BadgeLogo.png")}, ["BadgeLogo.png is not made"]),
    ("a value the script does not fill",
     {MANIFEST: GOOD[MANIFEST].replace("@VERSION@", "@WHATEVER@")}, ["@WHATEVER@ is not filled"]),
    ("a refused capability",
     {MANIFEST: GOOD[MANIFEST].replace('<rescap:Capability Name="runFullTrust" />',
                                       '<rescap:Capability Name="runFullTrust" />\n    <rescap:Capability Name="allowElevation" />')},
     ["allowElevation: the Store does not grant"]),
    ("the subsystem on the extension",
     {MANIFEST: GOOD[MANIFEST].replace('Executable="bin\\app-guard.exe">\n          <uap5:AppExecutionAlias desktop4:Subsystem="console">',
                                       'Executable="bin\\app-guard.exe" desktop4:Subsystem="console">\n          <uap5:AppExecutionAlias>')},
     ["desktop4:Subsystem on uap5:Extension"]),
    ("a program CMake does not install, a missing font",
     {MANIFEST: GOOD[MANIFEST].replace('Id="Shell" Executable="bin\\app-guard.exe"', 'Id="Shell" Executable="bin\\other.exe"')
                              .replace("Sans.ttf", "Serif.ttf")},
     ["bin\\other.exe is not a program", "font Serif.ttf"]),
    ("broken XML", {MANIFEST: GOOD[MANIFEST].replace("</Capabilities>", "")}, ["not well-formed"]),
    ("the script's capability after rescap",
     {MANIFEST: GOOD[MANIFEST].replace('    @NOTIFICATIONS@\n    <rescap:Capability Name="runFullTrust" />',
                                       '    <rescap:Capability Name="runFullTrust" />\n    @NOTIFICATIONS@')},
     ["capabilities out of order: a uap capability after a rescap capability"]),
    ("the foundation's Capability last",
     {MANIFEST: GOOD[MANIFEST].replace('    <Capability Name="internetClient" />\n', '')
                              .replace('  </Capabilities>', '    <Capability Name="internetClient" />\n  </Capabilities>')},
     ["the foundation's Capability after a rescap capability"]),
    ("two applications with one id, a bad id",
     {MANIFEST: GOOD[MANIFEST].replace('  </Applications>',
                                       '    <Application Id="Shell" Executable="bin\\app-guard.exe" />\n'
                                       '    <Application Id="Safe-Mode" Executable="bin\\app-guard.exe" />\n  </Applications>')},
     ["Application Id 'Shell' twice", "Application Id 'Safe-Mode'"]),
    ("a second application",
     {MANIFEST: GOOD[MANIFEST].replace('  </Applications>',
                                       '    <Application Id="SafeMode" Executable="bin\\app-guard.exe" />\n  </Applications>')},
     ["a second Application"]),
    ("one alias twice",
     {MANIFEST: GOOD[MANIFEST].replace('<uap5:ExecutionAlias Alias="a.exe" />',
                                       '<uap5:ExecutionAlias Alias="a.exe" /><uap5:ExecutionAlias Alias="A.exe" />')},
     ["execution alias A.exe declared twice"]),
    ("a console alias on a single-instance application",
     {MANIFEST: GOOD[MANIFEST].replace(' desktop4:SupportsMultipleInstances="true"', '', 1)},
     ["needs desktop4:SupportsMultipleInstances"]),
    ("a font path from the package's root",
     {MANIFEST: GOOD[MANIFEST].replace('File="bin\\fonts\\Sans.ttf"', 'File="\\bin\\fonts\\Sans.ttf"')},
     ["is not a path relative to the package"]),
]


def self_test():
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for number, (title, change, expect) in enumerate(SELF_TESTS):
            d = os.path.join(tmp, str(number))
            for rel, body in {**GOOD, **change}.items():
                path = os.path.join(d, rel)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(body)
            got = []
            check(d, lambda lv, p, ln, msg: got.append(msg))
            ok = all(any(piece in m for m in got) for piece in expect) if expect else not got
            print(("ok    " if ok else "FAIL  ") + "msix manifest: " + title)
            if not ok:
                for m in got:
                    print("        " + m)
            failed += not ok
    return failed


def main(argv):
    if argv[1:2] == ["--self-test"]:
        failed = self_test()
        print("self-test: " + ("every case as expected" if not failed else f"{failed} case(s) wrong"))
        return 1 if failed else 0
    root = argv[1] if len(argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    n = check(root, lambda lv, p, ln, msg: print(f"{p}:{ln}: {lv}: {msg}"))
    print(f"{MANIFEST}: {n} errors")
    return 1 if n else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
