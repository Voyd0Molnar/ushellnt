// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// The rules windows/1.7's launchWithFiles() holds dropped files to, in the
// part that needs no Windows: what a path must look like before it is
// passed to a program, how it is quoted on that program's command line,
// and which programs are given files at all. WinShell::launchWithFiles
// uses them; tests/tst_droppaths.cpp checks them on every platform.
//
// Every function takes the path with Windows separators (backslashes).

#include <QString>

namespace DropPaths {

// A name Windows keeps for a device in every folder ("C:\x\NUL.txt" is the
// NUL device): CON, PRN, AUX, NUL, COM1-9, LPT1-9, with any extension.
inline bool isDeviceName(const QString &native)
{
    const qsizetype slash = native.lastIndexOf(QLatin1Char('\\'));
    QString name = native.mid(slash + 1);
    const qsizetype dot = name.indexOf(QLatin1Char('.'));
    if (dot >= 0)
        name.truncate(dot);
    name = name.trimmed().toUpper();
    if (name == QLatin1String("CON") || name == QLatin1String("PRN") || name == QLatin1String("AUX")
        || name == QLatin1String("NUL"))
        return true;
    return name.size() == 4 && (name.startsWith(QLatin1String("COM")) || name.startsWith(QLatin1String("LPT")))
           && name.at(3) >= QLatin1Char('1') && name.at(3) <= QLatin1Char('9');
}

// The shape of a path we pass on: absolute on a drive ("C:\...") or a share
// ("\\server\share..."); no quote or control character (it could close the
// quotes it is put in); never "\\?\" or "\\.\" (devices, and no path rules);
// no ':' after the drive's (an alternate data stream); no device name.
// Whether it exists is the caller's question.
inline bool hasDroppableShape(const QString &native)
{
    if (native.isEmpty() || native.size() > 32767)
        return false;
    for (const QChar c : native) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || c == QLatin1Char('"'))
            return false;
    }
    if (native.startsWith(QLatin1String("\\\\?\\")) || native.startsWith(QLatin1String("\\\\.\\")))
        return false;
    const bool drive = native.size() >= 3 && native.at(0).isLetter() && native.at(0).unicode() < 0x80
                       && native.at(1) == QLatin1Char(':') && native.at(2) == QLatin1Char('\\');
    const bool share = native.size() > 2 && native.startsWith(QLatin1String("\\\\")) && native.at(2) != QLatin1Char('\\');
    if (!drive && !share)
        return false; // relative, "-x", "/x": not a path we pass on
    if (native.indexOf(QLatin1Char(':'), drive ? 2 : 0) >= 0)
        return false;
    return !isDeviceName(native);
}

// One argument as CommandLineToArgvW and the C runtime read it back: in
// quotes (the path has none of its own), its trailing backslashes doubled
// so the closing quote stays a quote ("C:\" -> "C:\\").
inline QString quotedArgument(const QString &native)
{
    qsizetype trailing = 0;
    while (trailing < native.size() && native.at(native.size() - 1 - trailing) == QLatin1Char('\\'))
        ++trailing;
    return QLatin1Char('"') + native + QString(trailing, QLatin1Char('\\')) + QLatin1Char('"');
}

// Files are handed only to a program itself. A .cmd or .bat would be run
// by cmd.exe, which expands %NAME% and reads ^ even inside the quotes - a
// file called "%PATH%.txt" or "a^&b.txt" would become something else.
inline bool isProgram(const QString &native)
{
    return native.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive);
}

} // namespace DropPaths
