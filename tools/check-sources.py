#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Static checks of the C++ sources for what moc and MSVC trip over - no build.

What it finds (ERROR fails the run, WARN and NOTE only report):
  ERROR  a raw string literal in a file moc reads (Q_OBJECT, Q_GADGET,
         Q_NAMESPACE): Qt 6.8's moc misreads them - a "slots" inside one gave
         "Missing access specifier", others left the class without its
         meta-object (LNK2001 on metaObject / qt_metacast / qt_metacall)
  ERROR  a raw string R"(...)" that ends early at an inner )" - what follows
         it is not C++ any more
  ERROR  the word slots or signals inside a raw string in a file moc reads;
  WARN   the same in a plain literal (moc copes, but split it: "sl" "ots")
  ERROR  a .cpp with a Q_OBJECT class that does not #include "<its name>.moc",
         or includes another file's .moc
  ERROR  a Q_OBJECT class declared inside a function (moc cannot reach it)
  NOTE   a Q_OBJECT class inside an anonymous namespace (Qt 6.8 moc copes)
  ERROR  the same test class name in two tests/*.cpp
  ERROR  a non-ASCII byte outside string literals and comments
  NOTE   QStringLiteral with non-ASCII text and no u"" (fine with /utf-8)
  NOTE   a test looking a QML object up by name with QObject::findChild /
         findChildren: on Qt 6.8.3 (the Windows build) a Repeater's or a
         view's delegates are child items, not QObject children, so it misses
         them where newer Qt finds them - use tests/testitems.h
         (TestItems::findChild, docs/testing.md); FindDirectChildrenOnly and
         lookups by type alone stay quiet
  ERROR  a newline inside an ordinary string literal (it ended early, or a
         quote is missing)
  ERROR  a string literal followed by what cannot follow one: a colon right
         after it with a quote or a name behind (JSON leaking out of a string
         that ended early), a backslash, or a name that is not a macro (the
         CMake ones, USHELLNT_*, PRI*, Q_*, QT_* or one #defined in the
         repo); the message says when the statement's parentheses do not
         balance either (run 7: tst_widgets' fonts key)
  ERROR  a Qt API newer than Qt 6.8 (QT_DENY below: the Windows build is
         on Qt 6.8.3, this machine's Qt may be newer and build it) outside
         an #if QT_VERSION >= QT_VERSION_CHECK(6, N, 0) that covers it
  ERROR  a tests/tst_*.cpp using QTRY_VERIFY / QTRY_COMPARE without a
         timeout that does not #include "testtime.h": on Qt 6.8 it waits 5 s
         whatever USHELLNT_TEST_SLOW says
  WARN   a test calling a member that the class declares only under
         private / protected (run 7: tst_windowlook called the private slot
         Osd::show) - best effort: the receiver's class is found from its
         declaration in the test or from the return type of the call before

The build wiring (only with no arguments: it reads the CMakeLists of the
whole repository):
  ERROR  a .cpp under core/, plugins/ or tests/ that no CMakeLists lists and
         no other file includes - never compiled, its symbols unresolved
  ERROR  a Q_OBJECT/Q_GADGET header that is included, but neither listed nor
         beside a compiled .cpp of its name: AUTOMOC skips it (LNK2001)
  ERROR  #include "x.h" found nowhere in the repository (not beside the file,
         not in a target_include_directories folder, not by that path at all);
  WARN   found only in another target's folder - the compiler may not see it
  ERROR  #include "rep_<name>_source.h" / "_replica.h" with no
         sdk/interfaces/<name>.rep for repc to make it from
  ERROR  a tests/tst_*.cpp no qt_add_executable builds, or built but run by
         no add_test
  ERROR  a .qml of a QML module that another file of the module uses by name
         ("Name {" or "Name.qml") but that is not in its QML_FILES
  ERROR  an add_test in a CMakeLists without
         cmake_language(DEFER CALL ushellnt_finish_tests): that test runs
         without the suite-wide environment (cmake/UShellNTTests.cmake) and
         may reach the real machine - docs/test-matrix.md, "Hermetic by
         default"; and add_tests while no cmake/*.cmake sets
         "USHELLNT_HERMETIC=1"
  ERROR  a test under tests/ that sets or removes USHELLNT_HERMETIC (qputenv,
         qunsetenv, a QProcessEnvironment's insert or remove)
  ERROR  find_package(Qt6 <version>) or qt_standard_project_setup(REQUIRES
         <version>) above 6.8: the Windows build has Qt 6.8.3
  ERROR  a .qml where one object sets the same signal handler twice (two
         Component.onCompleted): the engine refuses the whole file
  ERROR  a Shape in a .qml without preferredRendererType: Shape.CurveRenderer
         (jagged edges: the bars' windows are not multisampled)
  ERROR  a TapHandler for other buttons than the left one that does not
         leave touch screens out (acceptedDevices): Qt gives it a finger's
         taps too, so a tap opened the right click's menu
  WARN   a .qml that opens a popup straight from createObject
         (menu.createObject(x).popup() / .open()) when the component's
         object never destroys itself: every click leaves a Menu behind for
         the life of the shell - add onClosed: destroy() (or keep the result
         and destroy it)
  WARN   a MouseArea with onClicked or a TapHandler with onTapped in plugin
         QML whose object has no Accessible.role and takes no keys
         (activeFocusOnTab, Keys, focusPolicy) - a widget's root counts when
         the file has keyboardActivate(); right-button-only handlers and
         ones marked "// a11y: why" are left alone
  ERROR  (), {} or [] that do not pair up in a C++ file (comments, literals,
         #define lines and #else/#elif branches left out) - run 20's one "}"
         too many stopped moc
  ERROR  a comma inside braces or brackets, but in no parentheses of its
         own, in Q_ARG/QVERIFY/QCOMPARE/QTRY_*/Q_ASSERT/... - the
         preprocessor splits the argument there (run 20, C4002)
  ERROR  what moc refuses in a file it reads, when a moc is found
         (USHELLNT_MOC, /usr/lib/qt6/moc, qmake6 -query QT_HOST_LIBEXECS);
         a NOTE says so when none is
  Sources named through a CMake variable other than the source/project dir
  are not followed, so anything they would name is taken as unlisted only
  when nothing includes it either.

Usage: python3 -I tools/check-sources.py [files or folders...]
       python3 -I tools/check-sources.py --self-test
With no arguments it checks core/, plugins/, sdk/, tests/ and tools/.
--self-test runs the checks on built-in broken snippets (the run-6 and run-7
cases) and fails if any of them goes unreported.
"""
import bisect
import os
import re
import sys
import tempfile

ROOTS = ("core", "plugins", "sdk", "tests", "tools")
EXTS = (".cpp", ".h", ".hpp", ".cxx", ".cc")
MOC_MARK = re.compile(r"\b(Q_OBJECT|Q_GADGET|Q_NAMESPACE)\b")


def lex(text):
    """Yields (kind, start, end, extra) for comments, strings, chars and code
    runs. kind: 'comment', 'string', 'raw', 'char', 'code'. For 'raw', extra is
    the delimiter; for 'string' / 'raw', the literal's prefix is part of it."""
    i, n = 0, len(text)
    code_start = 0

    def flush(upto):
        nonlocal code_start
        if upto > code_start:
            yield ("code", code_start, upto, None)
        code_start = upto

    while i < n:
        c = text[i]
        if c == "/" and text.startswith("//", i):
            yield from flush(i)
            j = text.find("\n", i)
            j = n if j < 0 else j
            yield ("comment", i, j, None)
            i = code_start = j
            continue
        if c == "/" and text.startswith("/*", i):
            yield from flush(i)
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            yield ("comment", i, j, None)
            i = code_start = j
            continue
        if c == "#" and (i == 0 or text[text.rfind("\n", 0, i) + 1:i].strip() == ""):
            # #include <...> holds no literal to lex; keep the line as code
            # but skip <...> so a quote in a path cannot open a string.
            m = INCLUDE_ANGLE.match(text, i)
            if m:
                i = m.end()
                continue
        if c in "\"'":
            # A prefix (u8, u, U, L, R and their mixes) belongs to the literal.
            k = i
            while k > code_start and (text[k - 1].isalnum() or text[k - 1] == "_"):
                k -= 1
            prefix = text[k:i]
            if prefix and not re.fullmatch(r"(u8|u|U|L)?R?", prefix):
                prefix, k = "", i  # an identifier before a quote: not a prefix
            if c == '"' and prefix.endswith("R"):
                m = RAW_OPEN.match(text, i)
                if m:
                    delim = m.group(1)
                    close = ")" + delim + '"'
                    j = text.find(close, m.end())
                    j = n if j < 0 else j + len(close)
                    yield from flush(k)
                    yield ("raw", k, j, delim)
                    i = code_start = j
                    continue
            if c == "'" and i > 0 and text[i - 1].isalnum() and not prefix:
                i += 1  # a digit separator: 1'000
                continue
            j = (STRING_BODY if c == '"' else CHAR_BODY).match(text, i + 1).end()
            j = min(j + 1, n)
            yield from flush(k)
            yield ("string" if c == '"' else "char", k, j, prefix)
            i = code_start = j
            continue
        m = INTERESTING.search(text, i + 1)
        i = m.start() if m else n
    yield from flush(n)


INCLUDE_ANGLE = re.compile(r"#\s*include\s*<[^>\n]*>")
STRING_BODY = re.compile(r'(?:[^"\\\n]|\\.)*', re.S)
CHAR_BODY = re.compile(r"(?:[^'\\\n]|\\.)*", re.S)
NON_ASCII = re.compile(r"[^\x00-\x7f]")
# "cmd.exe" (or "cmd") as a program, then "/c" or "/k" as its next argument
# (QStringLiteral, u"", L"" or plain), or both in one string ("cmd /c ...").
# An escaped quote (\"cmd /c ...\" inside a test's JSON text) is data, not
# a program started.
CMD_SHELL = re.compile(r'(?<!\\)"cmd(?:\.exe)?"\s*\)?\s*,\s*(?:QStringLiteral\s*\(\s*)?(?:u|L)?"/[ckCK]"'
                       r'|(?<!\\)"cmd(?:\.exe)?\s+/[ckCK]\b')
INTERESTING = re.compile(r"[/#\"']")
RAW_OPEN = re.compile(r'"([^()\\\s]{0,16})\(')
_lines = []  # (text, newline offsets) of the last few texts asked about


def line_of(text, pos):
    for known, starts in _lines:
        if known is text:
            break
    else:
        starts = [m.start() for m in re.finditer("\n", text)]
        _lines.insert(0, (text, starts))
        del _lines[4:]
    return bisect.bisect_left(starts, pos) + 1


class Report:
    def __init__(self, quiet=False):
        self.errors = self.warns = self.notes = 0
        self.quiet = quiet
        self.lines = []

    def out(self, level, path, line, msg):
        self.lines.append((level, path, line, msg))
        if not self.quiet:
            print(f"{path}:{line}: {level}: {msg}")
        if level == "ERROR":
            self.errors += 1
        elif level == "WARN":
            self.warns += 1
        else:
            self.notes += 1


def code_only(text, tokens):
    """The text with comments and literals blanked (newlines kept)."""
    out = list(text)
    for kind, s, e, _ in tokens:
        if kind != "code":
            for p in range(s, e):
                if out[p] != "\n":
                    out[p] = " "
    return "".join(out)


def scopes_of_classes(code):
    """For each 'class X' / 'struct X' followed by '{' in code (literals blanked),
    the kinds of the scopes around it and its name and position."""
    found = []
    stack = []  # 'ns', 'anon', 'class', 'other'
    pending = None  # what the next '{' opens
    i, n = 0, len(code)
    tok = re.compile(r"\bnamespace\b\s*([A-Za-z_][\w:]*)?\s*(?=\{)|\b(class|struct|union|enum)\b\s+(?:\w+\s+)*?([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?(?=\{)|[{};]")
    for m in tok.finditer(code):
        t = m.group(0)
        if t == "{":
            stack.append(pending or "other")
            pending = None
        elif t == "}":
            if stack:
                stack.pop()
            pending = None
        elif t == ";":
            pending = None
        elif t.startswith("namespace"):
            pending = "ns" if m.group(1) else "anon"
        else:
            kind = m.group(2)
            pending = "class"
            if kind in ("class", "struct"):
                found.append((m.group(3), m.start(), list(stack)))
    return found


def check_file(path, rep, test_classes):
    try:
        raw = open(path, "rb").read()
    except OSError as e:
        rep.out("ERROR", path, 0, f"cannot read: {e}")
        return
    text = raw.decode("utf-8", errors="replace")
    if "\ufffd" in text and b"\xef\xbf\xbd" not in raw:
        rep.out("ERROR", path, 1, "not valid UTF-8")
    tokens = list(lex(text))
    code = code_only(text, tokens)
    moc = bool(MOC_MARK.search(code))

    for kind, s, e, extra in tokens:
        if kind in ("code", "comment", "char"):
            continue
        ln = line_of(text, s)
        if kind == "raw":
            if moc:
                rep.out("ERROR", path, ln, "raw string literal in a file moc reads - use a plain literal")
            # Right after a literal comes ")", ",", ";", space, ... - not a
            # backslash, "(" or a quote: then an inner )" ended it early.
            if extra == "" and text[e:e + 1] in ("\\", "(", '"', "'"):
                rep.out("ERROR", path, ln, 'raw string R"(...)" seems to end early at an inner )" - use a delimiter or a plain literal')
        if kind in ("string", "raw") and moc and re.search(r"\b(slots|signals)\b", text[s:e]):
            # In a raw string moc takes the word for Qt's keyword (run 6:
            # "Missing access specifier for slots"); in a plain literal it
            # reads it right (shell.cpp builds with them) - split it anyway.
            level = "ERROR" if kind == "raw" else "WARN"
            rep.out(level, path, ln, 'the word slots/signals in a string in a file moc reads - split it ("sl" "ots")')
        if kind == "string" and NON_ASCII.search(text, s, e):
            before = text[max(0, s - 20):s]
            if re.search(r"QStringLiteral\s*\(\s*$", before) and not (extra or "").startswith("u"):
                rep.out("NOTE", path, ln, 'QStringLiteral with non-ASCII text and no u"" (fine with /utf-8)')

    check_literals(path, text, tokens, code, rep)
    check_qt_versions(path, text, code, rep)
    check_test_lookups(path, text, code, rep)
    check_brackets(path, code, rep)  # run 20: one } too many stopped moc
    check_macro_braces(path, code, rep)  # run 20: a braced list split by Q_ARG

    # Programs started through cmd.exe /c (or /k): cmd reads & | < > ^ in
    # any argument as its own, so a file, host or app name runs commands.
    # Start the program itself with its arguments as a list.
    for m in CMD_SHELL.finditer(text):
        rep.out("ERROR", path, line_of(text, m.start()),
                "a program started through cmd.exe /c - cmd runs & | < > in its arguments; start the program itself")

    # Non-ASCII outside literals and comments.
    for m in re.finditer(r"[^\x00-\x7f]", code):
        rep.out("ERROR", path, line_of(code, m.start()), f"non-ASCII character U+{ord(m.group(0)):04X} outside a string or comment")
        break

    # Q_OBJECT classes: .moc include, scope, test names.
    if path.endswith(".cpp") and re.search(r"\bQ_OBJECT\b", code):
        stem = os.path.splitext(os.path.basename(path))[0]
        includes = re.findall(r'#\s*include\s*"([^"]+)\.moc"', text)
        if stem not in includes:
            rep.out("ERROR", path, 1, f'a Q_OBJECT class in a .cpp without #include "{stem}.moc"')
        for other in includes:
            if other != stem:
                rep.out("ERROR", path, 1, f'#include "{other}.moc" names another file (this one is {stem})')
        q_objects = [m.start() for m in re.finditer(r"\bQ_OBJECT\b", code)]
        classes = scopes_of_classes(code)
        for q in q_objects:
            owner = None
            for name, pos, stack in classes:
                if pos < q:
                    owner = (name, pos, stack)
            if not owner:
                continue
            name, pos, stack = owner
            if "other" in stack:
                rep.out("ERROR", path, line_of(code, pos), f"Q_OBJECT class {name} inside a function or block - moc cannot reach it")
            elif "anon" in stack:
                rep.out("NOTE", path, line_of(code, pos), f"Q_OBJECT class {name} inside an anonymous namespace (Qt 6.8 moc copes)")
            norm = path.replace("\\", "/")
            if "/tests/" in "/" + norm and os.path.basename(norm).startswith("tst_") and not stack:
                test_classes.setdefault(name, []).append((path, line_of(code, pos)))


# --- QML lookups in tests that Qt 6.8 does not see through -------------------
# QObject::findChild walks QObject children only. On Qt 6.8.3, the Windows
# build's Qt, the delegates of a Repeater, ListView, GridView, Instantiator or
# Loader are child items of their parent item but not QObject children of what
# the lookup starts from; newer Qt (this machine) finds some, so the test
# passes here and fails in the VM (runs 18 and 19). tests/testitems.h walks
# both trees.
TEST_LOOKUP = re.compile(r"(->|\.)\s*findChild(ren)?\s*<[^;{}]*?>\s*\(")


def check_test_lookups(path, text, code, rep):
    if not os.path.basename(path).startswith("tst_") or not path.endswith(".cpp"):
        return
    for m in TEST_LOOKUP.finditer(code):
        depth, j = 1, m.end()
        while j < len(code) and depth:
            depth += {"(": 1, ")": -1}.get(code[j], 0)
            j += 1
        args = text[m.end():j - 1]
        if not args.strip() or "FindDirectChildrenOnly" in args:
            continue  # by type alone (a QTimer of a C++ object), or one level on purpose
        rep.out("NOTE", path, line_of(code, m.start()),
                "findChild by name in a test: Qt 6.8 misses delegates - TestItems::findChild (tests/testitems.h)")


# --- Qt APIs newer than the Qt the Windows build has ----------------------------
# The Store and GitHub builds are made with Qt 6.8.3 (tools/winvm); this
# machine may have a newer Qt, which builds what 6.8 refuses. Each entry: a
# pattern of the code (comments and literals blanked), the Qt version that
# brought it, and what to use on 6.8. Kept by hand from the Qt docs' "\since"
# - checked against the 6.12 headers; Qt 6.8 or older APIs (setColorScheme,
# QThread::isCurrentThread, QAccessibleAnnouncementEvent,
# QNativeInterface::QWindowsScreen 6.7, QRemoteObjectHost::
# setLocalServerOptions 6.7) are fine and not listed.
QT_BUILD_VERSION = (6, 8)
QT_DENY = [
    (r"\bQRangeModel(?:Adapter)?\b", (6, 10), "a QAbstractListModel subclass"),
    (r"\bQAccessibilityHints\b", (6, 10), "on Windows SystemParametersInfo(SPI_GETHIGHCONTRAST) (systemprefs.cpp)"),
    (r"\bContrastPreference\b", (6, 10), "on Windows SystemParametersInfo(SPI_GETHIGHCONTRAST) (systemprefs.cpp)"),
    (r"\bstyleHints\s*\(\s*\)\s*->\s*accessibility\b", (6, 10), "on Windows SystemParametersInfo(SPI_GETHIGHCONTRAST)"),
    (r"\b(?:begin|end)FilterChange\b", (6, 10), "invalidateFilter()"),
    (r"\bdefaultTryTimeout\b", (6, 9), "a timeout of its own: QTRY_*_WITH_TIMEOUT(..., TestTime::ms(n))"),
    (r"\bQ_STATIC_LOGGING_CATEGORY\b", (6, 9), "Q_LOGGING_CATEGORY (in an anonymous namespace)"),
    (r"\bsafeAreaMargins(?:Changed)?\b", (6, 9), "QScreen::availableGeometry()"),
    (r"\bQPainterStateGuard\b", (6, 9), "QPainter::save() and restore()"),
]
QT_DENY_RE = [(re.compile(pat), since, use) for pat, since, use in QT_DENY]
PP_LINE = re.compile(r"^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|else|endif)\b(.*)$", re.M)
QT_AT_LEAST = re.compile(r"QT_VERSION\s*>=\s*QT_VERSION_CHECK\s*\(\s*(\d+)\s*,\s*(\d+)")
QT_BELOW = re.compile(r"QT_VERSION\s*<\s*QT_VERSION_CHECK\s*\(\s*(\d+)\s*,\s*(\d+)")
QTRY_BARE = re.compile(r"\bQTRY_(?:VERIFY2?|COMPARE(?:_EQ|_NE|_LT|_LE|_GT|_GE)?)\s*\(")


def qt_guards(code):
    """For each preprocessor region of code: (start, end, Qt version it needs
    at least) - from #if QT_VERSION >= QT_VERSION_CHECK(a, b, c), or the #else
    of an #if QT_VERSION < QT_VERSION_CHECK(a, b, c)."""
    out, stack = [], []  # stack: [start, version or None, below-version or None]
    for m in PP_LINE.finditer(code):
        word, cond = m.group(1), m.group(2)
        if word in ("if", "ifdef", "ifndef"):
            at, below = QT_AT_LEAST.search(cond), QT_BELOW.search(cond)
            need = (int(at.group(1)), int(at.group(2))) if at and word == "if" else None
            low = (int(below.group(1)), int(below.group(2))) if below and word == "if" else None
            stack.append([m.end(), need, low])
        elif not stack:
            continue
        elif word in ("elif", "else"):
            start, need, low = stack[-1]
            if need:
                out.append((start, m.start(), need))
            stack[-1] = [m.end(), low if word == "else" else None, None]
        else:  # endif
            start, need, _ = stack.pop()
            if need:
                out.append((start, m.start(), need))
    return out


def check_qt_versions(path, text, code, rep):
    guards = None
    for rx, since, use in QT_DENY_RE:
        if since <= QT_BUILD_VERSION:
            continue
        for m in rx.finditer(code):
            if guards is None:
                guards = qt_guards(code)
            if any(s <= m.start() < e and need >= since for s, e, need in guards):
                continue
            v = f"{since[0]}.{since[1]}"
            rep.out("ERROR", path, line_of(code, m.start()),
                    f"{m.group(0)} is Qt {v} - not in Qt 6.8.3, which the Windows build has: use {use}, "
                    f"or #if QT_VERSION >= QT_VERSION_CHECK({since[0]}, {since[1]}, 0) with a fallback")
    name = os.path.basename(path)
    if name.startswith("tst_") and name.endswith(".cpp") and not re.search(r'#\s*include\s*"testtime\.h"', text):
        m = QTRY_BARE.search(code)
        if m:
            rep.out("ERROR", path, line_of(code, m.start()),
                    f'{m.group(0).rstrip("( ")} without a timeout and no #include "testtime.h": on Qt 6.8 it '
                    "waits 5 s whatever USHELLNT_TEST_SLOW says - include it (tests/testtime.h)")


# --- literals that ended early ------------------------------------------------

# Names a literal may be followed by: macros that expand to literals.
KNOWN_MACROS = re.compile(r"^(TEST_SOURCE|USHELLNT_\w+|PRI\w+|SCN\w+|Q_\w+|QT_\w+|__\w+__|FILE|IID)$")
DEFINES = set()  # filled before the checks: every #define NAME in the repo
STRING_PREFIX = re.compile(r"^(u8|u|U|L)?R?$")


def statement_around(code, pos):
    """The statement of code (literals blanked) holding pos: from the last
    ; { } before it to the next ; after it."""
    start = max(code.rfind(";", 0, pos), code.rfind("{", 0, pos), code.rfind("}", 0, pos)) + 1
    end = code.find(";", pos)
    return code[start:(len(code) if end < 0 else end)]


def unbalanced_note(code, pos):
    st = statement_around(code, pos)
    depth = st.count("(") - st.count(")")
    return f" (and the statement's parentheses are off by {depth})" if depth else ""


def check_literals(path, text, tokens, code, rep):
    """Literals that ended early: a newline inside one, or what follows one
    is not C++ (JSON, a backslash, a stray name)."""
    for kind, s, e, extra in tokens:
        if kind not in ("string", "raw"):
            continue
        ln = line_of(text, s)
        line_start = text.rfind("\n", 0, s) + 1
        before = text[line_start:s]
        directive = re.match(r"\s*#\s*(\w+)", before)
        if kind == "string":
            body = text[s + len(extra or ""):e]
            if len(body) < 2 or not body.endswith('"'):
                if not (directive and directive.group(1) in ("error", "warning", "pragma")):
                    rep.out("ERROR", path, ln, "newline inside a string literal - it ended early or a quote is missing"
                            + unbalanced_note(code, s))
                continue
        if re.search(r"\b(extern|operator|asm|__asm)\s*$", before):
            continue
        after = text[e:e + 80].split("\n", 1)[0]
        problem = None
        if re.match(r":[ \t]*(\"|[A-Za-z_])", after):
            problem = "a colon right after it with a value behind - JSON outside a string, so a literal before it ended early"
        elif after.startswith("\\"):
            problem = "a backslash right after it - the literal ended early"
        else:
            m = re.match(r"([ \t]*)([A-Za-z_]\w*)", after)
            if m:
                name, rest = m.group(2), after[m.end():]
                if not m.group(1) and name.startswith("_"):
                    pass  # a user-defined literal: "x"_s
                elif STRING_PREFIX.match(name) and rest.startswith('"'):
                    pass  # the next literal's prefix: "a" u"b"
                elif KNOWN_MACROS.match(name) or name in DEFINES:
                    pass
                elif directive and directive.group(1) in ("include", "pragma", "error", "warning", "line"):
                    pass
                else:
                    problem = f"the name {name} right after it - not a macro, so the literal ended early"
        if problem:
            rep.out("ERROR", path, ln, f"string literal followed by {problem}" + unbalanced_note(code, s))


def collect_defines(paths):
    for path in paths:
        try:
            text = open(path, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        DEFINES.update(re.findall(r"^\s*#\s*define\s+([A-Za-z_]\w*)", text, re.M))


# --- private members called from tests ----------------------------------------

ACCESS_LABEL = re.compile(r"^\s*(?:(public|protected|private)(?:\s+(?:Q_SLOTS|slots))?|(signals|Q_SIGNALS))\s*:$")
DECL_SKIP = {"Q_PROPERTY", "Q_ENUM", "Q_ENUMS", "Q_FLAG", "Q_DECLARE_FLAGS", "Q_DISABLE_COPY", "Q_DISABLE_COPY_MOVE",
             "Q_CLASSINFO", "Q_INTERFACES", "Q_PLUGIN_METADATA", "if", "for", "while", "switch", "return", "sizeof",
             "decltype", "alignas", "static_assert", "noexcept", "operator"}
TYPE_WORDS = {"static", "virtual", "inline", "explicit", "constexpr", "const", "friend", "Q_INVOKABLE", "Q_SLOT",
              "Q_SIGNAL", "Q_REQUIRED_RESULT", "unsigned", "signed", "volatile", "mutable", "struct", "class",
              "typename", "override", "final"}
MACRO_RUN = re.compile(r"^\s*(?:(?!Q_SIGNALS\b)[A-Z][A-Z0-9_]*\s*(?:\((?:[^()]|\([^()]*\))*\))?\s*)+")
HOLDERS = ("QPointer", "QSharedPointer", "unique_ptr", "shared_ptr", "QScopedPointer")


class ClassInfo:
    def __init__(self, name, where):
        self.name = name
        self.where = where  # (path, line) of the class head
        self.members = {}   # member function name -> set of access words
        self.lines = {}     # member function name -> line of a non-public declaration
        self.friends = set()


def matching_brace(code, open_pos):
    depth = 0
    for i in range(open_pos, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(code)


def parse_classes(path, text, classes, returns):
    """Fills classes (name -> ClassInfo) and returns (member function name ->
    the class names it returns) from one header."""
    code = code_only(text, list(lex(text)))
    head = re.compile(r"\b(class|struct)\s+(?:[A-Z_][A-Z0-9_]*\s+)*([A-Za-z_]\w*)\s*(?:final\s*)?(?::(?!:)[^;{()]*)?\{")
    for m in head.finditer(code):
        if re.search(r"\benum\s*$", code[max(0, m.start() - 40):m.start()]):
            continue
        name = m.group(2)
        open_pos = m.end() - 1
        close = matching_brace(code, open_pos)
        info = classes.setdefault(name, ClassInfo(name, (path, line_of(code, m.start()))))
        access = "private" if m.group(1) == "class" else "public"
        depth, buf_start = 0, open_pos + 1
        for i in range(open_pos + 1, close):
            c = code[i]
            if depth:
                if c == "{":
                    depth += 1
                elif c == "}":
                    depth -= 1
                    if not depth:
                        buf_start = i + 1
                continue
            if c in ";{":
                record_decl(info, code, buf_start, i, access, returns)
                buf_start = i + 1
                depth = 1 if c == "{" else 0
            elif c == ":" and code[i - 1:i] != ":" and code[i + 1:i + 2] != ":":
                # Q_OBJECT, Q_PROPERTY(...), QML_ELEMENT end with no ";".
                label = MACRO_RUN.sub("", code[buf_start:i + 1])
                lm = ACCESS_LABEL.match(label)
                if lm:
                    access = "public" if lm.group(2) else lm.group(1)
                    buf_start = i + 1


def record_decl(info, code, start, end, access, returns):
    decl = code[start:end]
    d = " ".join(decl.split())
    fm = re.match(r"friend\s+(?:class|struct)\s+(\w+)", d)
    if fm:
        info.friends.add(fm.group(1))
        return
    p = d.find("(")
    if p < 0:
        return
    head = d[:p].rstrip()
    nm = re.search(r"(~?[A-Za-z_]\w*)$", head)
    if not nm:
        return
    name = nm.group(1)
    if name in DECL_SKIP or name.startswith("~") or name == info.name or name.isupper():
        return
    info.members.setdefault(name, set()).add(access)
    if access != "public" and name not in info.lines:
        info.lines[name] = line_of(code, start + len(decl) - len(decl.lstrip()))
    rtype = re.sub(r"\[\[[^\]]*\]\]", " ", head[:nm.start()])
    holder = re.search(r"\b(?:std::)?(?:" + "|".join(HOLDERS) + r")\s*<\s*([\w:]+)", rtype)
    words = [w for w in re.findall(r"[A-Za-z_][\w:]*", rtype) if w not in TYPE_WORDS]
    if holder:
        returns.setdefault(name, set()).add(holder.group(1).split("::")[-1])
    elif words and "<" not in rtype:
        returns.setdefault(name, set()).add(words[-1].split("::")[-1])


CASTS = r"\b(?:qobject_cast|static_cast|dynamic_cast|reinterpret_cast|findChild)\s*<\s*([\w:]+)\s*\*?\s*>"


def receiver_type(code, pos, returns):
    """The class of the expression that ends right before pos (the -> or .):
    a call (its return type, or the type of a cast) or a variable (its
    declaration in this file)."""
    j = pos
    while j > 0 and code[j - 1] in " \t\n":
        j -= 1
    if j > 0 and code[j - 1] == ")":
        depth, k = 0, j - 1
        while k >= max(0, j - 2000):
            if code[k] == ")":
                depth += 1
            elif code[k] == "(":
                depth -= 1
                if depth == 0:
                    break
            k -= 1
        cast = re.search(CASTS + r"\s*$", code[max(0, k - 200):k])
        if cast:
            return cast.group(1).split("::")[-1]
        m = re.search(r"([A-Za-z_]\w*)\s*$", code[max(0, k - 200):k])
        if not m:
            return None
        kinds = returns.get(m.group(1), set())
        return next(iter(kinds)) if len(kinds) == 1 else None
    m = re.search(r"\b([A-Za-z_]\w*)$", code[max(0, j - 200):j])
    if not m or m.group(1) == "this":
        return None
    var = m.group(1)
    best = None
    for start, typ in declarations(code, var):
        if start <= pos or best is None:
            best = typ
    return best


_declared = {}  # (id of the code, name) -> [(position, class)]


def declarations(code, var):
    """Where var is declared in code, with the class of each declaration."""
    key = (id(code), var)
    if key in _declared and _declared[key][0] is code:
        return _declared[key][1]
    found = []
    # Each place the name is followed by what follows a declared name; the
    # type is then right before it.
    for use in re.finditer(r"\b" + re.escape(var) + r"\b\s*(=|;|\(|\{|,|\)|:(?!:))", code):
        window = code[max(0, use.start() - 160):use.start()]
        dm = DECL_BEFORE.search(window)
        if not dm or (dm.start() > 0 and window[dm.start() - 1] in ".>"):
            continue
        typ = dm.group(1)
        if typ in ("return", "delete", "else", "case", "goto", "throw", "new", "co_return", "const", "unsigned"):
            continue
        if dm.group(2):
            if typ.split("::")[-1] not in HOLDERS:
                continue
            typ = dm.group(3)
        if typ == "auto":
            semi = code.find(";", use.end())
            rhs = code[use.end():semi if semi >= 0 else len(code)]
            am = re.search(CASTS + r"|\bnew\s+([\w:]+)", rhs)
            if not am:
                continue
            typ = am.group(1) or am.group(2)
        found.append((use.start(), typ.split("::")[-1]))
    _declared[key] = (code, found)
    return found


DECL_BEFORE = re.compile(r"([A-Za-z_][\w:]*)\s*(<\s*([\w:]+)\s*\*?\s*>)?(?:\s+const)?(?:\s*[*&]+\s*|\s+)$")


def check_test_access(path, text, classes, returns, rep):
    code = code_only(text, list(lex(text)))
    own = set(re.findall(r"\b(?:class|struct)\s+(\w+)", code))
    hidden = {n for info in classes.values() for n, acc in info.members.items() if acc != {"public"}}
    for m in re.finditer(r"(->|\.)\s*([A-Za-z_]\w*)\s*\(", code):
        name = m.group(2)
        if name not in hidden:
            continue  # public wherever it is declared: nothing to look up
        typ = receiver_type(code, m.start(), returns)
        info = classes.get(typ) if typ else None
        if not info or name not in info.members:
            continue
        if "public" in info.members[name] or info.friends & own:
            continue
        where = f"{info.where[0]}:{info.lines.get(name, info.where[1])}"
        rep.out("WARN", path, line_of(code, m.start()),
                f"{typ}::{name} is {'/'.join(sorted(info.members[name]))} ({where})"
                " - reach a slot with QMetaObject::invokeMethod, or make it public")


def load_classes(paths):
    classes, returns = {}, {}
    for path in paths:
        try:
            text = open(path, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        parse_classes(path, text, classes, returns)
    return classes, returns


def files_from(args):
    if not args:
        here = os.path.dirname(os.path.abspath(__file__))
        repo = os.path.dirname(here)
        args = [os.path.join(repo, r) for r in ROOTS]
    for a in args:
        if os.path.isfile(a):
            yield a
            continue
        for root, dirs, files in os.walk(a):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
            for f in sorted(files):
                if f.endswith(EXTS):
                    yield os.path.join(root, f)


def repo_root():
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main(argv):
    if argv[1:2] == ["--self-test"]:
        return self_test()
    rep = Report()
    test_classes = {}
    count = 0
    repo = repo_root()
    paths = list(files_from(argv[1:]))
    everything = list(files_from([])) if argv[1:] else paths
    collect_defines(everything)
    headers = [p for p in everything if p.endswith((".h", ".hpp"))
               and os.path.relpath(p, repo).replace(os.sep, "/").split("/")[0] in ("core", "plugins", "sdk")]
    classes, returns = load_classes(headers)
    for path in paths:
        count += 1
        rel = os.path.relpath(path)
        shown = path if rel.startswith("..") else rel
        check_file(shown, rep, test_classes)
        norm = os.path.relpath(path, repo).replace(os.sep, "/")
        if norm.startswith("tests/") and norm.endswith(".cpp"):
            text = open(path, encoding="utf-8", errors="replace").read()
            check_test_access(shown, text, classes, returns, rep)
    for name, where in sorted(test_classes.items()):
        if len(where) > 1:
            for path, ln in where:
                rep.out("ERROR", path, ln, f"test class {name} also in " + ", ".join(p for p, _ in where if p != path))
    check_moc([p for p in paths if p.endswith(EXTS)], repo, rep)
    if not argv[1:]:  # the whole repository: what CMake builds of it too
        check_build(repo, rep)
        msix_manifest().check(repo, rep.out)  # and the Store package's manifest
    print(f"{count} files: {rep.errors} errors, {rep.warns} warnings, {rep.notes} notes")
    return 1 if rep.errors else 0


# --- the build wiring: what CMake compiles --------------------------------------
# The sources the CMakeLists name, the tests they add, the interfaces repc
# reads, the QML files a module carries and the folders headers are found in -
# a file forgotten there is a build error an hour into a Windows build.
CMAKE_SOURCE_CMDS = {"qt_add_library", "qt_add_executable", "qt_add_plugin", "add_library",
                     "add_executable", "target_sources", "qt_add_qml_module", "qt6_add_qml_module"}
CMAKE_KEYWORDS = {"STATIC", "SHARED", "MODULE", "INTERFACE", "OBJECT", "PRIVATE", "PUBLIC",
                  "SOURCES", "QML_FILES", "RESOURCES", "URI", "VERSION", "OUTPUT_DIRECTORY",
                  "MANUAL_FINALIZATION", "WIN32", "MACOSX_BUNDLE", "EXCLUDE_FROM_ALL", "IMPORTS",
                  "DEPENDENCIES", "NO_PLUGIN", "PLUGIN_TARGET", "CLASS_NAME", "RESOURCE_PREFIX"}
SOURCE_EXTS = EXTS + (".qml", ".rep", ".js", ".mjs")
CMAKE_CALL = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*\(")


def cmake_commands(text):
    """(command, [arguments], line) of a CMakeLists - comments and quotes understood."""
    out, i, n = [], 0, len(text)
    while i < n:
        if text[i] == "#":
            j = text.find("\n", i)
            i = n if j < 0 else j
            continue
        m = CMAKE_CALL.match(text, i)
        if not m or (i and (text[i - 1].isalnum() or text[i - 1] == "_")):
            i += 1
            continue
        name, j, depth, args, cur, quoted = m.group(1), m.end(), 1, [], "", False
        while j < n and depth:
            ch = text[j]
            if quoted:
                if ch == "\\" and j + 1 < n:
                    cur += text[j:j + 2]
                    j += 2
                    continue
                if ch == '"':
                    quoted = False
                else:
                    cur += ch
            elif ch == '"':
                quoted = True
            elif ch == "#":
                k = text.find("\n", j)
                j = n if k < 0 else k
                continue
            elif ch == "(":
                depth += 1
                cur += ch
            elif ch == ")":
                depth -= 1
                if depth:
                    cur += ch
            elif ch.isspace():
                if cur:
                    args.append(cur)
                cur = ""
            else:
                cur += ch
            j += 1
        if cur:
            args.append(cur)
        out.append((name.lower(), args, text.count("\n", 0, i) + 1))
        i = j
    return out


def cmake_path(arg, here, root):
    if "$" in arg:
        arg = (arg.replace("${CMAKE_CURRENT_SOURCE_DIR}", here)
                  .replace("${PROJECT_SOURCE_DIR}", root)
                  .replace("${CMAKE_SOURCE_DIR}", root))
        if "$" in arg:
            return None
    return os.path.normpath(arg if os.path.isabs(arg) else os.path.join(here, arg))


INCLUDE_LINE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.M)
REP_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"rep_(\w+?)_(?:source|replica)\.h"', re.M)
GENERATED = ("rep_", "ui_", "moc_", "qrc_")


def read_cmake(root):
    """What the CMakeLists of root say: listed files, QML_FILES, include
    folders, the test executables and the targets add_test runs."""
    w = {"listed": set(), "qml": set(), "inc": {os.path.join(root, "sdk", "include")},
         "tests": {}, "run": set(), "dirs": [], "add_test": [], "finished": set(), "hermetic": False}
    scripts = []
    for top in ("core", "plugins", "sdk", "tests"):
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
            if "CMakeLists.txt" in files:
                w["dirs"].append(dirpath)
                scripts.append((os.path.join(dirpath, "CMakeLists.txt"), dirpath))
    helpers = os.path.join(root, "cmake")  # functions such as ushellnt_finish_tests
    if os.path.isdir(helpers):
        scripts += [(os.path.join(helpers, f), helpers) for f in sorted(os.listdir(helpers)) if f.endswith(".cmake")]
    for script, dirpath in scripts:
            text = open(script, encoding="utf-8", errors="replace").read()
            if script.startswith(helpers + os.sep) and '"USHELLNT_HERMETIC=1"' in text:
                w["hermetic"] = True
            for name, args, line in cmake_commands(text):
                if name == "cmake_language" and args[:3] == ["DEFER", "CALL", "ushellnt_finish_tests"]:
                    w["finished"].add(script)
                elif name == "add_test":
                    w["add_test"].append((script, line, args[1] if args[:1] == ["NAME"] and len(args) > 1 else "?"))
                if name in CMAKE_SOURCE_CMDS:
                    section = None
                    for a in args[1:]:
                        if a in CMAKE_KEYWORDS:
                            section = a
                            continue
                        path = cmake_path(a, dirpath, root) if a.endswith(SOURCE_EXTS) else None
                        if not path:
                            continue
                        w["listed"].add(path)
                        if section == "QML_FILES":
                            w["qml"].add(path)
                        if name in ("qt_add_executable", "add_executable") and \
                                os.path.basename(a).startswith("tst_") and a.endswith(".cpp"):
                            w["tests"][path] = args[0]
                elif name == "target_include_directories":
                    for a in args[1:]:
                        if a not in CMAKE_KEYWORDS and "BINARY_DIR" not in a:
                            path = cmake_path(a, dirpath, root)
                            if path:
                                w["inc"].add(path)
                elif name == "add_test" and "COMMAND" in args:
                    k = args.index("COMMAND")
                    if k + 1 < len(args):
                        w["run"].add(args[k + 1])
    return w


def check_cmake_qt(root, rep):
    """find_package(Qt6 <v>) and qt_standard_project_setup(REQUIRES <v>) no
    higher than the Qt the Windows build has."""
    scripts = [os.path.join(root, "CMakeLists.txt")]
    for top in ("core", "plugins", "sdk", "tests", "cmake"):
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
            scripts += [os.path.join(dirpath, f) for f in sorted(files) if f == "CMakeLists.txt" or f.endswith(".cmake")]
    for script in scripts:
        if not os.path.isfile(script):
            continue
        text = open(script, encoding="utf-8", errors="replace").read()
        for name, args, line in cmake_commands(text):
            wanted = None
            if name == "find_package" and args[:1] == ["Qt6"] and len(args) > 1:
                wanted = args[1]
            elif name == "qt_standard_project_setup" and "REQUIRES" in args:
                k = args.index("REQUIRES")
                wanted = args[k + 1] if k + 1 < len(args) else None
            m = re.match(r"^(\d+)\.(\d+)", wanted or "")
            if m and (int(m.group(1)), int(m.group(2))) > QT_BUILD_VERSION:
                rep.out("ERROR", os.path.relpath(script, root).replace(os.sep, "/"), line,
                        f"{name} asks for Qt {wanted} - the Windows build has Qt 6.8.3")


HERMETIC_CHANGED = re.compile(r'\b(?:qputenv|qunsetenv|insert|remove)\s*\(\s*(?:QStringLiteral\s*\(\s*|u)?"USHELLNT_HERMETIC"')


def check_build(root, rep):
    """Everything the build needs, listed in the CMakeLists under root."""
    w = read_cmake(root)
    sources = []
    for top in ("core", "plugins", "tests"):
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
            sources += [os.path.join(dirpath, f) for f in sorted(files) if f.endswith(EXTS)]
    texts = {p: open(p, encoding="utf-8", errors="replace").read() for p in sources}
    by_name = {}
    for p in sources:
        by_name.setdefault(os.path.basename(p), []).append(p)

    def rel(p):
        return os.path.relpath(p, root).replace(os.sep, "/")

    def home(path):
        d = os.path.dirname(path)
        while d.startswith(root) and d != root:
            if d in w["dirs"]:
                return d
            d = os.path.dirname(d)
        return None

    check_cmake_qt(root, rep)

    included = set()
    for p, text in texts.items():
        here = os.path.dirname(p)
        for m in INCLUDE_LINE.finditer(text):
            name = m.group(1)
            base = os.path.basename(name)
            if base.endswith(".moc") or base.startswith(GENERATED):
                continue
            cands = [os.path.normpath(os.path.join(d, name)) for d in [here] + sorted(w["inc"])]
            hit = [c for c in cands if os.path.isfile(c)]
            if hit:
                included.update(hit)
                continue
            ln = text.count("\n", 0, m.start()) + 1
            elsewhere = [q for q in by_name.get(base, []) if q.replace(os.sep, "/").endswith("/" + name)]
            if not elsewhere:
                rep.out("ERROR", rel(p), ln, f'#include "{name}": no such file in the repository')
                continue
            included.update(elsewhere)
            if not any(home(q) == home(p) for q in elsewhere):
                rep.out("WARN", rel(p), ln, f'#include "{name}" is only at {rel(elsewhere[0])}, '
                        "not beside it or in a listed include directory")
        for m in REP_INCLUDE.finditer(text):
            if not os.path.isfile(os.path.join(root, "sdk", "interfaces", m.group(1) + ".rep")):
                rep.out("ERROR", rel(p), text.count("\n", 0, m.start()) + 1,
                        f"rep_{m.group(1)}: sdk/interfaces/{m.group(1)}.rep does not exist")

    for p in sources:
        h = home(p)
        if not h or h == os.path.join(root, "plugins"):
            continue
        if p.endswith((".h", ".hpp")):
            if p in w["listed"] or os.path.splitext(p)[0] + ".cpp" in w["listed"]:
                continue
            if p in included and MOC_MARK.search(code_only(texts[p], lex(texts[p]))):
                rep.out("ERROR", rel(p), 1, "a Q_OBJECT/Q_GADGET header no target lists, beside no compiled "
                        ".cpp of its name: AUTOMOC never runs moc on it (LNK2001)")
            continue
        if p in w["listed"] or p in included:
            continue
        if not (rel(p).startswith("tests/") and os.path.basename(p).startswith("tst_")):  # those: below
            rep.out("ERROR", rel(p), 1, "not compiled: no CMakeLists lists it and nothing includes it")
    for p in sources:
        r = rel(p)
        if os.path.dirname(r) == "tests" and os.path.basename(r).startswith("tst_") and r.endswith(".cpp"):
            exe = w["tests"].get(p)
            if not exe:
                rep.out("ERROR", r, 1, "a test no qt_add_executable in tests/CMakeLists.txt builds")
            elif exe not in w["run"]:
                rep.out("ERROR", r, 1, f"{exe} is built but no add_test runs it")

    # Hermetic by default (docs/test-matrix.md): every test gets the
    # suite-wide environment, and no test takes USHELLNT_HERMETIC away.
    for script, line, test in w["add_test"]:
        if script not in w["finished"]:
            rep.out("ERROR", rel(script), line, f"add_test {test} outside the suite-wide test environment: this "
                    "CMakeLists has no cmake_language(DEFER CALL ushellnt_finish_tests) (cmake/UShellNTTests.cmake)")
    if w["add_test"] and not w["hermetic"]:
        rep.out("ERROR", "cmake/UShellNTTests.cmake", 1, 'no cmake/*.cmake sets "USHELLNT_HERMETIC=1" for the tests')
    for p in sources:
        if not rel(p).startswith("tests/"):
            continue
        for m in HERMETIC_CHANGED.finditer(texts[p]):
            rep.out("ERROR", rel(p), texts[p].count("\n", 0, m.start()) + 1,
                    "a test never sets or removes USHELLNT_HERMETIC: the suite-wide environment keeps every "
                    "test off the real machine (docs/test-matrix.md, \"Hermetic by default\")")

    # A module's QML type used by name must be in its QML_FILES.
    for dirpath in w["dirs"]:
        cm = open(os.path.join(dirpath, "CMakeLists.txt"), encoding="utf-8", errors="replace").read()
        if "qml_module" not in cm:
            continue
        qmls = []
        for d2, dirs, files in os.walk(dirpath):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))
                       and not os.path.isfile(os.path.join(d2, d, "CMakeLists.txt"))]
            qmls += [os.path.join(d2, f) for f in sorted(files) if f.endswith(".qml")]
        users = qmls + [p for p in sources if p.startswith(dirpath + os.sep)]
        for q in qmls:
            if q in w["qml"]:
                continue
            pat = re.compile(r"\b" + re.escape(os.path.splitext(os.path.basename(q))[0]) + r"(\s*\{|\.qml\b)")
            for u in users:
                if u == q:
                    continue
                t = texts.get(u) or open(u, encoding="utf-8", errors="replace").read()
                m = pat.search(t)
                if m:
                    rep.out("ERROR", rel(q), 1, f"used by name in {rel(u)}:{t.count(chr(10), 0, m.start()) + 1} "
                            "but not in the module's QML_FILES")
                    break

    # A signal handler set twice in one QML object: the engine refuses the
    # whole file ("Property value set multiple times") - Popover.qml had two
    # Component.onCompleted after fork 141, which leaves every popover unmade.
    # tests/plugins-broken is broken on purpose (tools/check-plugin.py's test).
    for top in ("core", "plugins", "tests", "tools"):
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build")) and d != "plugins-broken"]
            for f in sorted(files):
                if f.endswith(".qml"):
                    path = os.path.join(dirpath, f)
                    text = open(path, encoding="utf-8", errors="replace").read()
                    for ln, name, first in qml_twice_handled(text):
                        rep.out("ERROR", rel(path), ln, f"{name} set twice in one object (also line {first}): "
                                "the QML engine refuses the file - join them into one handler")
                    for ln, word in qml_reserved_names(text):
                        rep.out("ERROR", rel(path), ln, f'"{word}" as a name: a reserved word in a .qml for Qt '
                                "6.8's parser (the engine and lupdate refuse the file, Qt 6.12 does not) - rename it")
                    for ln in qml_jagged_shapes(text):
                        rep.out("ERROR", rel(path), ln, "a Shape without preferredRendererType: Shape.CurveRenderer: "
                                "its edges are jagged (the bars' windows are not multisampled)")
                    for ln in qml_taps_as_right_clicks(text):
                        rep.out("ERROR", rel(path), ln, "a TapHandler for the right or middle button hears a finger's "
                                "taps too - give it acceptedDevices: PointerDevice.AllDevices & "
                                "~PointerDevice.TouchScreen (a finger's hold: TouchHold)")
                    for ln, name, call in qml_popups_kept(text):
                        rep.out("WARN", rel(path), ln, f"{name}.createObject(...).{call}() and its object never "
                                "destroys itself: each one opened stays for the life of the shell - give it "
                                "onClosed: destroy() (or keep it and destroy it)")
                    if top == "plugins":
                        for ln, kind in qml_unreachable_clicks(text):
                            rep.out("WARN", rel(path), ln, f"{kind} that acts on a click in an object with no "
                                    "Accessible.role and no keyboard (activeFocusOnTab, Keys, focusPolicy): "
                                    "Narrator and the keyboard cannot reach it - give the object a role and "
                                    "a name and take Enter/Space, use a Button, or mark it \"// a11y: why\"")
                        for ln, literal in qml_hex_colours(text):
                            rep.out("WARN", rel(path), ln, f'colour {literal} written into a widget: high contrast '
                                    "cannot change it - use a Theme.colors token, or pick it only when not "
                                    "Theme.highContrast (on the same line), or say why with a comment "
                                    "naming high contrast")
    check_doc_commands(root, rep)
    check_shortcut_docs(root, rep, rel)
    check_powershell(root, rep)
    check_policy_template(root, rep)
    check_store_listing(root, rep)
    check_editions(root, rep)


# The Store listings (packaging/store/listing-*.md) against Partner Center's
# limits, which refuse the submission rather than cut the text: the short
# description at most 1000 characters, the description 10000, at most 20
# features of 200 characters each, at most 7 search terms of 30 characters
# and 21 words in all, "what's new" 1500. The product name is the reserved
# one and has no "Windows" in it (policy 10.1.1). The listings and the
# privacy policy never use another company's product names for our own
# looks (Aero, Aqua, Fluent, Mica, Acrylic, Metro): the Store refuses
# trademarks of others in a listing. The Polish listing has Polish headings.
LISTING_SECTIONS = {
    "name": ("Product name", "Nazwa produktu"),
    "short": ("Short description", "Krótki opis"),
    "description": ("Description", "Opis"),
    "features": ("Features", "Funkcje"),
    "keywords": ("Keywords", "Słowa kluczowe"),
    "new": ("What's new in 1.0", "Co nowego w 1.0"),
}
LISTING_LIMITS = {"short": 1000, "description": 10000, "new": 1500}
LISTING_BANNED = re.compile(r"(?i)\b(aero|aqua|fluent|mica|acrylic|metro)\b")
LISTING_NAME = "µShellNT"


def listing_sections(text):
    """{heading: (first line number, body text)} for the "## " sections."""
    sections, heading, start, body = {}, None, 0, []
    for number, line in enumerate(text.split("\n"), 1):
        if line.startswith("## "):
            if heading is not None:
                sections[heading] = (start, "\n".join(body).strip())
            heading, start, body = line[3:].strip(), number, []
        elif heading is not None:
            body.append(line)
    if heading is not None:
        sections[heading] = (start, "\n".join(body).strip())
    return sections


def check_store_listing(root, rep):
    folder = os.path.join(root, "packaging", "store")
    if not os.path.isdir(folder):
        return
    rel = lambda p: os.path.relpath(p, root).replace(os.sep, "/")
    public = [os.path.join(root, "docs", "privacy.md")]
    for name in sorted(os.listdir(folder)):
        if not (name.startswith("listing-") and name.endswith(".md")):
            continue
        path = os.path.join(folder, name)
        public.append(path)
        sections = listing_sections(open(path, encoding="utf-8", errors="replace").read())
        found = {}
        for key, names in LISTING_SECTIONS.items():
            for heading in names:
                if heading in sections:
                    found[key] = sections[heading]
            if key not in found:
                rep.out("ERROR", rel(path), 1, f'no "## {names[0]}" section (or "## {names[1]}")')
        for key, limit in LISTING_LIMITS.items():
            if key in found and len(found[key][1]) > limit:
                rep.out("ERROR", rel(path), found[key][0], f'"{key}" text is {len(found[key][1])} characters: '
                        f"Partner Center takes at most {limit}")
        if "name" in found:
            line, body = found["name"]
            product = body.split("\n")[0].strip()
            if product != LISTING_NAME:
                rep.out("ERROR", rel(path), line, f'product name "{product}" is not the reserved "{LISTING_NAME}"')
            if "windows" in product.lower():
                rep.out("ERROR", rel(path), line, 'the product name may not contain "Windows" (policy 10.1.1)')
        if "features" in found:
            line, body = found["features"]
            features = [l for l in body.split("\n") if re.match(r"\d+\.\s", l)]
            if len(features) > 20:
                rep.out("ERROR", rel(path), line, f"{len(features)} features: Partner Center takes at most 20")
            for feature in features:
                text = re.sub(r"^\d+\.\s+", "", feature).strip()
                if len(text) > 200:
                    rep.out("ERROR", rel(path), line, f'feature "{text[:40]}…" is {len(text)} characters: '
                            "at most 200")
        if "keywords" in found:
            line, body = found["keywords"]
            terms = [t.strip() for t in body.split("\n")[0].split(",") if t.strip()]
            if len(terms) > 7:
                rep.out("ERROR", rel(path), line, f"{len(terms)} search terms: Partner Center takes at most 7")
            for term in terms:
                if len(term) > 30:
                    rep.out("ERROR", rel(path), line, f'search term "{term}" is {len(term)} characters: at most 30')
            words = sum(len(t.split()) for t in terms)
            if words > 21:
                rep.out("ERROR", rel(path), line, f"the search terms have {words} words: at most 21 in all")
    for path in public:
        if not os.path.isfile(path):
            continue
        for number, line in enumerate(open(path, encoding="utf-8", errors="replace").read().split("\n"), 1):
            m = LISTING_BANNED.search(line)
            if m:
                rep.out("ERROR", rel(path), number, f'"{m.group(0)}" is another company\'s product name: '
                        "not in the Store listing or the privacy policy")


# The two editions (docs/store-compliance.md): what only the GitHub zip may
# do is one list, core/common/edition.h's githubOnly[]. The doc names the
# same features ("Gated (`name`)" in its table, "- `name`:" in "The GitHub
# edition"), each is asked for somewhere in the shell (Edition::allows or
# Shell.editionAllows - a name nobody asks for gates nothing, so its feature
# likely runs in the Store's build too), and nothing asks for a name the
# list lacks: Edition::allows answers "yes" to any name it does not know,
# so a typo would switch a GitHub-only feature on in the Store's build.
EDITION_LIST = re.compile(r"githubOnly\[\]\s*=\s*\{(.*?)\};", re.S)
EDITION_NAME = re.compile(r'QLatin1StringView\("([a-z0-9-]+)"\)')
EDITION_ASK = [
    re.compile(r'\bEdition::allows\(\s*(?:QLatin1StringView|QStringLiteral|QString)?\(?\s*"([a-z0-9-]+)"'),
    re.compile(r'\beditionAllows\(\s*"([a-z0-9-]+)"'),
]
EDITION_DOC_GATED = re.compile(r"Gated \(`([a-z0-9-]+)`\)")
EDITION_DOC_ITEM = re.compile(r"^\s*-\s+`([a-z0-9-]+)`:", re.M)


def check_editions(root, rep):
    header = os.path.join(root, "core", "common", "edition.h")
    if not os.path.isfile(header):
        return
    rel = lambda p: os.path.relpath(p, root).replace(os.sep, "/")
    text = open(header, encoding="utf-8", errors="replace").read()
    m = EDITION_LIST.search(text)
    listed = EDITION_NAME.findall(m.group(1)) if m else []
    list_line = line_of(text, m.start()) if m else 1
    if not listed:
        rep.out("ERROR", rel(header), 1, "no githubOnly[] = { QLatin1StringView(\"...\"), ... }; list: "
                "tools/check-sources.py can no longer hold the editions to the doc")
        return
    asked = {}  # name -> first (file, line), in the shell
    unknown = []
    for top in ("core", "plugins", "tests"):
        for dirpath, dirs, files in os.walk(os.path.join(root, top)):
            dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
            for f in sorted(files):
                if not f.endswith((".cpp", ".h", ".qml", ".js")):
                    continue
                path = os.path.join(dirpath, f)
                if path == header:
                    continue
                body = open(path, encoding="utf-8", errors="replace").read()
                for pattern in EDITION_ASK:
                    for hit in pattern.finditer(body):
                        name = hit.group(1)
                        where = (rel(path), line_of(body, hit.start()))
                        if name not in listed:
                            unknown.append((name, where))
                        elif top != "tests":
                            asked.setdefault(name, where)
    for name, (path, line) in unknown:
        rep.out("ERROR", path, line, f'"{name}" is not in core/common/edition.h\'s githubOnly[]: '
                "Edition::allows answers yes to a name it does not know - in the Store's build too")
    for name in listed:
        if name not in asked:
            rep.out("ERROR", rel(header), list_line, f'"{name}" is GitHub-only but nothing in core/ or plugins/ '
                    "asks Edition::allows or Shell.editionAllows for it: it gates nothing")
    doc = os.path.join(root, "docs", "store-compliance.md")
    if not os.path.isfile(doc):
        return
    doc_text = open(doc, encoding="utf-8", errors="replace").read()
    section = doc_text
    start = doc_text.find("\n## The GitHub edition")
    if start >= 0:
        end = doc_text.find("\n## ", start + 1)
        section = doc_text[start:end if end >= 0 else len(doc_text)]
    named = set(EDITION_DOC_GATED.findall(doc_text)) | set(EDITION_DOC_ITEM.findall(section))
    for name in listed:
        if name not in named:
            rep.out("ERROR", rel(doc), 1, f'GitHub-only "{name}" (core/common/edition.h) is not named in '
                    "docs/store-compliance.md (\"Gated (`name`)\" or \"- `name`:\" under \"The GitHub edition\")")
    for name in sorted(named - set(listed)):
        rep.out("ERROR", rel(doc), line_of(doc_text, doc_text.find("`" + name + "`")),
                f'"{name}" is named GitHub-only here but is not in core/common/edition.h\'s githubOnly[]: '
                "the Store's build has it")


# The administrator's policy: every value core/host/policy.cpp reads from
# Software\Policies\uShellNT (written there as s.value(QStringLiteral("…")))
# has its policy in the administrative template (packaging/policy/
# uShellNT.admx) and the template names no value the shell does not read;
# every string and presentation the template uses is in each ADML, which
# carry nothing else. A policy missing from the template is one no
# administrator can set; one the shell does not read sets nothing. The
# value names in docs/deployment.md: WARN (docs are not the build).
POLICY_READ = re.compile(r'\bs\.value\(QStringLiteral\("(\w+)"\)\)')
ADMX_NS = "{http://schemas.microsoft.com/GroupPolicy/2006/07/PolicyDefinitions}"
ADMX_REF = re.compile(r"\$\((string|presentation)\.(\w+)\)")


def check_policy_template(root, rep):
    import xml.etree.ElementTree as ET
    code_path = os.path.join(root, "core", "host", "policy.cpp")
    if not os.path.isfile(code_path):
        return
    code = open(code_path, encoding="utf-8", errors="replace").read()
    read = {}
    for m in POLICY_READ.finditer(code):
        read.setdefault(m.group(1), line_of(code, m.start()))
    folder = os.path.join(root, "packaging", "policy")
    admx_path = os.path.join(folder, "uShellNT.admx")
    rel = lambda p: os.path.relpath(p, root).replace(os.sep, "/")
    if not read:
        return
    if not os.path.isfile(admx_path):
        rep.out("ERROR", rel(code_path), min(read.values()),
                "policy.cpp reads policy values but packaging/policy/uShellNT.admx is not there")
        return
    try:
        admx = ET.parse(admx_path).getroot()
    except ET.ParseError as e:
        rep.out("ERROR", rel(admx_path), e.position[0], f"not well-formed XML: {e}")
        return
    named = {}
    strings, presentations = set(), set()
    for el in admx.iter():
        for value in el.attrib.values():
            for kind, name in ADMX_REF.findall(value):
                (strings if kind == "string" else presentations).add(name)
        if el.tag == ADMX_NS + "policy":
            if el.get("key") != "Software\\Policies\\uShellNT":
                rep.out("ERROR", rel(admx_path), 1, f'policy {el.get("name")}: key "{el.get("key")}" is not '
                        "Software\\Policies\\uShellNT, where policy.cpp reads")
            if el.get("class") not in ("Machine", "User", "Both"):
                rep.out("ERROR", rel(admx_path), 1, f'policy {el.get("name")}: class "{el.get("class")}" is not '
                        "Machine, User or Both")
        if "valueName" in el.attrib:
            named.setdefault(el.get("valueName"), el.get("name") or el.get("id"))
    for value, line in sorted(read.items()):
        if value not in named:
            rep.out("ERROR", rel(code_path), line, f'policy value "{value}" is read but has no policy in '
                    "packaging/policy/uShellNT.admx (and its ADML strings): no administrator can set it")
    for value in sorted(named):
        if value not in read:
            rep.out("ERROR", rel(admx_path), 1, f'the template sets "{value}", which policy.cpp does not read '
                    '(as s.value(QStringLiteral("…"))): the policy would set nothing')
    for lang in sorted(os.listdir(folder)):
        adml_path = os.path.join(folder, lang, "uShellNT.adml")
        if not os.path.isfile(adml_path):
            continue
        try:
            adml = ET.parse(adml_path).getroot()
        except ET.ParseError as e:
            rep.out("ERROR", rel(adml_path), e.position[0], f"not well-formed XML: {e}")
            continue
        ids = {el.get("id") for el in adml.iter(ADMX_NS + "string")}
        shown = {el.get("id") for el in adml.iter(ADMX_NS + "presentation")}
        for name in sorted(strings - ids):
            rep.out("ERROR", rel(adml_path), 1, f'no string "{name}" the template uses')
        for name in sorted(presentations - shown):
            rep.out("ERROR", rel(adml_path), 1, f'no presentation "{name}" the template uses')
        for name in sorted((ids - strings) | (shown - presentations)):
            rep.out("ERROR", rel(adml_path), 1, f'"{name}" is not used by the template: a left-over '
                    "(tst_deployment wants the two to match)")
    doc_path = os.path.join(root, "docs", "deployment.md")
    if os.path.isfile(doc_path):
        doc = open(doc_path, encoding="utf-8", errors="replace").read()
        for value in sorted(read):
            if f"`{value}`" not in doc:
                rep.out("WARN", rel(doc_path), 1, f'policy value `{value}` is not in docs/deployment.md')


# Windows PowerShell 5.1 runs the tools\*.ps1 in the VM and on a user's
# machine (it is what every Windows 10 and 11 has); syntax PowerShell 7
# added is a parse error there, found only once the VM gets to the script.
# Strings and comments are blanked first, so an "&&" in a message is fine.
# A file with bytes past ASCII needs a UTF-8 BOM: 5.1 reads one without as
# the ANSI code page (msix-windows.ps1 builds its "µ" from a code for that).
PS7_ONLY = [
    (re.compile(r"\?\?=?"), '"??" (null-coalescing) is PowerShell 7 - use if ($null -eq $x) { ... }'),
    (re.compile(r"[\w}\)]\?[.\[]"), '"?." / "?[" (null-conditional) is PowerShell 7 - test for $null first'),
    (re.compile(r"[\w\)\]][ \t]+\?[ \t]+[^|\n{]*?[ \t]:[ \t]"),
     '"a ? b : c" (ternary) is PowerShell 7 - use if/else (5.1 reads "?" as Where-Object)'),
    (re.compile(r"&&|\|\|"), '"&&" / "||" (pipeline chains) are PowerShell 7 - use if ($LASTEXITCODE -eq 0) or -and/-or'),
    (re.compile(r"(?i)-Parallel\b"), '"-Parallel" is PowerShell 7 - loop, or use jobs'),
    (re.compile(r"(?i)\butf8NoBOM\b"), '"utf8NoBOM" is PowerShell 6+ - write the bytes with [IO.File]::WriteAllText'),
]


def ps_code_only(text):
    """The script with its comments and strings blanked (same length, newlines kept)."""
    out = []
    i, n = 0, len(text)

    def blank(a, b):
        out.append(re.sub(r"[^\n]", " ", text[a:b]))

    while i < n:
        c = text[i]
        if text.startswith("<#", i):
            j = text.find("#>", i + 2)
            j = n if j < 0 else j + 2
        elif c == "#":
            j = text.find("\n", i)
            j = n if j < 0 else j
        elif text.startswith("@'", i) or text.startswith('@"', i):
            m = re.compile(r"\n" + re.escape(text[i + 1]) + "@").search(text, i + 2)
            j = n if not m else m.end()
        elif c in "'\"":
            j = i + 1
            while j < n:
                if c == '"' and text[j] == "`":
                    j += 2
                    continue
                if text[j] == c:
                    if j + 1 < n and text[j + 1] == c:  # '' or "" inside: one quote
                        j += 2
                        continue
                    break
                j += 1
            j = min(j + 1, n)
        else:
            out.append(c)
            i += 1
            continue
        blank(i, j)
        i = j
    return "".join(out)


def check_powershell(root, rep):
    for dirpath, dirs, files in os.walk(os.path.join(root, "tools")):
        dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
        for f in sorted(files):
            if not f.lower().endswith(".ps1"):
                continue
            path = os.path.join(dirpath, f)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            raw = open(path, "rb").read()
            if any(b > 127 for b in raw) and not raw.startswith(b"\xef\xbb\xbf"):
                rep.out("ERROR", rel, 1, "characters past ASCII without a UTF-8 BOM: Windows PowerShell 5.1 "
                        "reads the file as the ANSI code page - keep it ASCII or save it with a BOM")
            text = raw.decode("utf-8", errors="replace").lstrip("\ufeff")
            code = ps_code_only(text)
            for pattern, why in PS7_ONLY:
                for m in pattern.finditer(code):
                    rep.out("ERROR", rel, code.count("\n", 0, m.start()) + 1,
                            why + " (Windows PowerShell 5.1 runs this script)")


# The commands the docs tell a user to type ("ushellnt msg cleanup now"):
# each must be one the shell answers - Host::command's table in
# core/host/host.cpp (cmd == QLatin1String("...")) - or one the console
# client answers itself without the shell (core/host/msg.cpp: plugin
# scaffolding, install/remove, the way back). A renamed or dropped command
# leaves a doc that sends people to an error. WARN: docs are not the build.
DOC_COMMAND = re.compile(r"\bushellnt(?:\.com)? msg ([a-z][a-z-]*)")
HOST_COMMAND = re.compile(r'\bcmd == QLatin1String\("([a-z][a-z-]*)"\)')
CLIENT_COMMANDS = {"new", "check", "dev", "install", "remove", "restore-taskbar"}


def check_doc_commands(root, rep):
    host = os.path.join(root, "core", "host", "host.cpp")
    if not os.path.isfile(host):
        return
    known = set(HOST_COMMAND.findall(open(host, encoding="utf-8", errors="replace").read())) | CLIENT_COMMANDS
    docs = [os.path.join(root, "README.md")]
    for dirpath, dirs, files in os.walk(os.path.join(root, "docs")):
        dirs[:] = [d for d in dirs if d != "research"]  # notes of what others do, not our commands
        docs += [os.path.join(dirpath, f) for f in sorted(files) if f.endswith(".md")]
    for path in docs:
        if not os.path.isfile(path):
            continue
        text = open(path, encoding="utf-8", errors="replace").read()
        for m in DOC_COMMAND.finditer(text):
            if m.group(1) not in known:
                rep.out("WARN", os.path.relpath(path, root).replace(os.sep, "/"), line_of(text, m.start()),
                        f'"ushellnt msg {m.group(1)}" is not a command the shell answers '
                        "(Host::command in core/host/host.cpp) - fix the doc or the command's name")


# Every shortcut in the table (core/host/shortcuts.cpp, its g_table: a row
# {"<id>", "<keys>", ...} each) has its row in docs/shortcuts.md, where
# people and translators look - a key added to the table and not to the
# doc is a key nobody knows of.
SHORTCUT_ROW = re.compile(r'^\s*\{"([A-Za-z]\w*)",\s*"', re.M)


def check_shortcut_docs(root, rep, rel):
    table = os.path.join(root, "core", "host", "shortcuts.cpp")
    if not os.path.exists(table):
        return
    text = open(table, encoding="utf-8", errors="replace").read()
    start = text.find("g_table = {")
    end = text.find("\n};", start)
    if start < 0 or end < 0:
        rep.out("ERROR", rel(table), 1, "no g_table = { ... }; to read the shortcuts from")
        return
    doc_path = os.path.join(root, "docs", "shortcuts.md")
    doc = open(doc_path, encoding="utf-8", errors="replace").read() if os.path.exists(doc_path) else ""
    for m in SHORTCUT_ROW.finditer(text, start, end):
        if f"`{m.group(1)}`" not in doc:
            rep.out("ERROR", rel(table), text.count("\n", 0, m.start()) + 1,
                    f'shortcut "{m.group(1)}" has no row in docs/shortcuts.md (| `{m.group(1)}` | ...)')


# A colour written into a plugin's QML ("#3b9ae1") stays that colour in a
# contrast theme, where every colour must be the system's (Theme.colors
# then carries them; docs/plugin-api.md, "High contrast"). Quiet on a line
# that also reads Theme.highContrast (the literal is the not-high-contrast
# side) or whose comment names high contrast (a reason why it never shows
# there), and in comments.
QML_HEX = re.compile(r'''["'](#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{4}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8}))["']''')


def qml_hex_colours(text):
    found = []
    for number, line in enumerate(text.splitlines(), 1):
        code, _, comment = line.partition("//")
        if "Theme.highContrast" in code or "high contrast" in comment.lower():
            continue
        for m in QML_HEX.finditer(code):
            found.append((number, m.group(1)))
    return found


# Words Qt 6.8's lexer still reserves in a .qml (QmlMode: the old ECMAScript
# future reserved words), gone in later Qt: a .qml that names a function, a
# property, an id, a variable or a parameter so - AiUsage.qml's
# "function short(n)" - loads on Linux's Qt 6.12 and nowhere on the Windows
# build (VM runs 12 and 13: the widget never loaded, lupdate skipped the
# file). As a type ("property int x", "signal s(int n)") and after a dot
# ("row.short") they are fine. A .js file is parsed as JavaScript: not checked.
QML_RESERVED = r"(short|byte|char|goto|long|float|boolean|double|int)"
QML_RESERVED_USES = [re.compile(p) for p in (
    r"\bfunction\s+" + QML_RESERVED + r"\b",
    r"\b(?:const|let|var)\s+" + QML_RESERVED + r"\b",
    r"^\s*id\s*:\s*" + QML_RESERVED + r"\b",
    r"\bproperty\s+[\w.<>]+\s+" + QML_RESERVED + r"\b",
    r"(?<![\w$.])" + QML_RESERVED + r"\s*(?:\(|=>)",
    r"\bfunction\s*\w*\s*\((?:[^)]*,)?\s*" + QML_RESERVED + r"\s*[,)=:]",
    r"\(\s*" + QML_RESERVED + r"\s*\)\s*=>",
)]


def qml_reserved_names(text):
    """(line, word) for each name in `text` (a .qml) that Qt 6.8 reserves -
    strings and comments left out."""
    found = []
    in_block = False
    for n, raw in enumerate(text.split("\n"), 1):
        line, i, q, out = raw, 0, None, []
        while i < len(line):
            c = line[i]
            if in_block:
                if line.startswith("*/", i):
                    in_block = False
                    i += 2
                    continue
                i += 1
                continue
            if q:
                if c == "\\":
                    i += 2
                    continue
                if c == q:
                    q = None
                    out.append('""')
                i += 1
                continue
            if c in "\"'`":
                q = c
            elif line.startswith("//", i):
                break
            elif line.startswith("/*", i):
                in_block = True
                i += 2
                continue
            else:
                out.append(c)
            i += 1
        code = "".join(out)
        words = []
        for pattern in QML_RESERVED_USES:
            for m in pattern.finditer(code):
                if m.group(1) not in words:
                    words.append(m.group(1))
        found.extend((n, w) for w in words)
    return found


def qml_strip(text):
    """`text` (a .qml) with its comments and the insides of its strings
    blanked, the same length and lines - positions stay where they were."""
    out, i, q, n = [], 0, None, len(text)
    while i < n:
        c = text[i]
        if q:
            if c == "\\" and i + 1 < n:
                out.append(" \n" if text[i + 1] == "\n" else "  ")
                i += 2
                continue
            out.append(c if c in (q, "\n") else " ")
            if c == q:
                q = None
            i += 1
            continue
        if c in "\"'`":
            q = c
            out.append(c)
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
            continue
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(ch if ch == "\n" else " " for ch in text[i:j]))
            i = j
            continue
        else:
            out.append(c)
        i += 1
    return "".join(out)


QML_CREATE = re.compile(r"(?<![\w.])([A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*)\.createObject\s*\(")


def qml_popups_kept(text):
    """(line, component, popup|open) for each popup a .qml opens straight
    from createObject when nothing in the component's own block destroys
    it - the WidgetSlot tile menu that stayed after every right click."""
    code = qml_strip(text)
    found = []
    for m in QML_CREATE.finditer(code):
        depth, i = 1, m.end()
        while i < len(code) and depth:
            depth += {"(": 1, ")": -1}.get(code[i], 0)
            i += 1
        call = re.match(r"\s*\.\s*(popup|open)\s*\(", code[i:])
        if depth or not call:
            continue
        name = m.group(1).split(".")[-1]
        block = None
        idm = re.search(r"(?m)^\s*id\s*:\s*" + re.escape(name) + r"\b", code)
        if idm:
            # The object the id names: from its "{" to the matching "}".
            depth, j = 0, idm.start()
            while j > 0:
                j -= 1
                if code[j] == "}":
                    depth += 1
                elif code[j] == "{":
                    if not depth:
                        break
                    depth -= 1
            depth, k = 0, j
            while k < len(code):
                depth += {"{": 1, "}": -1}.get(code[k], 0)
                k += 1
                if not depth:
                    break
            block = code[j:k]
        if block is None or not re.search(r"\bdestroy\s*\(", block):
            found.append((code.count("\n", 0, m.start()) + 1, name, call.group(1)))
    return found


QML_POINTER = re.compile(r"(?<![\w.])(MouseArea|TapHandler)\s*\{")
QML_REACHABLE = re.compile(r"\bAccessible\.role\s*:|\bactiveFocusOnTab\s*:|\bKeys\.\w+|\bfocusPolicy\s*:")


def qml_jagged_shapes(text):
    """The line of each Shape in `text` (a .qml) not drawn by the curve
    renderer, which smooths edges by itself: the sound icon in the bar was
    drawn without it."""
    code = qml_strip(text)
    return [code.count("\n", 0, m.start()) + 1 for m in re.finditer(r"(?<![\w.])Shape\s*\{", code)
            if not re.search(r"preferredRendererType\s*:\s*Shape\.CurveRenderer", code[m.start():qml_block_end(code, m.end() - 1)])]


def qml_taps_as_right_clicks(text):
    """The line of each TapHandler in `text` (a .qml) for the right or middle
    button alone without an acceptedDevices that leaves TouchScreen out: a
    finger has no buttons, so Qt gives its taps to every one of them (a tap
    on the clock opened its menu over its card, 0.1.0.13)."""
    code = qml_strip(text)
    found = []
    for m in re.finditer(r"(?<![\w.])TapHandler\s*\{", code):
        own = qml_own_text(code, m.end() - 1, qml_block_end(code, m.end() - 1))
        buttons = re.search(r"\bacceptedButtons\s*:\s*([^\n;]*)", own)
        if not buttons or re.search(r"LeftButton|AllButtons|NoButton", buttons.group(1)):
            continue
        devices = re.search(r"\bacceptedDevices\s*:\s*([^\n;]*)", own)
        if devices and ("~PointerDevice.TouchScreen" in devices.group(1) or not re.search(
                r"AllDevices|TouchScreen", devices.group(1))):
            continue
        found.append(code.count("\n", 0, m.start()) + 1)
    return found


def qml_block_end(code, open_pos):
    """Index just after the "}" closing the "{" at open_pos (code stripped)."""
    depth, k = 0, open_pos
    while k < len(code):
        depth += {"{": 1, "}": -1}.get(code[k], 0)
        k += 1
        if not depth:
            break
    return k


def qml_own_text(code, start, end):
    """The text of the object from start to end without its child objects."""
    out, depth = [], 0
    for c in code[start + 1:end - 1]:
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
        elif not depth:
            out.append(c)
    return "".join(out)


def qml_unreachable_clicks(text):
    """(line, kind) for each MouseArea onClicked / TapHandler onTapped whose
    object (the item the click lands on) neither has an Accessible.role nor
    takes the keyboard (activeFocusOnTab, a Keys handler, focusPolicy): what
    it does is out of reach of Narrator and of the keyboard. The widget's
    root object counts as reachable when the file gives the slot a
    keyboardActivate(); right-button-only handlers (a menu: Shift+F10 and
    the Menu key reach those) and handlers marked "// a11y:" with a reason
    on their line or the line before are left alone."""
    code = qml_strip(text)
    lines = text.split("\n")
    root = code.find("{")
    found = []
    for m in QML_POINTER.finditer(code):
        start = m.end() - 1
        end = qml_block_end(code, start)
        own = qml_own_text(code, start, end)
        if not re.search(r"\bon(Clicked|Tapped)\s*:", own):
            continue
        buttons = re.search(r"\bacceptedButtons\s*:\s*([^\n;]*)", own)
        if buttons and "LeftButton" not in buttons.group(1) and "AllButtons" not in buttons.group(1):
            continue
        ln = code.count("\n", 0, m.start()) + 1
        if any("a11y:" in lines[i] for i in (ln - 1, ln - 2) if 0 <= i < len(lines)):
            continue
        # The object the handler sits in: the "{" it is inside.
        depth, j = 0, m.start()
        while j > 0:
            j -= 1
            if code[j] == "}":
                depth += 1
            elif code[j] == "{":
                if not depth:
                    break
                depth -= 1
        if j <= 0 and code[0] != "{":
            continue
        parent = qml_own_text(code, j, qml_block_end(code, j))
        if QML_REACHABLE.search(parent):
            continue
        if j == root and re.search(r"\bfunction\s+keyboardActivate\s*\(", parent):
            continue
        found.append((ln, m.group(1)))
    return found


QML_HANDLER = re.compile(r"^\s*((?:[A-Z]\w*\.)?on[A-Z]\w*)\s*:(?!:)")


def qml_twice_handled(text):
    """(line, handler, first line) for each signal handler a QML object sets
    twice - braces counted outside strings and comments."""
    found = []
    stack = [{}]
    in_block = False
    for n, raw in enumerate(text.split("\n"), 1):
        line, i, q, out = raw, 0, None, []
        while i < len(line):
            c = line[i]
            if in_block:
                if line.startswith("*/", i):
                    in_block = False
                    i += 2
                    continue
                i += 1
                continue
            if q:
                if c == "\\":
                    i += 2
                    continue
                if c == q:
                    q = None
                i += 1
                continue
            if c in "\"'`":
                q = c
            elif line.startswith("//", i):
                break
            elif line.startswith("/*", i):
                in_block = True
                i += 2
                continue
            else:
                out.append(c)
            i += 1
        code = "".join(out)
        m = QML_HANDLER.match(code)
        if m:
            seen = stack[-1]
            if m.group(1) in seen:
                found.append((n, m.group(1), seen[m.group(1)]))
            else:
                seen[m.group(1)] = n
        for c in code:
            if c == "{":
                stack.append({})
            elif c == "}" and len(stack) > 1:
                stack.pop()
    return found


# --- brackets, macro arguments and moc (VM run 20) -------------------------------
# Forks write code nobody compiles before the Windows build: one "}" too many
# in a braced JSON initializer stopped moc ("Parse error at ';'"), and
# Q_ARG(QVariant, QVariantMap{{"button", 2}}) gave the preprocessor three
# arguments (C4002, then C1075). Both are visible without a compiler.
PP_DIRECTIVE = re.compile(r"^[ \t]*#[ \t]*(\w*)")
BRACKETS = {"(": ")", "{": "}", "[": "]"}
CLOSERS = {v: k for k, v in BRACKETS.items()}
BRACKET_CHAR = re.compile(r"[()\[\]{}]")


def first_branches(code):
    """code with preprocessor lines blanked and every #else / #elif branch
    blanked too: one configuration's text, so "#ifdef A  f({  #else  g({
    #endif" counts one brace, as a compiler sees it."""
    out = []
    skipping = []  # per open #if: True while in a branch after the first
    continued = False
    for line in code.split("\n"):
        directive = continued or PP_DIRECTIVE.match(line)
        if directive and not continued:
            word = PP_DIRECTIVE.match(line).group(1)
            if word in ("if", "ifdef", "ifndef"):
                skipping.append(False)
            elif word in ("elif", "else", "elifdef", "elifndef"):
                if skipping:
                    skipping[-1] = True
            elif word == "endif":
                if skipping:
                    skipping.pop()
        continued = bool(directive) and line.rstrip().endswith("\\")
        out.append("" if directive or any(skipping) else line)
    return "\n".join(out)


def check_brackets(path, code, rep):
    """ERROR when (), {} or [] do not pair up (comments, literals and the
    preprocessor's other branches left out)."""
    text = first_branches(code)
    stack = []  # (opener, line)
    for m in BRACKET_CHAR.finditer(text):
        c = m.group(0)
        if c in BRACKETS:
            stack.append((c, m.start()))
        else:
            line = line_of(text, m.start())
            if not stack:
                rep.out("ERROR", path, line, f"'{c}' closes nothing - one too many (moc and the compiler stop here)")
                return
            opener, at = stack.pop()
            if opener != CLOSERS[c]:
                rep.out("ERROR", path, line, f"'{c}' closes the '{opener}' opened on line "
                        f"{line_of(text, at)} - a bracket missing or one too many in between")
                return
    if stack:
        opener, at = stack[-1]
        rep.out("ERROR", path, line_of(text, at), f"'{opener}' never closed ({len(stack)} open at the end of the file)")


# Macros whose arguments the preprocessor splits at every comma that is not
# inside parentheses - braces and brackets do not protect one.
SPLIT_MACROS = re.compile(r"\b(Q_ARG|Q_RETURN_ARG|QVERIFY2?|QCOMPARE(?:_EQ|_NE|_LT|_LE|_GT|_GE)?|"
                          r"QTRY_(?:VERIFY2?|COMPARE)(?:_WITH_TIMEOUT)?|QFETCH|Q_ASSERT(?:_X)?|"
                          r"QEXPECT_FAIL|QSKIP|QBENCHMARK)\s*\(")


def check_macro_braces(path, code, rep):
    """ERROR when a comma sits in braces or brackets, but in no parentheses
    of its own, inside a Qt macro call: the preprocessor splits it there."""
    for m in SPLIT_MACROS.finditer(code):
        depth_paren, depth_other = 1, 0
        i, n = m.end(), len(code)
        while i < n and depth_paren:
            c = code[i]
            if c == "(":
                depth_paren += 1
            elif c == ")":
                depth_paren -= 1
            elif c in "{[":
                depth_other += 1 if depth_paren == 1 else 0
            elif c in "}]":
                depth_other -= 1 if depth_paren == 1 and depth_other else 0
            elif c == "," and depth_paren == 1 and depth_other > 0:
                rep.out("ERROR", path, line_of(code, i),
                        f"a comma inside braces in {m.group(1)}(...) - the preprocessor splits the argument there; "
                        "put the braced value in a variable first or wrap it in parentheses")
                break
            i += 1


def find_moc():
    """The moc to check with: USHELLNT_MOC, Qt's usual places, or qmake6's answer."""
    import shutil
    import subprocess
    given = os.environ.get("USHELLNT_MOC")
    if given:
        return given if os.path.isfile(given) else None
    for candidate in ("/usr/lib/qt6/moc", "/usr/lib/qt6/libexec/moc", "/usr/lib64/qt6/libexec/moc"):
        if os.path.isfile(candidate):
            return candidate
    qmake = shutil.which("qmake6") or shutil.which("qmake")
    if qmake:
        try:
            where = subprocess.run([qmake, "-query", "QT_HOST_LIBEXECS"], capture_output=True,
                                   text=True, timeout=10).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            where = ""
        for name in ("moc", "moc.exe"):
            if where and os.path.isfile(os.path.join(where, name)):
                return os.path.join(where, name)
    return shutil.which("moc-qt6") or None


MOC_MESSAGE = re.compile(r"^(.*?):(\d+)(?::\d+)?:\s*(error|Error|warning|Warning|note|Note):\s*(.*)$")


def check_moc(paths, root, rep, moc=None):
    """ERROR for every error moc gives on a file it reads (Q_OBJECT, Q_GADGET,
    Q_NAMESPACE): what stops the Windows build before the compiler starts.
    Quiet, with one NOTE, when no moc is found."""
    import concurrent.futures
    import subprocess
    moc = moc or find_moc()
    wanted = []
    for p in paths:
        try:
            text = open(p, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        if MOC_MARK.search(code_only(text, lex(text))):
            wanted.append(p)
    if not wanted:
        return
    if not moc:
        rep.out("NOTE", "moc", 0, "no moc found (USHELLNT_MOC, /usr/lib/qt6/moc, qmake6 -query): files moc reads not checked")
        return
    # Headers the sources include by their own folder's name; the SDK's
    # (UShellNT_ProviderPlugin_iid in Q_PLUGIN_METADATA comes from there).
    includes = []
    for sub in ("sdk/include", "core/common", "core/host", "core/theme", "core/guard", "tests"):
        if os.path.isdir(os.path.join(root, sub)):
            includes += ["-I", os.path.join(root, sub)]

    def run(path):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "moc.cpp")
            args = [moc, *includes, "-I", os.path.dirname(os.path.abspath(path)), path, "-o", out]
            try:
                done = subprocess.run(args, capture_output=True, text=True, timeout=60)
            except (OSError, subprocess.SubprocessError) as e:
                return path, [f"moc did not run: {e}"], 1
            return path, (done.stderr or "").splitlines(), done.returncode

    with concurrent.futures.ThreadPoolExecutor(max_workers=min(16, (os.cpu_count() or 4) * 2)) as pool:
        for path, lines, code in pool.map(run, wanted):
            shown = os.path.relpath(path) if not os.path.relpath(path).startswith("..") else path
            reported = False
            for line in lines:
                m = MOC_MESSAGE.match(line)
                if not m:
                    continue
                kind = m.group(3).lower()
                if kind == "error":
                    rep.out("ERROR", shown, int(m.group(2)), "moc: " + m.group(4))
                    reported = True
            if code and not reported:
                rep.out("ERROR", shown, 0, "moc failed: " + " / ".join(l for l in lines if l.strip())[:300])


# --- --self-test ----------------------------------------------------------------
# Each case: the files to write (name -> C++) and what must be reported (level,
# a piece of the message). The snippets are the real breakages of runs 6 and 7.
SELF_TESTS = [
    ("run 20: one } too many in a braced JSON initializer", {"tst_b.cpp": r'''
void f()
{
    layout.insert("activities", QJsonArray{
        QJsonObject{{"id", "away"}, {"apps", QJsonArray{"app.b"}},
                    {"places", QJsonArray{QJsonObject{{"app", "app.b"}, {"place", "right"},
                                                      {"screen", QJsonObject{{"name", "gone"}}}}}}}},
    });
}
'''}, [("ERROR", "closes the '('")]),
    ("brackets: a block never closed, and a ) with nothing open", {"open.cpp": r'''
void f()
{
    if (x) {
        g();
}
''', "close.cpp": r'''
int x = h(1));
'''}, [("ERROR", "never closed"), ("ERROR", "closes nothing")]),
    ("brackets: #if branches, braces in literals and comments, a #define, stay quiet", {"fine.cpp": r'''
#define OPEN_CALL(x) f((x)
#define LONG_ONE(a) \
    g((a)
// a { in a comment, and ( too
void f()
{
#ifdef Q_OS_WIN
    if (win()) {
#else
    if (other()) {
#endif
        const char c = '{';
        const char *s = "} ) ]";
        auto r = QStringLiteral("({[");
    }
    int n = 1'000;
}
'''}, []),
    ("run 20: a braced list with a comma inside Q_ARG, and a lambda's comma inside QTRY_VERIFY", {"tst_c.cpp": r'''
void t()
{
    QVERIFY(QMetaObject::invokeMethod(startButton, "clicked",
                                      Q_ARG(QVariant, QVariantMap{{"button", int(Qt::RightButton)}})));
    QTRY_VERIFY([&] { int a = 1, b = 2; return a < b; }());
}
'''}, [("ERROR", "comma inside braces in Q_ARG"), ("ERROR", "comma inside braces in QTRY_VERIFY")]),
    ("macro arguments: braces inside parentheses, one-item lists and plain commas stay quiet", {"tst_d.cpp": r'''
void t()
{
    const QVariant rightClick = QVariantMap{{"button", 2}};
    QVERIFY(QMetaObject::invokeMethod(b, "clicked", Q_ARG(QVariant, rightClick)));
    QVERIFY(invoke(pop, Q_ARG(QVariant, QVariant(QVariantList{one, two}))));
    QVERIFY(invoke(pop, Q_ARG(QVariant, QVariantList{left})));
    QCOMPARE(sum(QList<int>{1, 2}), 3);
    QVERIFY2(ok, qPrintable(QStringList{"a", "b"}.join(",")));
    QTRY_COMPARE_WITH_TIMEOUT(n(), 2, 5000);
}
'''}, []),
    ("a program started through cmd.exe /c (as a list and in one string)", {"launch.cpp": r'''
QStringList inTerminal(const QStringList &args)
{
    return QStringList{QStringLiteral("cmd.exe"), QStringLiteral("/c"), QStringLiteral("start"), QString()} + args;
}
void g() { run(L"cmd /k echo"); }
'''}, [("ERROR", "started through cmd.exe /c")]),
    ("cmd.exe named in a comment, a string of text or as a plain program stays quiet", {"launch.cpp": r'''
// Never "cmd.exe" "/c": the console host runs it.
QStringList inTerminal(const QStringList &args)
{
    const char *why = "cmd.exe would read & as its own";
    return QStringList{QStringLiteral("conhost.exe")} + args;
}
'''}, []),
    ("run 6: a raw string with slots in a moc'd test", {"tst_a.cpp": r'''
class TestA : public QObject
{
    Q_OBJECT
private slots:
    void t()
    {
        f.write(R"({ "surfaces": [ { "plugin": "ushellnt.dock", "slots": { "end": [] } } ] })");
    }
};
#include "tst_a.moc"
'''}, [("ERROR", "raw string literal in a file moc reads"), ("ERROR", "slots/signals")]),

    ("Qt 6.9/6.10 APIs unguarded, guarded and in an #else (the Windows build has Qt 6.8.3)", {"prefs.cpp": r'''
#include <QStyleHints>
Q_STATIC_LOGGING_CATEGORY(lc, "x")
void f()
{
    // QRangeModel in a comment is fine
    const char *s = "QPainterStateGuard in a string is fine";
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged, g);
#  ifdef Q_OS_WIN
    QRangeModel m;
#  endif
#else
    QRangeModel n;
#endif
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
    int x = 1;
#else
    QTest::defaultTryTimeout.store(5s);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
#endif
}
'''}, [("ERROR", "Q_STATIC_LOGGING_CATEGORY is Qt 6.9"), ("ERROR", "QRangeModel is Qt 6.10"),
         ("ERROR", "beginFilterChange is Qt 6.10")]),

    ("Qt-guarded uses stay quiet", {"ok.cpp": r'''
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#  include <QAccessibilityHints>
#endif
void f()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    p.high = QGuiApplication::styleHints()->accessibility()->contrastPreference() == Qt::ContrastPreference::HighContrast;
#endif
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
#else
    QTest::defaultTryTimeout.store(5s);
#endif
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    QThread::currentThread()->isCurrentThread();
}
'''}, []),

    ("a test waiting with QTRY_COMPARE and no testtime.h (5 s on Qt 6.8)", {"tst_c.cpp": r'''
#include <QTest>
void f() { QTRY_VERIFY_WITH_TIMEOUT(a(), 100); QTRY_COMPARE(b(), 2); }
''', "tst_d.cpp": r'''
#include "testtime.h"
#include <QTest>
void f() { QTRY_VERIFY(a()); }
'''}, [("ERROR", 'QTRY_COMPARE without a timeout and no #include "testtime.h"')]),

    ("run 6: tst_deployment's regex ended early at )\"", {"tst_b.cpp": r'''
void f()
{
    static const QRegularExpression value(QStringLiteral(R"(\bs\.value\(QStringLiteral\("(\w+)"\)\))"));
}
'''}, [("ERROR", "end early"), ("ERROR", "newline inside a string literal")]),

    ("run 6: a raw string left a test without its meta-object", {"tst_c.cpp": r'''
class TestC : public QObject
{
    Q_OBJECT
private slots:
    void t()
    {
        QJsonDocument::fromJson(R"({"apiKey": "a",
                "list": []})");
    }
};
#include "tst_c.moc"
'''}, [("ERROR", "raw string literal in a file moc reads")]),

    ("run 7: tst_widgets' fonts key, a plain literal that still ended early", {"tst_d.cpp": r'''
void f()
{
    {
        QFile f(windows.filePath("fonts-key.json"));
        f.write("{ \"Inter Variable (TrueType": "C:\\old\\Inter.ttf", "Arial (TrueType)": "arial.ttf" })");
    }
}
'''}, [("ERROR", "JSON outside a string"), ("ERROR", "newline inside a string literal")]),

    ("run 7: tst_windowlook called the private slot Osd::show", {"osd.h": r'''
class Osd : public QObject
{
    Q_OBJECT
public:
    explicit Osd(QObject *parent = nullptr);
    QQuickWindow *window() const;
private slots:
    void show(const QString &kind, double value, bool muted, const QString &label);
private:
    int m_x = 0;
};
''', "host.h": r'''
class Host : public QObject
{
public:
    Osd *osd() const { return m_osd; }
private:
    Osd *m_osd = nullptr;
};
''', "tst_e.cpp": r'''
void f(Host *m_host)
{
    m_host->osd()->show(QStringLiteral("volume"), 0.5, false, QString());
    Osd *o = m_host->osd();
    o->show(QString(), 1, false, QString());
    o->window()->show();
}
'''}, [("WARN", "Osd::show is private")]),

    # And what must stay quiet: ternaries, macros and prefixes after
    # literals, user-defined literals, invokeMethod, public calls.
    ("clean code stays quiet", {"osd.h": r'''
class Osd : public QObject
{
    Q_OBJECT
public:
    QQuickWindow *window() const;
private slots:
    void show(const QString &kind);
};
''', "tst_ok.cpp": r'''
void f(bool b, Osd *o)
{
    const char *s = b ? "dark" : "light";
    qputenv("QT_QPA_PLATFORM", "offscreen:configfile=" TEST_SOURCE "/x.json");
    auto t = u"x"_s;
    auto w = "a" u"b";
    printf("%" PRIu64 "\n", 1);
    QVERIFY(QMetaObject::invokeMethod(o, "show", Q_ARG(QString, QString())));
    o->window()->show();
}
extern "C" int g();
'''}, []),
]

# The build wiring: each case a small repository (path -> text) that
# check_build() reads as a whole. BUILD_BASE is in every case: a library, a
# QML module, a test and its run - all wired up.
BUILD_BASE = {
    "core/lib/CMakeLists.txt": """
qt_add_library(lib STATIC a.cpp a.h)  # b.cpp (a comment, not a source)
target_include_directories(lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
qt_add_qml_module(lib URI Lib QML_FILES Main.qml "Tile.qml")
""",
    "core/lib/a.h": "#pragma once\nclass A : public QObject\n{\n    Q_OBJECT\n};\n",
    "core/lib/a.cpp": '#include "a.h"\n#include "inline.h"\n#include "rep_windows_1_0_replica.h"\n',
    "core/lib/inline.h": "#pragma once\ninline int one() { return 1; }\n",
    "core/lib/Main.qml": "import QtQuick\nItem { Tile {} }\n",
    "core/lib/Tile.qml": "import QtQuick\nItem {}\n",
    "sdk/interfaces/windows_1_0.rep": "class Windows {}\n",
    "tests/CMakeLists.txt": """
cmake_language(DEFER CALL ushellnt_finish_tests) # cmake/UShellNTTests.cmake
qt_add_executable(tst_a tst_a.cpp)
add_test(NAME a COMMAND tst_a)
""",
    "tests/tst_a.cpp": '#include "a.h"\n#include "tst_a.moc"\n'
                       'static const bool h = qEnvironmentVariable("USHELLNT_HERMETIC") == "1";\n',
    "cmake/UShellNTTests.cmake": """
function(ushellnt_finish_tests)
    list(APPEND _env "USHELLNT_HERMETIC=1")
endfunction()
""",
}

# The editions check (check_editions): two GitHub-only features, the doc
# naming both.
EDITION_H = """namespace Edition {
inline constexpr QLatin1StringView githubOnly[] = {
    QLatin1StringView("explorer-taskband"),
    QLatin1StringView("fonts-install"),
};
}
"""
EDITION_DOC = """# The editions

| 7 | Explorer's taskband | Refused | Gated (`explorer-taskband`) |

## The GitHub edition

- **Today**: #7.
  - `fonts-install`: installs.

## Questions for Microsoft
"""

# The administrator's template check (check_policy_template): one value
# read, its policy, its strings.
POLICY_CODE = ('void read(QSettings &s)\n{\n'
               '    flag(s.value(QStringLiteral("LockLayout")));\n}\n')
POLICY_ADMX = """<?xml version="1.0" encoding="utf-8"?>
<policyDefinitions revision="1.0" schemaVersion="1.0"
                   xmlns="http://schemas.microsoft.com/GroupPolicy/2006/07/PolicyDefinitions">
  <categories><category name="c" displayName="$(string.Cat)" /></categories>
  <policies>
    <policy name="LockLayout" class="Both" displayName="$(string.Lock)"
            key="Software\\Policies\\uShellNT" valueName="LockLayout">
      <parentCategory ref="c" />
    </policy>
  </policies>
</policyDefinitions>
"""
POLICY_EXTRA = """<policy name="OldOne" class="Machine" displayName="$(string.Lock)"
            key="Software\\Policies\\uShellNT" valueName="OldOne" />
"""
POLICY_ADML = """<?xml version="1.0" encoding="utf-8"?>
<policyDefinitionResources revision="1.0" schemaVersion="1.0"
                           xmlns="http://schemas.microsoft.com/GroupPolicy/2006/07/PolicyDefinitions">
  <resources><stringTable><string id="Cat">Cat</string><string id="Lock">Lock</string></stringTable></resources>
</policyDefinitionResources>
"""

LISTING_GOOD = """
# Store listing (en-US)

## Product name

\u00b5ShellNT

## Short description

Light and quick.

## Description

Plugins you choose.

## Features

1. A dock.
2. Widgets.

## Keywords

dock, taskbar

## What's new in 1.0

The first release.
"""

BUILD_TESTS = [
    ("build: a wired-up repository stays quiet", {}, []),
    ("build: a .cpp no CMakeLists lists", {"core/lib/b.cpp": '#include "a.h"\n'},
     [("ERROR", "not compiled")]),
    ("build: an #include of a file that is nowhere", {"core/lib/inline.h": '#pragma once\n#include "nothere.h"\n'},
     [("ERROR", '"nothere.h": no such file')]),
    ("build: a header found only in another target's folder", {
        "core/other/CMakeLists.txt": "qt_add_library(other STATIC o.cpp)\n",
        "core/other/o.cpp": '#include "util.h"\n',
        "core/other/util.h": "#pragma once\n",
        "plugins/p/CMakeLists.txt": "qt_add_plugin(p p.cpp)\n",
        "plugins/p/p.cpp": '#include "util.h"\n'},
     [("WARN", "only at core/other/util.h")]),
    ("build: a replica of an interface with no .rep", {"tests/tst_a.cpp": '#include "rep_audio_1_0_replica.h"\n'},
     [("ERROR", "sdk/interfaces/audio_1_0.rep does not exist")]),
    ("build: a test nothing builds", {"tests/tst_b.cpp": "int main() {}\n"},
     [("ERROR", "no qt_add_executable")]),
    ("build: a test built but never run", {"tests/CMakeLists.txt": "qt_add_executable(tst_a tst_a.cpp)\n"},
     [("ERROR", "no add_test runs it")]),
    ("build: a Q_OBJECT header no target lists", {
        "core/lib/w.h": "#pragma once\nclass W : public QObject\n{\n    Q_OBJECT\n};\n",
        "core/lib/inline.h": '#pragma once\n#include "w.h"\n'},
     [("ERROR", "AUTOMOC never runs moc on it")]),
    ("build: a QML type used by name, not in QML_FILES", {
        "core/lib/Main.qml": "import QtQuick\nItem { Tile {} Badge {} }\n",
        "core/lib/Badge.qml": "import QtQuick\nItem {}\n"},
     [("ERROR", "not in the module's QML_FILES")]),
    ("build: an add_test without the suite-wide test environment", {
        "core/lib/CMakeLists.txt": BUILD_BASE["core/lib/CMakeLists.txt"] + "add_test(NAME lib-runs COMMAND lib)\n"},
     [("ERROR", "add_test lib-runs outside the suite-wide test environment")]),
    ("build: a test environment without USHELLNT_HERMETIC", {
        "cmake/UShellNTTests.cmake": "function(ushellnt_finish_tests)\nendfunction()\n"},
     [("ERROR", 'sets "USHELLNT_HERMETIC=1"')]),
    ("build: a test that unsets USHELLNT_HERMETIC", {
        "tests/tst_a.cpp": '#include "a.h"\n#include "tst_a.moc"\nvoid f() { qunsetenv("USHELLNT_HERMETIC"); }\n'},
     [("ERROR", "never sets or removes USHELLNT_HERMETIC")]),
    ("build: a Shape with jagged edges (the bar's sound icon)", {
        "core/lib/Tile.qml": "import QtQuick\nimport QtQuick.Shapes\nItem {\n"
                             "    Shape { preferredRendererType: Shape.CurveRenderer; ShapePath {} }\n"
                             "    Shape { ShapePath {} }\n}\n"},
     [("ERROR", "a Shape without preferredRendererType")]),
    ("build: right-button TapHandlers that hear a finger's tap (the clock's menu over its card)", {
        "core/lib/Tile.qml": "import QtQuick\nItem {\n"
                             "    TapHandler { acceptedButtons: Qt.RightButton; onTapped: menu() }\n"
                             "    TapHandler { acceptedButtons: Qt.LeftButton | Qt.RightButton; onTapped: menu() }\n"
                             "    TapHandler {\n        acceptedButtons: Qt.MiddleButton\n"
                             "        acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen\n    }\n"
                             "    TapHandler { acceptedButtons: Qt.MiddleButton; acceptedDevices: PointerDevice.Mouse }\n}\n"},
     [("ERROR", "hears a finger's taps too")]),
    ("build: a QML object with two Component.onCompleted (Popover.qml after fork 141)", {
        "core/lib/Tile.qml": "import QtQuick\nItem {\n    Component.onCompleted: a()\n"
                             "    Item { Component.onCompleted: b() }\n    onWidthChanged: c()\n"
                             "    Component.onCompleted: { d() }\n}\n"},
     [("ERROR", "Component.onCompleted set twice in one object (also line 3)")]),
    ("build: a menu opened straight from createObject that never goes (WidgetSlot's tile menu)", {
        "core/lib/Tile.qml": "import QtQuick\nimport QtQuick.Controls\nItem {\n    id: tile\n"
                             "    MouseArea { onClicked: tileMenu.createObject(tile, { at: 1 }).popup() }\n"
                             "    TapHandler { onTapped: other.createObject(tile).open() }\n"
                             "    Component {\n        id: tileMenu\n        Menu {\n"
                             "            MenuItem { text: \"destroy() in a string\" } // destroy() in a comment\n"
                             "        }\n    }\n}\n"},
     [("WARN", "tileMenu.createObject(...).popup() and its object never destroys itself"),
      ("WARN", "other.createObject(...).open()")]),
    ("build: a click in a plugin that neither Narrator nor the keyboard reaches", {
        "plugins/x.widget.a/A.qml": "import QtQuick\nItem {\n    Rectangle {\n"
                                    "        MouseArea { anchors.fill: parent; onClicked: go() }\n    }\n"
                                    "    Item {\n        TapHandler { onTapped: other() }\n    }\n}\n"},
     [("WARN", "MouseArea that acts on a click"), ("WARN", "TapHandler that acts on a click")]),
    ("build: clicks with a role, keys, keyboardActivate, a right button or a reason stay quiet", {
        "plugins/x.widget.a/A.qml": "import QtQuick\nItem {\n    function keyboardActivate(from) { go() }\n"
                                    "    TapHandler { onTapped: go() }\n"
                                    "    Rectangle {\n        Accessible.role: Accessible.Button\n"
                                    "        MouseArea { anchors.fill: parent; onClicked: go() }\n    }\n"
                                    "    Item {\n        activeFocusOnTab: true\n        TapHandler { onTapped: go() }\n    }\n"
                                    "    Item {\n        TapHandler { acceptedButtons: Qt.RightButton; onTapped: menu()\n"
                                    "            acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen }\n    }\n"
                                    "    Item {\n        // a11y: Esc closes it too\n"
                                    "        TapHandler { onTapped: close() }\n    }\n}\n"},
     []),
    ("build: a menu that destroys itself when closed, or one kept to destroy later, stays quiet", {
        "core/lib/Tile.qml": "import QtQuick\nimport QtQuick.Controls\nItem {\n    id: tile\n"
                             "    MouseArea { onClicked: tileMenu.createObject(tile).popup() }\n"
                             "    function show() { const m = kept.createObject(tile); m.open(); return m }\n"
                             "    Component {\n        id: tileMenu\n        Menu {\n"
                             "            onClosed: destroy(1000)\n            MenuItem {}\n        }\n    }\n}\n"},
     []),
    ("build: a Qt newer than the Windows build's asked for", {
        "CMakeLists.txt": "find_package(Qt6 6.8 REQUIRED COMPONENTS Core)\n"
                          "qt_standard_project_setup(REQUIRES 6.10)\n",
        "core/lib/CMakeLists.txt": BUILD_BASE["core/lib/CMakeLists.txt"] + "find_package(Qt6 6.9 COMPONENTS Gui)\n"},
     [("ERROR", "qt_standard_project_setup asks for Qt 6.10"), ("ERROR", "find_package asks for Qt 6.9")]),
    ("build: a test that sets USHELLNT_HERMETIC for a child", {
        "tests/tst_a.cpp": '#include "a.h"\n#include "tst_a.moc"\n'
                           'void f(QProcessEnvironment e) { e.insert(QStringLiteral("USHELLNT_HERMETIC"), "0"); }\n'},
     [("ERROR", "never sets or removes USHELLNT_HERMETIC")]),
    ("build: a .qml naming a function with a word Qt 6.8 reserves (AiUsage.qml's short)", {
        "core/lib/Tile.qml": "import QtQuick\nItem {\n    property int count: 0\n"
                             "    function short(n) { return String(n) }\n"
                             "    readonly property string label: short(count)\n}\n"},
     [("ERROR", '"short" as a name: a reserved word')]),
    ("build: those words as types, after a dot, in strings and comments stay quiet", {
        "core/lib/Tile.qml": "import QtQuick\nItem {\n    id: tile\n    property int count: 0\n"
                             "    property list<double> sizes\n    signal wheeled(int steps)\n"
                             "    function fit(n: int): int { return n } // a short note\n"
                             "    readonly property string name: tile.short + \"short(\" + row.long\n"
                             "    property var row: ({ short: \"kb\", long: \"keyboard\" })\n}\n"},
     []),
    ("build: a colour written into a widget's QML (warned: high contrast cannot change it)", {
        "plugins/p/Widget.qml": "import QtQuick\nText {\n    color: \"#3b9ae1\"\n}\n"},
     [("WARN", "colour #3b9ae1 written into a widget")]),
    ("build: a doc telling the user a command the shell does not answer", {
        "core/host/host.cpp": 'QString f(const QString &cmd) { if (cmd == QLatin1String("cleanup")) return {}; return {}; }\n',
        "docs/guide.md": "Run `ushellnt msg cleanup now`, then `ushellnt msg reset-layout`.\n"},
     [("WARN", '"ushellnt msg reset-layout" is not a command')]),
    ("build: doc commands the shell or the console client answers stay quiet", {
        "core/host/host.cpp": 'QString f(const QString &cmd) { if (cmd == QLatin1String("cleanup")) return {}; return {}; }\n',
        "README.md": "`ushellnt msg cleanup` lists it; `ushellnt msg restore-taskbar` works with no shell.\n",
        "docs/research/other.md": "Their `ushellnt msg whatever` is not ours.\n"},
     []),
    ("build: a widget colour kept out of high contrast, or in a comment, stays quiet", {
        "plugins/p/Widget.qml": "import QtQuick\nText {\n    // the old \"#3b9ae1\"\n"
                                "    color: Theme.highContrast ? Theme.colors.text : \"#3b9ae1\"\n"
                                "    property color orb: \"#7fd8ff\" // never shown in high contrast\n"
                                "    property color plain: Theme.colors.accent\n}\n",
        "core/lib/Tile.qml": "import QtQuick\nRectangle {\n    color: \"#202020\"\n}\n"},
     []),
    ("build: a shortcut in the table with no row in docs/shortcuts.md", {
        "core/host/CMakeLists.txt": "qt_add_library(host STATIC shortcuts.cpp)\n",
        "core/host/shortcuts.cpp": "const QList<Entry> g_table = {\n    {\"palette\", \"Ctrl+Alt+Shift+Space\", S::Global},\n"
                                   "    {\"newKey\", \"Ctrl+Alt+Shift+N\", S::Global},\n};\n",
        "docs/shortcuts.md": "| `palette` | Ctrl+Alt+Shift+Space |\n"},
     [("ERROR", 'shortcut "newKey" has no row')]),
    ("build: every shortcut in docs/shortcuts.md stays quiet", {
        "core/host/CMakeLists.txt": "qt_add_library(host STATIC shortcuts.cpp)\n",
        "core/host/shortcuts.cpp": "const QList<Entry> g_table = {\n    {\"palette\", \"Ctrl+Alt+Shift+Space\", S::Global},\n};\n"
                                   "const QList<AltGr> g_altGr = {\n    {Qt::Key_A, false, \"x\"},\n};\n",
        "docs/shortcuts.md": "| `palette` | Ctrl+Alt+Shift+Space |\n"},
     []),
    ("build: PowerShell 7 syntax in a tools script (Windows PowerShell 5.1 runs them)", {
        "tools/a.ps1": "$v = $x ?? 'none'\n$n = $obj?.Name\n$s = $ok ? 'yes' : 'no'\n"
                       "git status && echo done\n1..3 | ForEach-Object -Parallel { $_ }\n"
                       "Set-Content a.txt 'x' -Encoding utf8NoBOM\n"},
     [("ERROR", '"??" (null-coalescing)'), ("ERROR", '"?." / "?["'), ("ERROR", "(ternary)"),
      ("ERROR", '"&&" / "||"'), ("ERROR", '"-Parallel"'), ("ERROR", '"utf8NoBOM"')]),
    ("build: 5.1 syntax, and PowerShell 7 look-alikes in strings and comments, stay quiet", {
        "tools/b.ps1": "# a ?? b, c ? d : e && f\n<# x || y #>\n$list | ? { $_ -gt 1 } | % { $_ }\n"
                       "Write-Host \"done && ok: $($a.Count)\"\n$t = 'it''s ?? fine'\n"
                       "$h = @\"\nok ? yes : no\n\"@\n[Math]::Max(1, 2)\nif ($a -and $b) { 'C:\\x' }\n"},
     []),
    ("build: a tools script with a non-ASCII character and no BOM", {
        "tools/c.ps1": "$name = '\u00b5ShellNT'\n"},
     [("ERROR", "without a UTF-8 BOM")]),
    ("build: a policy value read with no ADMX policy, an ADMX value not read, an ADML short of a string", {
        "core/host/policy.cpp": POLICY_CODE.replace("}\n", '    flag(s.value(QStringLiteral("NewOne")));\n}\n'),
        "packaging/policy/uShellNT.admx": POLICY_ADMX.replace("</policies>", POLICY_EXTRA + "</policies>"),
        "packaging/policy/en-US/uShellNT.adml": POLICY_ADML.replace('<string id="Lock">Lock</string>', ""),
        "docs/deployment.md": "`LockLayout`\n"},
     [("ERROR", '"NewOne" is read but has no policy'), ("ERROR", 'the template sets "OldOne"'),
      ("ERROR", 'no string "Lock"'), ("WARN", "`NewOne` is not in docs/deployment.md")]),
    ("build: policy.cpp, the ADMX and its ADML agree, stays quiet", {
        "core/host/policy.cpp": POLICY_CODE,
        "packaging/policy/uShellNT.admx": POLICY_ADMX,
        "packaging/policy/en-US/uShellNT.adml": POLICY_ADML,
        "docs/deployment.md": "| `LockLayout` | DWORD |\n"},
     []),
    ("build: an edition name asked with a typo, one listed that gates nothing, the doc out of step", {
        "core/common/edition.h": EDITION_H,
        "core/host/fonts.cpp": 'if (!Edition::allows(QLatin1StringView("font-install")))\n    return;\n',
        "plugins/p/P.qml": 'Item { visible: Shell.editionAllows("explorer-taskband") }\n',
        "docs/store-compliance.md": EDITION_DOC.replace("  - `fonts-install`: installs.\n",
                                                         "  - `kiosk-policies`: writes.\n")},
     [("ERROR", '"font-install" is not in core/common/edition.h'), ("ERROR", '"fonts-install" is GitHub-only but nothing'),
      ("ERROR", 'GitHub-only "fonts-install"'), ("ERROR", '"kiosk-policies" is named GitHub-only here')]),
    ("build: editions in step with the doc and the code, stays quiet", {
        "core/common/edition.h": EDITION_H,
        "core/host/fonts.cpp": 'if (!Edition::allows(QLatin1StringView("fonts-install")))\n    return;\n',
        "plugins/p/P.qml": 'Item { visible: Shell.editionAllows("explorer-taskband") }\n',
        "tests/tst_a.cpp": BUILD_BASE["tests/tst_a.cpp"]
                           + 'const bool f = Edition::allows(QLatin1StringView("fonts-install"));\n',
        "docs/store-compliance.md": EDITION_DOC},
     []),
    ("build: a Store listing past Partner Center's limits, with a trademark and the wrong name", {
        "packaging/store/listing-en.md": LISTING_GOOD.replace("\u00b5ShellNT\n", "Windows Shell\n")
            .replace("Light and quick.", "x" * 1001)
            .replace("dock, taskbar", "dock, taskbar, a, b, c, d, e, f, a search term well past thirty characters")
            .replace("2. Widgets.", "2. " + "y" * 201)
            .replace("Plugins you choose.", "Glass as in Aero."),
        "docs/privacy.md": "No telemetry, and no Mica either.\n"},
     [("ERROR", '"short" text is 1001 characters'), ("ERROR", 'is not the reserved "\u00b5ShellNT"'),
      ("ERROR", 'may not contain "Windows"'), ("ERROR", "search terms: Partner Center takes at most 7"),
      ("ERROR", "characters: at most 30"), ("ERROR", "characters: at most 200"),
      ("ERROR", '"Aero" is another company'), ("ERROR", '"Mica" is another company')]),
    ("build: a Store listing in its limits, Polish headings too, stays quiet", {
        "packaging/store/listing-en.md": LISTING_GOOD,
        "packaging/store/listing-pl.md": LISTING_GOOD.replace("## Product name", "## Nazwa produktu")
            .replace("## Short description", "## Kr\u00f3tki opis").replace("## Description", "## Opis")
            .replace("## Features", "## Funkcje").replace("## Keywords", "## S\u0142owa kluczowe")
            .replace("## What's new in 1.0", "## Co nowego w 1.0"),
        "docs/privacy.md": "No telemetry. Fluency in five languages; a metronome is not a trademark.\n"},
     []),
]


MOC_TESTS = [
    ("moc: a slot section cut short by a stray brace (run 20)", r"""
#include <QObject>
class TestM : public QObject
{
    Q_OBJECT
private slots:
    void a()
    {
        auto x = QJsonArray{QJsonObject{{"id", "away"}}}};
        QFile f(name);
        f.open(QIODevice::WriteOnly);
    }
    void b() {}
};
#include "tst_m.moc"
""", [("ERROR", "moc: ")]),
    ("moc: a plugin's IID from a macro, a gadget and a namespace stay quiet", r"""
#include <QObject>
#define My_iid "org.example.My/1"
class Plugin : public QObject
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID My_iid)
public slots:
    void run() {}
};
struct G { Q_GADGET };
namespace N { Q_NAMESPACE }
#include "tst_m.moc"
""", []),
]


def msix_manifest():
    """tools/check-msix-manifest.py, the Store manifest's own check."""
    import importlib.util
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "check-msix-manifest.py")
    spec = importlib.util.spec_from_file_location("check_msix_manifest", path)
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True  # no __pycache__ in tools/
    spec.loader.exec_module(module)
    return module


def verdict(title, rep, expect):
    """Prints how a case went: every expected report there, or none at all."""
    got = [(lv, ln, msg) for lv, _, ln, msg in rep.lines if lv != "NOTE"]
    if expect:
        ok = all(any(lv == want and piece in msg for lv, _, msg in got) for want, piece in expect)
    else:
        ok = not got
    print(("ok    " if ok else "FAIL  ") + title)
    if not ok:
        for lv, ln, msg in got:
            print(f"        line {ln}: {lv}: {msg}")
    return ok


# Cases for NOTE-level reports, which verdict() leaves out: the text of a
# test file and how many findChild notes it gives.
NOTE_TESTS = [
    ("tests: findChild by name (Qt 6.8 misses a Repeater's delegates)", r'''
void f(QObject *bar, QQuickItem *card) {
    QObject *tile = bar->findChild<QObject *>("tile:clock");
    auto all = card->findChildren<QQuickItem *>(QStringLiteral("row"));
}
''', 2),
    ("tests: TestItems, FindDirectChildrenOnly, by type alone and comments stay quiet", r'''
void f(QObject *bar, QObject *host) {
    QObject *tile = TestItems::findChild<QObject *>(bar, "tile:clock");
    QObject *own = bar->findChild<QObject *>("menu", Qt::FindDirectChildrenOnly);
    QTimer *t = host->findChild<QTimer *>();
    // bar->findChild<QObject *>("in a comment")
    const char *s = "x->findChild<QObject *>(\\"in a string\\")";
}
''', 0),
]


def self_test():
    failed = 0
    tmp_notes_dir = tempfile.TemporaryDirectory()
    global tmp_notes
    tmp_notes = tmp_notes_dir.name
    with tempfile.TemporaryDirectory() as tmp:
        for number, (title, files, expect) in enumerate(SELF_TESTS):
            d = os.path.join(tmp, str(number))
            os.makedirs(d)
            for name, body in files.items():
                with open(os.path.join(d, name), "w", encoding="utf-8") as f:
                    f.write(body.lstrip("\n"))
            rep = Report(quiet=True)
            classes, returns = load_classes([os.path.join(d, n) for n in files if n.endswith(".h")])
            for name in files:
                path = os.path.join(d, name)
                check_file(path, rep, {})
                if name.startswith("tst_"):
                    check_test_access(path, open(path, encoding="utf-8").read(), classes, returns, rep)
            failed += not verdict(title, rep, expect)
        for number, (title, files, expect) in enumerate(BUILD_TESTS):
            d = os.path.join(tmp, "build" + str(number))
            for name, body in {**BUILD_BASE, **files}.items():
                os.makedirs(os.path.dirname(os.path.join(d, name)), exist_ok=True)
                with open(os.path.join(d, name), "w", encoding="utf-8") as f:
                    f.write(body.lstrip("\n"))
            rep = Report(quiet=True)
            check_build(d, rep)
            failed += not verdict(title, rep, expect)
    for number, (title, body, want) in enumerate(NOTE_TESTS):
        path = os.path.join(tmp_notes, "tst_note%d.cpp" % number)
        with open(path, "w", encoding="utf-8") as f:
            f.write(body.lstrip("\n"))
        rep = Report(quiet=True)
        check_file(path, rep, {})
        notes = [msg for lv, _, _, msg in rep.lines if lv == "NOTE" and "findChild" in msg]
        ok = len(notes) == want
        print(("ok    " if ok else "FAIL  ") + title)
        if not ok:
            print(f"        {len(notes)} findChild note(s), {want} expected")
        failed += not ok
    moc = find_moc()
    if moc:
        for title, body, expect in MOC_TESTS:
            with tempfile.TemporaryDirectory() as tmp:
                path = os.path.join(tmp, "tst_m.cpp")
                with open(path, "w", encoding="utf-8") as f:
                    f.write(body.lstrip("\n"))
                rep = Report(quiet=True)
                check_moc([path], tmp, rep, moc)
                failed += not verdict(title, rep, expect)
    else:
        print("skip  moc cases: no moc found")
    failed += msix_manifest().self_test()
    print("self-test: " + ("every case as expected" if not failed else f"{failed} case(s) wrong"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
