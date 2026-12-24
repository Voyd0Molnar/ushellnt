// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "rescue.h"

#include "leftovers.h"
#include "taskbar.h"

namespace Rescue {

bool handles(const QString &command)
{
    return command == QLatin1String("restore-taskbar");
}

Result restoreTaskbar(const Ask &ask)
{
    QString output;
    switch (ask({QStringLiteral("taskbar"), QStringLiteral("give-back")}, &output)) {
    case Answer::Done:
        return {0, output};
    case Answer::Failed:
        return {1, output.isEmpty() ? QStringLiteral("µShellNT refused") : output};
    case Answer::NoAnswer:
        // Frozen: only the taskbar, and its record cleared so the shell
        // does not hide it again if it wakes.
        Taskbar::restore();
        return {0, QStringLiteral("µShellNT is not answering. Windows' taskbar is back. If the shell stays frozen, "
                                  "end ushellnt.exe in Task Manager (Ctrl+Shift+Esc): its guard starts it again.")};
    case Answer::NotRunning:
        break;
    }
    const QStringList given = Leftovers::giveBack();
    // Shown even with no record (an uninstalled package took it along):
    // harmless when the taskbar is on screen already.
    Taskbar::restore();
    if (given.isEmpty())
        return {0, QStringLiteral("µShellNT is not running and left nothing behind; Windows' taskbar was asked to show. "
                                  "If it is still missing, restart Windows Explorer in Task Manager (Ctrl+Shift+Esc).")};
    return {0, QStringLiteral("µShellNT is not running. Given back: %1.").arg(given.join(QStringLiteral(", ")))};
}

} // namespace Rescue
