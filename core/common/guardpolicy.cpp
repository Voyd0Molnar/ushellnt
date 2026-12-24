// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "guardpolicy.h"

#include "hermetic.h"
#include "shellstate.h"

namespace GuardPolicy {

Outcome outcome(int exitCode, bool crashExit)
{
    if (crashExit)
        return Outcome::Crash;
    switch (exitCode) {
    case ShellState::kExitQuit:
        return Outcome::Quit;
    case ShellState::kExitRestart:
        return Outcome::Restart;
    case ShellState::kExitUpdate:
        return Outcome::Update;
    case ShellState::kExitConfig:
        return Outcome::Config;
    case ShellState::kExitRunning:
        return Outcome::AlreadyRunning;
    case ShellState::kExitHung:
        return Outcome::Hung;
    case ShellState::kExitSafeMode:
        return Outcome::SafeMode;
    default:
        return Outcome::Crash;
    }
}

bool keepUpdateRestart(Outcome outcome)
{
    return outcome == Outcome::Restart || outcome == Outcome::Update || outcome == Outcome::Hung
           || outcome == Outcome::Crash || outcome == Outcome::SafeMode;
}

bool restoresTaskbar(Outcome outcome)
{
    return outcome == Outcome::Quit || outcome == Outcome::Config || outcome == Outcome::Hung
           || outcome == Outcome::Crash;
}

bool countsAsCrash(Outcome outcome)
{
    return outcome == Outcome::Hung || outcome == Outcome::Crash;
}

StartRequest startRequest(const QStringList &args)
{
    StartRequest r;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString &a = args.at(i);
        if (a == QLatin1String("--safe-mode")) {
            r.safeMode = true;
            continue;
        }
        if (a == QLatin1String("--blame")) {
            ++i; // and its plugin id
            continue;
        }
        if (a.startsWith(QLatin1String("--blame=")))
            continue;
        r.hostArgs << a;
    }
    return r;
}

QString restartCommandLine(const QStringList &args)
{
    QString line;
    for (const QString &arg : args) {
        if (!line.isEmpty())
            line += QLatin1Char(' ');
        line += QLatin1Char('"');
        int backslashes = 0;
        for (const QChar c : arg) {
            if (c == QLatin1Char('\\')) {
                ++backslashes;
                continue;
            }
            if (c == QLatin1Char('"'))
                line += QString(backslashes * 2 + 1, QLatin1Char('\\'));
            else
                line += QString(backslashes, QLatin1Char('\\'));
            line += c;
            backslashes = 0;
        }
        line += QString(backslashes * 2, QLatin1Char('\\'));
        line += QLatin1Char('"');
    }
    return line;
}

bool CrashCounter::crashed(qint64 uptimeMs, qint64 now)
{
    m_quick = uptimeMs < kQuickMs ? m_quick + 1 : 1;
    // A crash "later" than now: the clock was set back since. How long ago
    // it really was is not known; it no longer counts. (Sleep needs nothing:
    // the wall clock goes on while asleep, so a crash before a long sleep
    // is out of the window after it.)
    m_times.removeIf([now](qint64 t) { return t > now || now - t > kWindowMs; });
    m_times.append(now);
    return m_quick >= kQuickForSafeMode || m_times.size() >= kInWindowForSafeMode;
}

void CrashCounter::ranCleanly(qint64 uptimeMs)
{
    if (uptimeMs >= kQuickMs)
        m_quick = 0;
}

void CrashCounter::reset()
{
    m_quick = 0;
    m_times.clear();
}

int CrashCounter::recent(qint64 now) const
{
    int n = 0;
    for (qint64 t : m_times)
        n += t <= now && now - t <= kWindowMs ? 1 : 0;
    return n;
}

QString strandedNote(const QString &what, const QString &stateDir)
{
    return QStringLiteral("%1\n\n"
                          "Windows' own taskbar is back.\n\n"
                          "To try again, start µShellNT from the Start menu. "
                          "Should the taskbar still be missing, press Win+R and run: ushellnt restore-taskbar\n\n"
                          "The details are in guard.log in %2")
        .arg(what, stateDir);
}

bool mayShowMessage()
{
    if (Hermetic::on() || qEnvironmentVariableIsSet("USHELLNT_GUARD_QUIET"))
        return false;
    return !qgetenv("QT_QPA_PLATFORM").startsWith("offscreen");
}

} // namespace GuardPolicy
