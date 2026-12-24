#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Checks i18n/ushellnt_<lang>.ts against the sources.

Runs Qt's lupdate over the same files the build's ushellnt_lupdate target
reads (the core, the official plugins and themes) on copies of the .ts
files, and fails when:

  - a string in the sources is not in a .ts yet (run the ushellnt_lupdate
    target, then translate it),
  - a .ts holds a string the sources no longer have (obsolete),
  - a string of a language in COMPLETE is untranslated or marked unfinished
    (all four are complete since sync pass 12; a language taken out of
    COMPLETE has its unfinished ones counted, not failed),
  - a translation lacks or adds a %1 / %n of its source,
  - the shell's name is spelled another way than µShellNT (a micro sign,
    U+00B5, not the Greek letter; uShellNT is for paths and
    keys), in a string of the sources or a translation of it.

  python tools/check-translations.py [--lupdate <path to lupdate>]

ctest runs it as translations-up-to-date when Qt's Linguist tools and
Python are there (tests/CMakeLists.txt).
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANGUAGES = ['pl', 'de', 'da', 'ru']  # English is the source language
COMPLETE = {'pl', 'de', 'da', 'ru'}
# What ushellnt_host and ushellnt_theme are built from, as CMakeLists.txt
# gives them to lupdate; the programs' own main files hold no words.
NOT_IN_HOST = {'main.cpp', 'msg.cpp', 'sandbox.cpp'}


def sources():
    files = []
    host = os.path.join(ROOT, 'core', 'host')
    for name in sorted(os.listdir(host)):
        if name.endswith(('.cpp', '.h')) and name not in NOT_IN_HOST:
            files.append(os.path.join(host, name))
    for folder in [os.path.join(host, 'qml'), os.path.join(ROOT, 'core', 'theme')]:
        for name in sorted(os.listdir(folder)):
            if name.endswith(('.cpp', '.h', '.qml')):
                files.append(os.path.join(folder, name))
    for top in ['plugins', 'themes']:
        for dirpath, _, names in os.walk(os.path.join(ROOT, top)):
            for name in sorted(names):
                if name.endswith(('.qml', '.js')):
                    files.append(os.path.join(dirpath, name))
    return files


def messages(path):
    """{(context, source): (numerus, [translations], unfinished)}"""
    out = {}
    for ctx in ET.parse(path).getroot().iter('context'):
        name = ctx.find('name').text
        for m in ctx.iter('message'):
            t = m.find('translation')
            forms = [f.text or '' for f in t.iter('numerusform')] if m.get('numerus') == 'yes' else [t.text or '']
            # The same words may stand twice, told apart by the translators' note.
            note = m.findtext('comment')
            source = m.find('source').text + (' (%s)' % note if note else '')
            out[(name, source)] = (m.get('numerus') == 'yes', forms,
                                                  t.get('type') in ('unfinished', 'obsolete', 'vanished'))
    return out


def placeholders(s):
    return sorted(re.findall(r'%(?:\d|n)', s or ''))


# "uShellNT" on its own, not a part of a path or the reports' folder.
OLD_NAME = re.compile(r'(?<![\\/\w.%])uShellNT(?![\\/\w]| reports)')


def misspelled(s):
    return bool(OLD_NAME.search(s or '')) or '\u03bcShell' in (s or '')


def find_lupdate(given):
    if given:
        return given
    for name in ['lupdate', 'lupdate-qt6']:
        found = shutil.which(name)
        if found:
            return found
    for guess in ['/usr/lib/qt6/bin/lupdate', r'C:\Qt\6.8.3\msvc2022_64\bin\lupdate.exe']:
        if os.path.exists(guess):
            return guess
    sys.exit('lupdate not found: give --lupdate <path>')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--lupdate', help="Qt's lupdate")
    args = parser.parse_args()
    lupdate = find_lupdate(args.lupdate)

    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        copies = []
        for lang in LANGUAGES:
            ts = os.path.join(ROOT, 'i18n', 'ushellnt_%s.ts' % lang)
            if not os.path.exists(ts):
                problems.append('%s: missing' % os.path.relpath(ts, ROOT))
                continue
            copy = os.path.join(tmp, os.path.basename(ts))
            shutil.copy(ts, copy)
            copies.append((lang, ts, copy))
        listing = os.path.join(tmp, 'sources.txt')
        with open(listing, 'w', encoding='utf-8') as f:
            f.write('\n'.join(sources()) + '\n')
        if copies:
            run = subprocess.run([lupdate, '-no-obsolete', '-locations', 'none', '@' + listing, '-ts']
                                 + [c for _, _, c in copies], capture_output=True, text=True)
            if run.returncode != 0:
                sys.exit('lupdate failed:\n' + run.stdout + run.stderr)
            # lupdate skips a file it cannot parse with a warning and still
            # succeeds: its strings then look obsolete. Shown, so the file is
            # named (VM run 12: every [AiUsage] string "obsolete" with Qt
            # 6.8.3's lupdate on Windows, none with a newer one on Linux).
            for line in (run.stdout + run.stderr).splitlines():
                if re.search(r'(?i)\b(error|warning|unexpected|syntax|cannot|could not)\b', line):
                    print('lupdate: ' + line.strip())

        for lang, ts, copy in copies:
            name = os.path.relpath(ts, ROOT)
            before = messages(ts)
            after = messages(copy)
            for key in sorted(set(after) - set(before)):
                problems.append('%s: not in the file yet: [%s] %r' % (name, key[0], key[1]))
            gone = set(before) - set(after)
            for key in sorted(gone):
                problems.append('%s: obsolete: [%s] %r' % (name, key[0], key[1]))
            # Every string of one context gone at once: its file was most
            # likely not read (see lupdate's lines above), not rewritten.
            for context in sorted({k[0] for k in gone}):
                if not any(k[0] == context for k in after):
                    problems.append('%s: every string of [%s] is gone - is %s.qml/.js missing from the sources or '
                                    'unreadable for this lupdate (%s)?' % (name, context, context, lupdate))
            unfinished = 0
            for (context, source), (numerus, forms, open_) in sorted(before.items()):
                if key_gone(context, source, after):
                    continue
                empty = any(not f for f in forms)
                if open_ or empty:
                    unfinished += 1
                    if lang in COMPLETE:
                        problems.append('%s: untranslated: [%s] %r' % (name, context, source))
                if any(misspelled(s) for s in [source] + forms):
                    problems.append("%s: [%s] %r: the name is spelled \u00b5ShellNT" % (name, context, source))
                for f in forms:
                    if f and placeholders(f) != placeholders(source):
                        problems.append('%s: [%s] %r -> %r: placeholders differ' % (name, context, source, f))
            if lang not in COMPLETE:
                print('%s: %d of %d still drafts or untranslated' % (name, unfinished, len(before)))

    if problems:
        print('\n'.join(problems))
        print('%d problem(s). Bring the files up to date: cmake --build <build> --target ushellnt_lupdate' % len(problems))
        return 1
    print('translations up to date')
    return 0


def key_gone(context, source, after):
    return (context, source) not in after


if __name__ == '__main__':
    sys.exit(main())
