// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

#include <functional>

// `ushellnt restore-taskbar`: the way back to Windows' own taskbar that
// works whatever state the shell is in - typed in Win+R (the Run box needs
// no taskbar), a command prompt, or the GitHub edition's
// "Restore-taskbar.cmd". Answered by the console client (ushellnt-msg),
// never only by the shell:
//
// - The shell answers: it gives the taskbar back until it restarts
//   (`msg taskbar give-back`), whatever the layout says. Refused in kiosk
//   mode - the administrator's lock has its own way out, the code.
// - The shell runs but does not answer (frozen): the client shows the
//   taskbar itself and clears the record, so the frozen shell does not hide
//   it again should it wake (Taskbar::keepHidden only hides while the
//   record is there). Nothing else is touched - the shell may still wake.
// - No shell runs (both the shell and its guard were killed, the guard gave
//   up, a crash at sign-in): everything a shell gone for good leaves comes
//   back (Leftovers::giveBack: the taskbar and its auto-hide setting, the
//   a mode's power plan, hidden windows), and the taskbar
//   is shown even if no record says it was hidden (the record went with an
//   uninstalled package, or the state folder was deleted).
namespace Rescue {

bool handles(const QString &command);

// What asking the running shell gave, as Control::ask says it (the client
// maps one onto the other; kept apart so the tests need no pipe).
enum class Answer { Done, Failed, NotRunning, NoAnswer };
using Ask = std::function<Answer(const QStringList &args, QString *output)>;

struct Result
{
    int exitCode = 0; // 0 the taskbar is back, 1 refused
    QString message;
};

// Does it: `ask` talks to the running shell.
Result restoreTaskbar(const Ask &ask);

} // namespace Rescue
