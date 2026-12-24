// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "guardwatch.h"

#include "sessionend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QLoggingCategory>
#include <QProcess>
#include <QTimer>

#include <atomic>

#ifdef Q_OS_WIN
#  include <QWinEventNotifier>

#  include <windows.h>
#  include <tlhelp32.h>
#else
#  include <cerrno>
#  include <csignal>

#  include <sys/types.h>
#  include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcGuardWatch, "ushellnt.guardwatch")

namespace GuardWatch {

namespace {

std::atomic_bool g_guarded{false};

#ifdef Q_OS_WIN
qint64 startTimeMs(HANDLE process)
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!process || !GetProcessTimes(process, &created, &exited, &kernel, &user))
        return 0;
    ULARGE_INTEGER t;
    t.LowPart = created.dwLowDateTime;
    t.HighPart = created.dwHighDateTime;
    return qint64(t.QuadPart / 10000); // 100 ns units since 1601: fine for comparing
}

quint32 parentOfSelf()
{
    const DWORD self = GetCurrentProcessId();
    DWORD parent = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof entry;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == self) {
                parent = entry.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return quint32(parent);
}
#endif

} // namespace

bool parentMatches(quint32 claimed, quint32 actualParent, qint64 claimedStartMs, qint64 selfStartMs)
{
    if (claimed == 0 || claimed != actualParent)
        return false;
    // The parent id Windows keeps is only a number: once that process is
    // gone, another may get it. The real parent started before its child.
    return claimedStartMs > 0 && selfStartMs > 0 && claimedStartMs <= selfStartMs;
}

quint32 verifiedParent(quint32 claimed)
{
    if (claimed == 0)
        return 0;
#ifdef Q_OS_WIN
    const quint32 parent = parentOfSelf();
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(claimed));
    const qint64 claimedStart = startTimeMs(process);
    if (process)
        CloseHandle(process);
    return parentMatches(claimed, parent, claimedStart, startTimeMs(GetCurrentProcess())) ? claimed : 0;
#else
    // getppid() changes once the parent is gone: no reused id to fear.
    return parentMatches(claimed, quint32(getppid()), 1, 1) ? claimed : 0;
#endif
}

quint32 claimedFromEnvironment(const char *var)
{
    bool ok = false;
    const uint pid = qEnvironmentVariable(var).trimmed().toUInt(&ok);
    return ok ? quint32(pid) : 0;
}

GuardGone whenGuardEnds(bool sessionEnding, bool quitting, int recentRelaunches)
{
    // Signing out ends the guard as it ends everything; quitting, the
    // shell is on its way out itself (the guard follows the host, never
    // the other way round - but a guard ending then needs no successor).
    if (sessionEnding || quitting)
        return GuardGone::Expected;
    return recentRelaunches >= kMaxRelaunches ? GuardGone::GiveUp : GuardGone::Relaunch;
}

bool looksLikeCrash(quint32 exitCode)
{
    // QProcess (Windows): exit codes 0x80000000-0xCFFFFFFF are crashes.
    return exitCode >= 0x80000000u && exitCode < 0xD0000000u;
}

QStringList adoptArguments(const QStringList &hostArgs)
{
    QStringList args;
    for (int i = 0; i < hostArgs.size(); ++i) {
        const QString &a = hostArgs.at(i);
        if (a == QLatin1String("--safe-mode") || a.startsWith(QLatin1String("--blame=")))
            continue;
        if (a == QLatin1String("--blame")) {
            ++i; // and its value
            continue;
        }
        args << a;
    }
    return args;
}

bool guarded()
{
    return g_guarded.load();
}

void setGuarded(bool guarded)
{
    g_guarded.store(guarded);
}

// --- ProcessWatch ---

struct ProcessWatch::Native
{
#ifdef Q_OS_WIN
    HANDLE process = nullptr;
    QWinEventNotifier *notifier = nullptr;
#else
    QTimer *poll = nullptr;
#endif
};

ProcessWatch::ProcessWatch(QObject *parent) : QObject(parent), m_native(std::make_unique<Native>())
{
}

ProcessWatch::~ProcessWatch()
{
    stop();
}

bool ProcessWatch::watch(quint32 pid)
{
    stop();
    if (pid == 0)
        return false;
#ifdef Q_OS_WIN
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!process)
        return false;
    m_native->process = process;
    m_native->notifier = new QWinEventNotifier(process, this);
    connect(m_native->notifier, &QWinEventNotifier::activated, this, [this] { finish(); });
#else
    if (kill(pid_t(pid), 0) != 0 && errno != EPERM)
        return false;
    m_native->poll = new QTimer(this);
    connect(m_native->poll, &QTimer::timeout, this, [this] {
        if (kill(pid_t(m_pid), 0) != 0 && errno != EPERM)
            finish();
    });
    m_native->poll->start(1000);
#endif
    m_pid = pid;
    return true;
}

void ProcessWatch::stop()
{
#ifdef Q_OS_WIN
    if (m_native->notifier) {
        m_native->notifier->setEnabled(false);
        m_native->notifier->deleteLater();
        m_native->notifier = nullptr;
    }
    if (m_native->process) {
        CloseHandle(m_native->process);
        m_native->process = nullptr;
    }
#else
    if (m_native->poll) {
        m_native->poll->stop();
        m_native->poll->deleteLater();
        m_native->poll = nullptr;
    }
#endif
    m_pid = 0;
}

void ProcessWatch::finish()
{
    quint32 code = 1; // not known off Windows: counted as a crash
#ifdef Q_OS_WIN
    DWORD exitCode = 1;
    if (m_native->process && GetExitCodeProcess(m_native->process, &exitCode))
        code = quint32(exitCode);
#endif
    stop();
    // Last: `ended` may watch another process (or delete this).
    if (ended)
        ended(code, looksLikeCrash(code));
}

// --- HostLink ---

HostLink::HostLink(const QStringList &hostArgs, bool safeMode, QObject *parent)
    : QObject(parent), m_args(adoptArguments(hostArgs)), m_safeMode(safeMode)
{
    m_watch.ended = [this](quint32 exitCode, bool) { onGuardEnded(exitCode); };
    if (QCoreApplication *app = QCoreApplication::instance())
        connect(app, &QCoreApplication::aboutToQuit, this, [this] { m_quitting = true; });
}

bool HostLink::start()
{
    const quint32 claimed = claimedFromEnvironment(kGuardPidVar);
    if (claimed == 0)
        return false; // started by hand: no guard to watch
    const quint32 guard = verifiedParent(claimed);
    if (guard == 0) {
        qCWarning(lcGuardWatch).noquote()
            << QStringLiteral("%1 names process %2, which did not start this shell - not watching it")
                   .arg(QLatin1String(kGuardPidVar))
                   .arg(claimed);
        return false;
    }
    if (!m_watch.watch(guard)) {
        // Gone between starting us and now.
        onGuardEnded(1);
        return true;
    }
    setGuarded(true);
    qCInfo(lcGuardWatch).noquote() << QStringLiteral("watching the guard (process %1)").arg(guard);
    return true;
}

GuardGone HostLink::decision(bool sessionEnding) const
{
    return whenGuardEnds(sessionEnding, m_quitting, recentRelaunches());
}

int HostLink::recentRelaunches() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int n = 0;
    for (qint64 t : m_relaunches)
        if (now - t < kRelaunchWindowMs)
            ++n;
    return n;
}

void HostLink::onGuardEnded(quint32 exitCode)
{
    setGuarded(false);
    if (m_quitting || SessionEnd::ending())
        return; // expected: said nothing about it
    qCWarning(lcGuardWatch).noquote()
        << QStringLiteral("the guard ended while the shell runs (exit code 0x%1)").arg(exitCode, 0, 16);
    // A moment first: a sign-out may be what ended it, and Windows tells
    // this process a little later.
    QTimer::singleShot(kRelaunchDelayMs, this, [this] { decide(); });
}

void HostLink::decide()
{
    switch (decision(SessionEnd::ending())) {
    case GuardGone::Expected:
        return;
    case GuardGone::GiveUp:
        qCWarning(lcGuardWatch) << "the guard keeps ending - the shell runs on unguarded"
                                   " (should it crash, its crash handler gives the taskbar back)";
        return;
    case GuardGone::Relaunch:
        relaunch();
        return;
    }
}

void HostLink::relaunch()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_relaunches << now;
    while (!m_relaunches.isEmpty() && now - m_relaunches.first() >= kRelaunchWindowMs)
        m_relaunches.removeFirst();

#ifdef Q_OS_WIN
    const QString exe = QStringLiteral("ushellnt-guard.exe");
#else
    const QString exe = QStringLiteral("ushellnt-guard");
#endif
    QProcess process;
    process.setProgram(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(exe));
    process.setArguments(m_args);
    process.setWorkingDirectory(QDir::currentPath());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QLatin1String(kGuardPidVar));
    env.insert(QLatin1String(kAdoptVar), QString::number(QCoreApplication::applicationPid()));
    if (m_safeMode)
        env.insert(QLatin1String(kAdoptSafeModeVar), QStringLiteral("1"));
    else
        env.remove(QLatin1String(kAdoptSafeModeVar));
    process.setProcessEnvironment(env);
    qint64 pid = 0;
    if (!process.startDetached(&pid) || pid <= 0) {
        qCWarning(lcGuardWatch).noquote() << "cannot start a new guard:" << process.errorString();
        onGuardEnded(1); // tried again, within the limit
        return;
    }
    if (!m_watch.watch(quint32(pid))) {
        onGuardEnded(1); // it ended already (another guard took this session's name?)
        return;
    }
    setGuarded(true);
    qCInfo(lcGuardWatch).noquote() << QStringLiteral("started a new guard (process %1) to watch the shell").arg(pid);
}

} // namespace GuardWatch
