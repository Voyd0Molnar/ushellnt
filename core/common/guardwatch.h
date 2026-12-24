// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QStringList>

#include <functional>
#include <memory>

// The host keeps an eye on its guard (ARCHITECTURE.md, "Guard";
// docs/system-changes.md). Killed in Task Manager or crashed, the guard
// would leave the host running unguarded: a later crash of the host left
// the taskbar hidden until the next sign-in.
//
// - The guard tells the host its process id (USHELLNT_GUARD_PID). The host
//   believes it only if that process really is its parent and started
//   before it (a process id is reused once its process is gone), so no
//   other process can pose as the guard.
// - The host waits on that process. Ended while the shell runs - not
//   because the session ends, not while the shell quits - the host starts
//   a new guard 1.5 s later in "adopt" mode (USHELLNT_ADOPT_HOST: the
//   host's process id, checked the same way): that guard starts no shell,
//   it watches the running one and takes over from there (a crash: the
//   taskbar back, the shell started again; quit: it ends too). Its
//   single-instance name is free: the guard that held it is gone. At most
//   3 times in 10 minutes; after that the shell runs on unguarded.
// - Unguarded - started by hand, or the new guard did not take - the
//   host's own crash handler gives the taskbar back as it dies
//   (crashlog.h, setCrashHook): best effort, a crashed process may not
//   manage it.
namespace GuardWatch {

inline constexpr char kGuardPidVar[] = "USHELLNT_GUARD_PID";
inline constexpr char kAdoptVar[] = "USHELLNT_ADOPT_HOST";
inline constexpr char kAdoptSafeModeVar[] = "USHELLNT_ADOPT_SAFE_MODE";

inline constexpr int kRelaunchDelayMs = 1500;
inline constexpr int kMaxRelaunches = 3;
inline constexpr qint64 kRelaunchWindowMs = 10 * 60 * 1000;

// Whether `claimed` may be believed as this process's parent: it is the
// parent Windows recorded and it started no later than this process
// (start times in ms; 0 unknown - not believed).
bool parentMatches(quint32 claimed, quint32 actualParent, qint64 claimedStartMs, qint64 selfStartMs);
// `claimed` if it is this process's parent (parentMatches with what the
// system says), 0 otherwise.
quint32 verifiedParent(quint32 claimed);
// A process id from the environment; 0 when unset or not a number.
quint32 claimedFromEnvironment(const char *var);

// What the host does when its guard ended.
enum class GuardGone {
    Expected, // the session ends or the shell quits: nothing to do
    Relaunch, // a new guard, in adopt mode
    GiveUp,   // it keeps ending: the shell runs on unguarded
};
GuardGone whenGuardEnds(bool sessionEnding, bool quitting, int recentRelaunches);

// Whether a Windows exit code is a crash (an NTSTATUS error or warning),
// the way QProcess decides it for a process it started.
bool looksLikeCrash(quint32 exitCode);

// The host's arguments for a new guard: as the user gave them, without
// what the guard adds for one start (--safe-mode, --blame).
QStringList adoptArguments(const QStringList &hostArgs);

// Whether a guard watches this process right now (read by the crash hook).
bool guarded();
void setGuarded(bool guarded);

// Waits on another process (not a child: QProcess cannot adopt one) and
// calls `ended` once, on this thread, when it ends.
class ProcessWatch : public QObject
{
public:
    explicit ProcessWatch(QObject *parent = nullptr);
    ~ProcessWatch() override;

    // False when the process cannot be opened (gone already).
    bool watch(quint32 pid);
    void stop();
    quint32 pid() const { return m_pid; }

    std::function<void(quint32 exitCode, bool crashed)> ended;

private:
    void finish();

    struct Native;
    std::unique_ptr<Native> m_native;
    quint32 m_pid = 0;
};

// The host's side: watches the guard that started it, starts a new one
// when it vanishes (above).
class HostLink : public QObject
{
public:
    HostLink(const QStringList &hostArgs, bool safeMode, QObject *parent = nullptr);

    // Reads USHELLNT_GUARD_PID and watches that guard; false when there is
    // none to believe (started by hand: nothing to watch).
    bool start();

    // For the tests: what the guard's end leads to now.
    GuardGone decision(bool sessionEnding) const;

private:
    void onGuardEnded(quint32 exitCode);
    void decide();
    void relaunch();
    int recentRelaunches() const;

    QStringList m_args;
    bool m_safeMode = false;
    bool m_quitting = false;
    ProcessWatch m_watch;
    QList<qint64> m_relaunches; // when, ms since the epoch
};

} // namespace GuardWatch
