// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QStringList>

#include <functional>

// Sign-out, restart and shutdown (docs/system-changes.md, "Sign-out").
//
// Windows asks every top-level window WM_QUERYENDSESSION, then tells it
// WM_ENDSESSION and ends the process soon after - often before Qt's quit
// reaches aboutToQuit, where the shell normally gives things back. So the
// host does it right there, synchronously and fast: the layout's held-back
// write, Explorer's taskbar (shown, its auto-hide setting back), a mode's
// power plan and presentation settings, windows
// a scratchpad hid - the same records the guard reads (core/common/
// leftovers.h), cleared as they are given back, so nothing is given back
// twice at the next start.
//
// Saves are synchronous (QSaveFile), so there is never one "in flight"
// between the two messages: WM_QUERYENDSESSION writes what is held back
// and says yes at once - the shell never holds up a sign-out.
//
// The guard must not start the shell again while the session ends: the
// host ending then is Windows' doing, not a crash.
namespace SessionEnd {

// True once the session is ending: WM_QUERYENDSESSION/WM_ENDSESSION came
// (setEnding), Windows says it is shutting down (SM_SHUTTINGDOWN), or
// USHELLNT_SESSION_ENDING is set (tests).
bool ending();
void setEnding();

// Whether the guard may start the shell again after it ended (a crash, a
// restart asked for): never while the session ends.
inline bool guardMayRestart()
{
    return !ending();
}

// What the host does when the session ends. Each step may be empty.
struct Steps
{
    std::function<void()> flushLayout;     // the layout editor's held-back write
    std::function<void()> stopRehiding;    // nothing hides the taskbar again
    std::function<QStringList()> giveBack; // Leftovers::giveBack by default
};

// Asked whether the session may end (WM_QUERYENDSESSION): marks it ending
// and writes what is held back. Always true - the shell never says no.
bool query(const Steps &steps);

// The session ends (WM_ENDSESSION with wParam TRUE): everything given
// back, at most once per process (later calls return an empty list).
// giveBack runs on its own thread and is waited for at most `budgetMs`:
// Explorer may be busy ending itself, and a call to it must not keep the
// process past the moment Windows ends it anyway. Returns the steps done,
// for the log: "layout", then what giveBack gave back.
QStringList end(const Steps &steps, int budgetMs = 800);

// The session end was cancelled (WM_ENDSESSION with wParam FALSE, another
// app said no): not ending any more, the shell goes on as before.
void cancelled();

// Whether end() has run (tests).
bool done();
// For the tests: forget that end() ran and that the session is ending.
void resetForTest();

} // namespace SessionEnd
