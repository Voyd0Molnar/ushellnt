#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""What a ctest run came to, short enough for one screen.

Reads the build folder's ctest results (ctest.xml from --output-junit, and
Testing/Temporary/LastTest.log for the whole output of every test), writes
<build>/failures.txt - one block per failed test: its name, the first
failure line, the Actual/Expected lines under it and where it failed,
relative to the source tree - and prints that file, then the slowest tests.
<build>/failures-full.txt has the same failures with nothing cut: every
FAIL!/QFATAL line whole, the lines up to where it failed, and the test's
last messages (QWARN/QINFO/QDEBUG) before it.

  python tools/test-summary.py <build folder> [source folder] [--slowest N]

Exit status 0 whatever the tests did: ctest's own status is the run's.
"""

import os
import re
import sys
import xml.etree.ElementTree as ET

WIDTH = 160

# A Qt Test failure (FAIL!, a crash, an unexpected pass) or a fatal message.
FIRST = re.compile(r"^(FAIL!|QFATAL|XPASS|Totals:.*[1-9]\d* failed)")
# Lines that carry the cause when a test is not a Qt Test program (a ctest
# regular expression, a tool's own message).
CAUSE = re.compile(r"(?i)(error|problem|failed|not found|cannot|timeout|exception|crash)")
# Where: Qt on Windows writes "path(123) : failure location", elsewhere
# "Loc: [path(123)]".
LOC_WIN = re.compile(r"^\s*(.+\(\d+\))\s*:\s*failure location")
LOC_QT = re.compile(r"^\s*Loc:\s*\[(.+?)\]")
ACTUAL = re.compile(r"^\s+(Actual|Expected)\b")


def short(text, width=WIDTH):
    text = " ".join(text.split())
    return text if len(text) <= width else text[: width - 3] + "..."


def relative(path, sources):
    """The location without the source tree's own folder, in forward slashes."""
    p = path.replace("\\", "/")
    for root in sources:
        r = root.replace("\\", "/").rstrip("/") + "/"
        if r != "/" and p.lower().startswith(r.lower()):
            return p[len(r):]
    # The VM copies the sources to <build>-src: cut at the copy's name too.
    m = re.search(r"(?i)ushellnt-build-src/(.*)", p)
    return m.group(1) if m else p


def read_log(path):
    """{test name: (output lines, ctest's verdict line, seconds)} from LastTest.log."""
    tests = {}
    if not os.path.isfile(path):
        return tests
    name, lines, verdict, seconds, inside = None, [], "", None, False
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            m = re.match(r"^\d+/\d+ Test: (.+)$", line)
            if m:
                name, lines, verdict, seconds, inside = m.group(1).strip(), [], "", None, False
                continue
            if name is None:
                continue
            if line.startswith("Output:"):
                inside = True
                continue
            if inside and line.startswith("<end of output>"):
                inside = False
                continue
            if inside:
                if not re.match(r"^-{20,}$", line):
                    lines.append(line)
                continue
            m = re.match(r"^Test time =\s*([\d.]+) sec", line)
            if m:
                seconds = float(m.group(1))
                continue
            if line.startswith("Test Passed") or line.startswith("Test Failed") or line.startswith("Test Timeout"):
                verdict = line.strip()
                continue
            if re.match(r'^".+" end time:', line):
                tests[name] = (lines, verdict, seconds)
                name = None
    return tests


def read_junit(path):
    """[(name, failed, seconds, output)] from ctest's --output-junit file."""
    if not os.path.isfile(path):
        return []
    try:
        root = ET.parse(path).getroot()
    except ET.ParseError:
        return []
    out = []
    for case in root.iter("testcase"):
        name = case.get("name", "?")
        status = case.get("status", "")
        failed = status not in ("run", "pass", "passed", "") or case.find("failure") is not None \
            or case.find("error") is not None
        if status in ("disabled", "notrun", "skipped") or case.find("skipped") is not None:
            failed = False
        try:
            seconds = float(case.get("time", "0") or 0)
        except ValueError:
            seconds = 0.0
        text = case.findtext("system-out") or ""
        out.append((name, failed, seconds, text.splitlines()))
    return out


def block(name, lines, verdict, sources):
    """The lines of failures.txt for one failed test."""
    rows = [name]
    first = None
    for i, line in enumerate(lines):
        if FIRST.match(line):
            first = i
            break
    if first is None:
        # Not a Qt Test failure: ctest's verdict, then the first line that
        # names a cause, else the last line the test wrote.
        if verdict and verdict not in ("Test Failed.", "Test Failed"):
            rows.append("  " + short(verdict))
        cause = next((l for l in lines if CAUSE.search(l)), None)
        if cause is None and lines:
            cause = next((l for l in reversed(lines) if l.strip()), None)
        rows.append("  " + short(cause) if cause else "  (no output)")
        return rows
    rows.append("  " + short(lines[first]))
    for line in lines[first + 1: first + 8]:
        if ACTUAL.match(line):
            rows.append("    " + short(line.strip(), WIDTH - 4))
            continue
        m = LOC_WIN.match(line) or LOC_QT.match(line)
        if m:
            rows.append("  at " + relative(m.group(1).strip(), sources))
            break
        if FIRST.match(line) or line.startswith(("PASS", "QINFO", "QDEBUG", "QWARN")):
            break
    return rows


def full_block(name, lines, verdict):
    """The lines of failures-full.txt for one failed test: nothing shortened."""
    rows = [name]
    if verdict:
        rows.append("  ctest: " + verdict)
    firsts = [i for i, line in enumerate(lines) if FIRST.match(line)]
    if not firsts:
        rows.extend("  " + l for l in lines[-25:])
        return rows
    for first in firsts[:5]:
        before = [l for l in lines[max(0, first - 12):first]
                  if l.startswith(("QWARN", "QINFO", "QDEBUG", "QCRITICAL", "QSYSTEM"))]
        rows.extend("  " + l for l in before)
        for line in lines[first:first + 12]:
            rows.append("  " + line)
            if LOC_WIN.match(line) or LOC_QT.match(line):
                break
    return rows


def main(argv):
    args, slowest, rest = [], 10, list(argv[1:])
    while rest:
        a = rest.pop(0)
        if a == "--slowest" and rest and rest[0].isdigit():
            slowest = int(rest.pop(0))
        elif not a.startswith("--"):
            args.append(a)
    if not args:
        print(__doc__.strip())
        return 0
    build = args[0]
    sources = [s for s in args[1:2] if s]
    log = read_log(os.path.join(build, "Testing", "Temporary", "LastTest.log"))
    junit = read_junit(os.path.join(build, "ctest.xml"))

    # The list and the times from the junit file; the log where it is missing.
    results = []
    if junit:
        for name, failed, seconds, text in junit:
            lines, verdict, logged = log.get(name, (text, "", None))
            results.append((name, failed, seconds or logged or 0.0, lines or text, verdict))
    else:
        for name, (lines, verdict, seconds) in log.items():
            results.append((name, not verdict.startswith("Test Passed"), seconds or 0.0, lines, verdict))

    failed = [r for r in results if r[1]]
    rows = []
    if not results:
        rows.append("No test results found in " + build)
    elif not failed:
        rows.append("All %d tests passed." % len(results))
    else:
        rows.append("%d of %d tests failed:" % (len(failed), len(results)))
        for name, _, _, lines, verdict in sorted(failed, key=lambda r: r[0]):
            rows.append("")
            rows.extend(block(name, lines, verdict, sources))

    full = []
    for name, _, _, lines, verdict in sorted(failed, key=lambda r: r[0]):
        full.extend(full_block(name, lines, verdict) + [""])
    with open(os.path.join(build, "failures-full.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(full) + "\n")

    path = os.path.join(build, "failures.txt")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(rows) + "\n")

    print("")
    print("=" * 30 + " test summary (" + path + ")")
    print("\n".join(rows))
    if results and slowest > 0:
        print("")
        print("Slowest tests:")
        for name, _, seconds, _, _ in sorted(results, key=lambda r: -r[2])[:slowest]:
            print("  %7.1f s  %s" % (seconds, name))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
