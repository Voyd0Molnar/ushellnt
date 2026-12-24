// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "hermetic.h"

#include "shellstate.h"

#include <QDir>
#include <QtGlobal>

namespace Hermetic {

bool meansOn(const QByteArray &value)
{
    return value == "1";
}

bool on()
{
    static const bool hermetic = [] {
        const bool yes = meansOn(qgetenv("USHELLNT_HERMETIC"));
        // Never silent (hermetic.h): a shell that leaves the machine alone
        // when nobody meant it to would look broken for no reason.
        if (yes)
            qWarning("USHELLNT_HERMETIC=1: a test run - no program, browser, Settings page, sound, network host, "
                     "taskbar, tray, hotkey or device of this machine is touched");
        return yes;
    }();
    return hermetic;
}

QString path(const QString &name)
{
    if (!on())
        return QString();
    // The state folder now: a test may give each case its own.
    const QDir dir(QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("hermetic")));
    QDir().mkpath(dir.absolutePath());
    return dir.absoluteFilePath(name);
}

QString file(const char *variable, const QString &name)
{
    // Set but empty counts as not set: a test that "clears" a switch with
    // qputenv(name, "") gets the stand-in again, never the real machine.
    const QString own = qEnvironmentVariable(variable);
    if (!own.isEmpty())
        return own;
    return path(name);
}

bool set(const char *variable)
{
    return qEnvironmentVariableIsSet(variable) || on();
}

} // namespace Hermetic
