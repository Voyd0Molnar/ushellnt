#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Compile every C++ source for syntax only, before the Windows VM sees it.

Three VM runs in a row (20, 21, 22: about three hours each) stopped on
compile errors in code nobody had built: one closing brace too many in a
braced initializer, a braced list split by Q_ARG, a std::unique_ptr given to
a helper that took QObject *. `g++ -fsyntax-only` finds all of them in
seconds per file, without a build folder:

  - the Qt headers of this machine (pkg-config's Qt6 cflags);
  - the repo's include folders, and the file's own folder;
  - the Qt Remote Objects headers (rep_<file>_source.h, rep_<file>_replica.h)
    made by Qt's repc from sdk/interfaces/*.rep into a temporary folder, the
    names CMake gives them (sdk/interfaces/CMakeLists.txt);
  - an empty stub for every "<name>.moc" a source includes (moc's output is
    not needed to check the source itself).

What it cannot see: the Windows-only code. Its headers are Linux's and Qt's
of this machine (6.12 here, 6.8.3 on Windows and in the release), so a
`#ifdef Q_OS_WIN` branch is never compiled, and an API newer than 6.8 passes
(docs/testing.md). A file that needs a Windows header outright (windows.h,
winrt/...) is counted "skipped (Windows only)", as are the sources CMake adds
only inside if(WIN32).

  python3 -I tools/syntax-check.py [--changed-since <rev>] [--jobs N] [files...]
  python3 -I tools/syntax-check.py --self-test

With no files and no --changed-since: every .cpp under core/, plugins/,
tests/ and tools/ (not the plugin templates, which are data). Prints only
the errors (file:line: error: ...) and one summary line "N files: E errors,
S skipped"; exit status 1 when a file has an error.
"""

import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TREES = ("core", "plugins", "tests", "tools")
# Data or another system's code, never compiled here.
SKIP_PREFIXES = ("tools/templates/", "tools/winvm/touch/")

INCLUDE_DIRS = ("core/host", "core/common", "core/theme", "core/guard", "core",
                "sdk/include", "sdk/include/ushellnt", "sdk/interfaces", "tests")

QT_MODULES = ("Qt6Core", "Qt6Gui", "Qt6Qml", "Qt6Quick", "Qt6QuickControls2", "Qt6Test",
              "Qt6Network", "Qt6RemoteObjects", "Qt6DBus")

# Headers only Windows has: a file that cannot find one of these is Windows'.
WINDOWS_HEADER = re.compile(
    r"fatal error: ((winrt/|wil/)[^:]*|[A-Za-z0-9_]+\.h): No such file or directory")
WINDOWS_NAMES = {
    "windows.h", "qt_windows.h", "appmodel.h", "commctrl.h", "dbghelp.h", "dwmapi.h",
    "knownfolders.h", "objbase.h", "propidl.h", "propkey.h", "propsys.h", "shellapi.h",
    "shlobj.h", "shlwapi.h", "shobjidl.h", "wincred.h", "winuser.h", "winreg.h", "tlhelp32.h",
    "psapi.h", "powrprof.h", "wtsapi32.h", "setupapi.h", "devguid.h", "lm.h", "winldap.h",
    "winber.h", "security.h", "sspi.h", "iphlpapi.h", "wlanapi.h", "ras.h", "raserror.h",
    "winspool.h", "wbemidl.h", "comdef.h", "mmdeviceapi.h", "endpointvolume.h",
    "audiopolicy.h", "functiondiscoverykeys_devpkey.h", "initguid.h", "combaseapi.h",
    "roapi.h", "winstring.h", "unknwn.h", "oleauto.h", "shtypes.h", "uxtheme.h",
    "highlevelmonitorconfigurationapi.h", "physicalmonitorenumerationapi.h", "winioctl.h",
    "ntddvdeo.h", "sddl.h", "aclapi.h", "userenv.h", "netlistmgr.h", "wininet.h",
    "winhttp.h", "bcrypt.h", "ncrypt.h", "wincrypt.h", "versionhelpers.h", "processthreadsapi.h",
}
ERROR_LINE = re.compile(r"^(.*?):(\d+):(\d+:)?\s*(fatal error|error):\s*(.*)$")
MOC_INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"/]+\.moc)"', re.M)


def rel(path):
    return os.path.relpath(path, ROOT).replace(os.sep, "/")


def find_tool(names, extra=()):
    for candidate in extra:
        if os.path.isfile(candidate):
            return candidate
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


def find_repc():
    given = os.environ.get("USHELLNT_REPC")
    if given:
        return given if os.path.isfile(given) else None
    found = find_tool((), ("/usr/lib/qt6/repc", "/usr/lib/qt6/bin/repc", "/usr/lib/qt6/libexec/repc",
                           "/usr/lib64/qt6/libexec/repc"))
    if found:
        return found
    qmake = shutil.which("qmake6") or shutil.which("qmake")
    if qmake:
        try:
            for key in ("QT_HOST_LIBEXECS", "QT_HOST_BINS"):
                where = subprocess.run([qmake, "-query", key], capture_output=True, text=True,
                                       timeout=10).stdout.strip()
                if where and os.path.isfile(os.path.join(where, "repc")):
                    return os.path.join(where, "repc")
        except (OSError, subprocess.SubprocessError):
            pass
    return shutil.which("repc")


def compiler():
    return find_tool(("g++", "clang++"))


def qt_flags():
    pc = shutil.which("pkg-config")
    if not pc:
        return []
    out = subprocess.run([pc, "--cflags"] + list(QT_MODULES), capture_output=True, text=True)
    if out.returncode != 0:
        # One module missing (no DBus, say): ask for each on its own.
        flags = []
        for module in QT_MODULES:
            one = subprocess.run([pc, "--cflags", module], capture_output=True, text=True)
            if one.returncode == 0:
                flags += one.stdout.split()
        return list(dict.fromkeys(flags))
    return out.stdout.split()


def windows_only_sources():
    """Sources CMake adds only inside if(WIN32) ... endif() blocks."""
    found = set()
    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = [d for d in dirnames if d not in (".git", ".claude", "prototypes", "build")]
        if "CMakeLists.txt" not in filenames:
            continue
        path = os.path.join(dirpath, "CMakeLists.txt")
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
        depth_win = []
        for line in lines:
            code = line.split("#", 1)[0].strip()
            low = code.lower()
            if re.match(r"^if\s*\(", low):
                depth_win.append(bool(re.match(r"^if\s*\(\s*win32\s*\)", low)))
                continue
            if re.match(r"^endif\s*\(", low):
                if depth_win:
                    depth_win.pop()
                continue
            if re.match(r"^else(if)?\s*\(", low) and depth_win:
                depth_win[-1] = False  # the other branch of if(WIN32) is not Windows'
                continue
            # Only sources added there; set_source_files_properties names
            # sources every system builds (a Windows compile option).
            if any(depth_win) and not low.startswith("set_source_files_properties"):
                for name in re.findall(r"[\w./-]+\.cpp", code):
                    found.add(rel(os.path.normpath(os.path.join(dirpath, name))))
    return found


def string_definitions():
    """-D flags for the string macros CMake defines (USHELLNT_VERSION, TEST_SOURCE,
    a plugin's path): a stand-in string. Valueless ones are build options
    (USHELLNT_EDITION_GITHUB, ...), left out: the default build is checked."""
    names = set()
    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = [d for d in dirnames if d not in (".git", ".claude", "prototypes", "build")]
        for name in filenames:
            if name != "CMakeLists.txt" and not name.endswith(".cmake"):
                continue
            with open(os.path.join(dirpath, name), encoding="utf-8", errors="replace") as f:
                text = f.read()
            for call in re.findall(r"compile_definitions\s*\(([^)]*)\)", text):
                names.update(re.findall(r"\b([A-Za-z_][A-Za-z0-9_]*)=\"", call))
    return ["-D%s=\"%s\"" % (n, ROOT if n == "TEST_SOURCE" else "x") for n in sorted(names)]


def all_sources():
    out = []
    for tree in TREES:
        for dirpath, dirnames, filenames in os.walk(os.path.join(ROOT, tree)):
            for name in filenames:
                if name.endswith(".cpp"):
                    out.append(rel(os.path.join(dirpath, name)))
    return sorted(p for p in out if not p.startswith(SKIP_PREFIXES))


def changed_since(rev):
    out = subprocess.run(["git", "-C", ROOT, "diff", "--name-only", "--diff-filter=d", rev, "--"]
                         + list(TREES), capture_output=True, text=True)
    if out.returncode != 0:
        raise SystemExit("git diff " + rev + ": " + out.stderr.strip())
    return sorted(p for p in out.stdout.split() if p.endswith(".cpp") and not p.startswith(SKIP_PREFIXES))


def prepare(workdir, sources, repc):
    """The stub .moc files and the repc headers the sources include."""
    stubs = os.path.join(workdir, "moc")
    gen = os.path.join(workdir, "rep")
    os.makedirs(stubs, exist_ok=True)
    os.makedirs(gen, exist_ok=True)
    for source in sources:
        try:
            with open(os.path.join(ROOT, source), encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError:
            continue
        for name in MOC_INCLUDE.findall(text):
            open(os.path.join(stubs, name), "w").close()
    if repc:
        jobs = []
        interfaces = os.path.join(ROOT, "sdk", "interfaces")
        for name in sorted(os.listdir(interfaces)):
            if not name.endswith(".rep"):
                continue
            base = name[:-4]
            for kind in ("source", "replica"):
                jobs.append([repc, "-i", "rep", "-o", kind, os.path.join(interfaces, name),
                             os.path.join(gen, "rep_%s_%s.h" % (base, kind))])
        with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 2) as pool:
            list(pool.map(lambda cmd: subprocess.run(cmd, capture_output=True), jobs))
    return [stubs, gen]


_TARGET_DIRS = None


def target_include_dirs(source):
    """The folders a test's own target_include_directories adds (tests/CMakeLists.txt):
    tst_x.cpp -> the PRIVATE folders of target tst_x, ${PROJECT_SOURCE_DIR} read as the root."""
    global _TARGET_DIRS
    if _TARGET_DIRS is None:
        _TARGET_DIRS = {}
        for cm in ("tests/CMakeLists.txt",):
            try:
                text = open(os.path.join(ROOT, cm), encoding="utf-8").read()
            except OSError:
                continue
            for m in re.finditer(r"target_include_directories\(\s*(\S+)\s+(?:PRIVATE|PUBLIC)\s+([^)]*)\)", text):
                dirs = [d.replace("${PROJECT_SOURCE_DIR}", ROOT).replace("${CMAKE_CURRENT_SOURCE_DIR}", os.path.join(ROOT, "tests"))
                        for d in m.group(2).split()]
                _TARGET_DIRS.setdefault(m.group(1), []).extend(d for d in dirs if "$" not in d)
    name = os.path.splitext(os.path.basename(source))[0]
    return _TARGET_DIRS.get(name, []) if source.startswith("tests/") else []


def check_one(cxx, flags, extra_includes, source):
    path = os.path.join(ROOT, source)
    cmd = [cxx, "-std=c++20", "-fPIC", "-fsyntax-only", "-w", "-I", os.path.dirname(path)]
    for d in target_include_dirs(source):
        cmd += ["-I", d]
    for d in extra_includes:
        cmd += ["-I", d]
    for d in INCLUDE_DIRS:
        cmd += ["-I", os.path.join(ROOT, d)]
    cmd += flags + [path]
    out = subprocess.run(cmd, capture_output=True, text=True)
    if out.returncode == 0:
        return source, "ok", []
    errors = []
    windows = False
    for line in out.stderr.splitlines():
        m = ERROR_LINE.match(line)
        if not m:
            continue
        w = WINDOWS_HEADER.search(line)
        if w and (w.group(2) or w.group(1).lower() in WINDOWS_NAMES):
            windows = True
            continue
        where = os.path.abspath(m.group(1))
        if where.startswith(ROOT + os.sep):
            where = rel(where)
        errors.append("%s:%s: %s: %s" % (where, m.group(2), m.group(4), m.group(5)))
    if not errors and windows:
        return source, "windows", []
    if not errors:
        errors.append(source + ": the compiler failed without an error line (exit %d)" % out.returncode)
    return source, "error", errors


def run(sources, jobs, quiet=False):
    cxx = compiler()
    if not cxx:
        print("syntax-check: no g++ or clang++ found")
        return 2
    flags = qt_flags()
    if not flags:
        print("syntax-check: pkg-config gives no Qt 6 flags (install Qt 6 development files)")
        return 2
    flags = string_definitions() + flags
    repc = find_repc()
    if not repc and not quiet:
        print("syntax-check: NOTE no repc found - sources that include rep_*.h will fail")
    windows = windows_only_sources()
    todo = [s for s in sources if s not in windows]
    skipped = len(sources) - len(todo)
    errors = 0
    with tempfile.TemporaryDirectory(prefix="ushellnt-syntax-") as work:
        extra = prepare(work, todo, repc)
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            futures = [pool.submit(check_one, cxx, flags, extra, s) for s in todo]
            for future in concurrent.futures.as_completed(futures):
                source, verdict, lines = future.result()
                if verdict == "windows":
                    skipped += 1
                    if not quiet:
                        print("skipped (Windows only): " + source)
                elif verdict == "error":
                    errors += 1
                    for line in lines:
                        print(line)
    print("%d files: %d errors, %d skipped" % (len(sources), errors, skipped))
    return 1 if errors else 0


SELF_TESTS = [
    ("bad: one closing brace too many in a braced initializer", "bad_brace.cpp", r'''
#include <QJsonArray>
#include <QJsonObject>
QJsonArray places()
{
    return QJsonArray{
        QJsonObject{{"app", "a"}, {"screen", QJsonObject{{"name", "gone"}}}}}},
    };
}
''', "error"),
    ("bad: a std::unique_ptr given to a helper that takes QObject *", "bad_holder.cpp", r'''
#include <QObject>
#include <memory>
namespace Helper {
template<class T>
T findChild(QObject *root, const char *name) { return root->findChild<T>(name); }
}
QObject *lookup()
{
    std::unique_ptr<QObject> window(new QObject);
    return Helper::findChild<QObject *>(window, "pop");
}
''', "error"),
    ("good: Qt, a .moc include and a braced list outside a macro", "good.cpp", r'''
#include <QObject>
#include <QTest>
#include <QVariantMap>
class Good : public QObject
{
    Q_OBJECT
private slots:
    void click()
    {
        const QVariant rightClick = QVariantMap{{"button", 2}};
        QVERIFY(rightClick.isValid());
    }
};
#include "good.moc"
''', "ok"),
]


def self_test():
    cxx = compiler()
    flags = qt_flags()
    if not cxx or not flags:
        print("skip  self-test: no compiler or no Qt 6 flags")
        return 0
    failed = 0
    with tempfile.TemporaryDirectory(prefix="ushellnt-syntax-test-") as tmp:
        stubs = os.path.join(tmp, "moc")
        os.makedirs(stubs)
        open(os.path.join(stubs, "good.moc"), "w").close()
        for title, name, body, want in SELF_TESTS:
            path = os.path.join(tmp, name)
            with open(path, "w", encoding="utf-8") as f:
                f.write(body.lstrip("\n"))
            _, verdict, lines = check_one(cxx, flags, [stubs], path)
            ok = verdict == want
            print(("ok    " if ok else "FAIL  ") + title)
            if not ok:
                print("        %s, %s expected" % (verdict, want))
                for line in lines[:5]:
                    print("        " + line)
            failed += not ok
    print("self-test: " + ("every case as expected" if not failed else "%d case(s) failed" % failed))
    return 1 if failed else 0


def main(argv):
    args = list(argv[1:])
    if "--self-test" in args:
        return self_test()
    if "-h" in args or "--help" in args:
        print(__doc__.strip())
        return 0
    jobs = max(1, (os.cpu_count() or 2))
    rev = None
    files = []
    while args:
        a = args.pop(0)
        if a == "--jobs" and args:
            jobs = max(1, int(args.pop(0)))
        elif a == "--changed-since" and args:
            rev = args.pop(0)
        elif a.startswith("-"):
            print("syntax-check: unknown option " + a)
            return 2
        else:
            files.append(rel(os.path.abspath(a)))
    if rev:
        files += changed_since(rev)
    sources = sorted(set(files)) if (files or rev) else all_sources()
    if not sources:
        print("0 files: 0 errors, 0 skipped")
        return 0
    return run(sources, jobs)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
