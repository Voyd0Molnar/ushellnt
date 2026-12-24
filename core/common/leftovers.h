// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// What a shell that is gone for good may have left on the user's screen,
// given back by whoever outlives it: the guard when it gives up or the host
// cannot start (docs/system-changes.md has the whole list).
//
// - Explorer's taskbar, if hidden by us (Taskbar::restore).
// - Windows the windows provider hid (scratchpads put away, SW_HIDE): their
//   app keeps running with no window on screen. <state>/hidden-windows.txt
//   lists them, one "<handle> <process id>" a line; one comes back only if
//   the handle is still a window of that same process and the record was
//   written since Windows started (a handle number from an earlier boot
//   may name another app's window now). The provider uses the same to show
//   what a crashed run of it left hidden.
// - A mode the shell was in (core/host/modes.cpp, <state>/mode.json): the
//   power plan as it was before - unless the user changed it since - and
//   Windows' presentation settings off. The host does the same at its next
//   start (Modes::restoreAfterCrash); this is for a shell that has none.
// - The bars' room on a desktop without Explorer (core/host/appbar.cpp,
//   <state>/work-area.txt): each monitor's work area is all of it again. With
//   Explorer running it is Explorer's, and only the note goes.
//
// USHELLNT_LEFTOVERS_DRYRUN set: nothing on the screen is touched, the
// records are cleared as they would be - for the tests.
namespace Leftovers {

// Gives back what is left; returns what it gave back ("taskbar", "power plan",
// "presentation settings", "windows", "work area").
QStringList giveBack();

// The shell set a monitor's work area itself (`ours`), or gave it back.
void noteWorkArea(bool ours);

// What undoing a mode's record means with `planNow` the power plan in use:
// the plan to go back to (empty: leave it) and whether presentation
// settings go off.
struct ModeUndo
{
    QString plan;
    bool presentationOff = false;
};
ModeUndo modeUndo(const QByteArray &record, const QString &planNow);

// The hidden windows' record: its path, a line for one window, and the
// windows it names that may be shown again (handles as numbers);
// `stillThat` says whether a handle is still a window of that process (pid
// 0: a line of an older provider, without one). `bootMs` is when Windows
// started (ms since the epoch; 0: not checked).
QString hiddenWindowsFile();
QByteArray hiddenWindowLine(quint64 handle, quint32 pid);
QList<quint64> hiddenWindowsToShow(const QByteArray &record, qint64 recordWrittenMs, qint64 bootMs,
                                   const std::function<bool(quint64 handle, quint32 pid)> &stillThat);
// Shows them (SW_SHOWNA, not activated) and removes the record; returns
// how many came back.
int showHiddenWindows();

} // namespace Leftovers
