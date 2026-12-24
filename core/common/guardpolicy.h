// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// The guard's decisions (core/guard/main.cpp, ARCHITECTURE.md "Guard"),
// apart from the processes, so a test can check them: what an exit code
// means, when crashes mean safe mode, whether Windows may start the guard
// again after an update, the command line it does that with.
namespace GuardPolicy {

// What the host's end means.
enum class Outcome {
    Quit,           // the user quit: the guard ends too
    Restart,        // start me again (no crash counted)
    Update,         // a Store update is staged: install it, Windows starts the guard again (no crash counted)
    Config,         // cannot start with this configuration: not retried
    AlreadyRunning, // another shell runs in this session: left be, nothing given back
    Hung,           // the watchdog ended a frozen shell: a crash
    SafeMode,       // start me again in safe mode, as asked (no crash counted)
    Crash,          // anything else
};
Outcome outcome(int exitCode, bool crashExit);

// Whether the guard stays registered for Windows' restart after an update
// (RegisterApplicationRestart) once the shell ended this way: only while it
// goes on starting the shell. After the user quit (and every other way the
// guard ends) an update must not bring back a shell the user closed.
bool keepUpdateRestart(Outcome outcome);

// Whether the guard puts Windows' taskbar back itself when the shell ended
// this way: after a crash, a hang, a quit or a layout it cannot use. Not
// for a restart or an update the shell asked for (the host's own way out
// gave it back already, as on every orderly exit, and a new shell hides it
// again in a moment), not when another shell runs.
bool restoresTaskbar(Outcome outcome);
// Whether that end counts towards safe mode.
bool countsAsCrash(Outcome outcome);

// RegisterApplicationRestart's command line for these arguments: each one
// quoted the way CommandLineToArgvW reads it back - a quote inside escaped,
// backslashes before a quote (and at the end: "C:\dir\") doubled.
QString restartCommandLine(const QStringList &args);

// How the guard was asked to start: its arguments without "--safe-mode"
// (and "--blame <id>", the guard's own for one start) - those are never
// the host's arguments for good, or every restart would be in safe mode -
// and whether this start is in safe mode ("--safe-mode" given).
struct StartRequest
{
    QStringList hostArgs;
    bool safeMode = false;
};
StartRequest startRequest(const QStringList &args);

// The way out that works whatever the shell shows: Ctrl+Alt+Shift+F11, a
// key the guard itself holds (RegisterHotKey), so neither a broken layout
// nor a rebound key can take it away. It asks the running shell to start
// again in safe mode (`msg safe-mode`).
inline constexpr char kSafeModeKey[] = "Ctrl+Alt+Shift+F11";

// What the guard tells the user when it ends with no shell (gives up,
// cannot start it, cannot use the layout): `what` happened, that Windows'
// taskbar is back, and the ways to go on - start uShellNT again from the
// Start menu, `ushellnt restore-taskbar` in Win+R should the taskbar still
// be missing, and where guard.log is (`stateDir`).
QString strandedNote(const QString &what, const QString &stateDir);

// Whether the guard may show that note in a message box: never in a test
// run (USHELLNT_HERMETIC=1, an offscreen QPA platform, or
// USHELLNT_GUARD_QUIET set), where nobody would click it away.
bool mayShowMessage();

// Crashes and when they mean safe mode. In memory only: a new sign-in (a
// new guard) starts from nothing, and they decay - a run of 30 s or more
// ends a streak of quick crashes, crash or not, and only the last 10
// minutes' crashes count towards the other rule.
class CrashCounter
{
public:
    static constexpr qint64 kQuickMs = 30000;              // a crash this soon after the start is "quick"
    static constexpr int kQuickForSafeMode = 3;            // ... in a row
    static constexpr int kInWindowForSafeMode = 5;         // or this many in
    static constexpr qint64 kWindowMs = 10 * 60 * 1000;    // ten minutes

    // A crash after `uptimeMs` at `now` (ms since the epoch, the wall clock:
    // a long sleep ends the window; a crash recorded after `now` - the clock
    // was set back - is dropped): true when the next start should be in
    // safe mode.
    bool crashed(qint64 uptimeMs, qint64 now);
    // A run that ended without a crash (a restart asked for).
    void ranCleanly(qint64 uptimeMs);
    // Safe mode started: counted from nothing again.
    void reset();

    int quick() const { return m_quick; }
    int recent(qint64 now) const;

private:
    int m_quick = 0;
    QList<qint64> m_times; // the last ten minutes' crashes
};

} // namespace GuardPolicy
