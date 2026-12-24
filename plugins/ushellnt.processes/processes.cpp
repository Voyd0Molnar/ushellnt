// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of processes/1.0 on Windows and Linux.
//
// Samples every process only while a consumer asked for "list". What does
// not change during a process's life (path, user, elevation) is read once
// per process and kept until it ends.

#include <ushellnt/provider.h>

#include "rep_processes_1_0_source.h"

#include <QDir>
#include <algorithm>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRemoteObjectHostBase>
#include <QSet>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <psapi.h>
#  include <tlhelp32.h>
#else
#  include <cerrno>
#  include <csignal>
#  include <cstring>
#  include <pwd.h>
#  include <sys/resource.h>
#  include <unistd.h>
#endif

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): processes are listed, never
// ended, killed, re-prioritised or shown in a file manager.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

struct Sample
{
    quint64 pid = 0;
    quint64 parentPid = 0;
    QString name;
    qint64 memory = -1;
    int threads = 0;
    quint64 cpuTime = 0;   // Windows: 100 ns units; Linux: clock ticks
    quint64 startTime = 0; // tells a reused pid from the old process
};

struct Fixed // read once per process
{
    quint64 startTime = 0;
    QString path, user;
    bool elevated = false;
};

#ifdef Q_OS_WIN

QString lastError()
{
    wchar_t *text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, GetLastError(), 0, reinterpret_cast<wchar_t *>(&text), 0, nullptr);
    const QString s = text ? QString::fromWCharArray(text).trimmed() : QStringLiteral("error %1").arg(GetLastError());
    LocalFree(text);
    return s;
}

quint64 fileTime(const FILETIME &t)
{
    return (quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

// Machine time: all cores together, in 100 ns units.
quint64 machineTime()
{
    FILETIME idle, kernel, user;
    GetSystemTimes(&idle, &kernel, &user);
    return fileTime(kernel) + fileTime(user); // kernel includes idle
}

QList<Sample> readAll()
{
    QList<Sample> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return out;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID == 0)
            continue; // System Idle Process
        Sample s;
        s.pid = e.th32ProcessID;
        s.parentPid = e.th32ParentProcessID;
        s.threads = int(e.cntThreads);
        s.name = QString::fromWCharArray(e.szExeFile);
        if (s.name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
            s.name.chop(4);
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
            FILETIME created, exited, kernel, user;
            if (GetProcessTimes(p, &created, &exited, &kernel, &user)) {
                s.cpuTime = fileTime(kernel) + fileTime(user);
                s.startTime = fileTime(created);
            }
            PROCESS_MEMORY_COUNTERS_EX2 mc{};
            if (GetProcessMemoryInfo(p, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&mc), sizeof mc))
                s.memory = qint64(mc.PrivateWorkingSetSize);
            else if (GetProcessMemoryInfo(p, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&mc),
                                          sizeof(PROCESS_MEMORY_COUNTERS)))
                s.memory = qint64(mc.WorkingSetSize);
            CloseHandle(p);
        }
        out.append(s);
    }
    CloseHandle(snap);
    return out;
}

Fixed readFixed(quint64 pid, quint64 startTime, QHash<QByteArray, QString> *accounts)
{
    Fixed f;
    f.startTime = startTime;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!p)
        return f;
    wchar_t path[MAX_PATH * 2];
    DWORD size = MAX_PATH * 2;
    if (QueryFullProcessImageNameW(p, 0, path, &size))
        f.path = QString::fromWCharArray(path, int(size));
    HANDLE token = nullptr;
    if (OpenProcessToken(p, TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elevation{};
        DWORD len = 0;
        if (GetTokenInformation(token, TokenElevation, &elevation, sizeof elevation, &len))
            f.elevated = elevation.TokenIsElevated != 0;
        char buffer[256];
        if (GetTokenInformation(token, TokenUser, buffer, sizeof buffer, &len)) {
            PSID sid = reinterpret_cast<TOKEN_USER *>(buffer)->User.Sid;
            const QByteArray key(reinterpret_cast<const char *>(sid), int(GetLengthSid(sid)));
            if (!accounts->contains(key)) { // LookupAccountSid is slow: once per account
                wchar_t name[256], domain[256];
                DWORD n = 256, d = 256;
                SID_NAME_USE use;
                accounts->insert(key, LookupAccountSidW(nullptr, sid, name, &n, domain, &d, &use)
                                          ? QString::fromWCharArray(name) : QString());
            }
            f.user = accounts->value(key);
        }
        CloseHandle(token);
    }
    CloseHandle(p);
    return f;
}

#else // Linux

const long kPageSize = sysconf(_SC_PAGESIZE);

quint64 machineTime()
{
    QFile f(QStringLiteral("/proc/stat"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QList<QByteArray> parts = f.readLine().simplified().split(' ');
    quint64 total = 0;
    for (int i = 1; i < parts.size() && i <= 8; ++i) // user … steal
        total += parts[i].toULongLong();
    return total;
}

QList<Sample> readAll()
{
    QList<Sample> out;
    const QStringList pids = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &dir : pids) {
        bool ok = false;
        const quint64 pid = dir.toULongLong(&ok);
        if (!ok)
            continue;
        QFile stat(QStringLiteral("/proc/%1/stat").arg(dir));
        if (!stat.open(QIODevice::ReadOnly))
            continue; // gone meanwhile
        const QByteArray line = stat.readAll(); // /proc files report size 0: read whole
        const qsizetype open = line.indexOf('('), close = line.lastIndexOf(')');
        if (open < 0 || close < open)
            continue;
        Sample s;
        s.pid = pid;
        s.name = QString::fromUtf8(line.mid(open + 1, close - open - 1));
        // Fields after the name, from field 3 (state) on.
        const QList<QByteArray> f = line.mid(close + 2).simplified().split(' ');
        if (f.size() < 22)
            continue;
        s.parentPid = f[1].toULongLong();
        s.cpuTime = f[11].toULongLong() + f[12].toULongLong(); // utime + stime
        s.threads = f[17].toInt();
        s.startTime = f[19].toULongLong();
        s.memory = f[21].toLongLong() * kPageSize; // rss in pages
        out.append(s);
    }
    return out;
}

Fixed readFixed(quint64 pid, quint64 startTime, QHash<QByteArray, QString> *accounts)
{
    Fixed f;
    f.startTime = startTime;
    f.path = QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
    QFile status(QStringLiteral("/proc/%1/status").arg(pid));
    if (status.open(QIODevice::ReadOnly)) {
        for (const QByteArray &line : status.readAll().split('\n')) {
            if (!line.startsWith("Uid:"))
                continue;
            const QByteArray uid = line.mid(4).simplified().split(' ').value(0);
            f.elevated = uid == "0";
            if (!accounts->contains(uid)) {
                const passwd *pw = getpwuid(uid_t(uid.toUInt()));
                accounts->insert(uid, pw ? QString::fromLocal8Bit(pw->pw_name) : QString::fromLatin1(uid));
            }
            f.user = accounts->value(uid);
            break;
        }
    }
    return f;
}

#endif

class Processes : public ProcessesV1_0SimpleSource
{
    // processes/1.0's default `interval`.
    static constexpr int kInterval = 2000;

public:
    Processes()
    {
        m_timer.setInterval(kInterval);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { sample(); });
    }

    void setInterest(QString consumerId, QStringList groups) override
    {
        if (groups.contains(QStringLiteral("list")))
            m_consumers.insert(consumerId);
        else
            m_consumers.remove(consumerId);
        // On battery or with energy saver (the core's "saving", next to the
        // real groups): every 4 s instead of 2 (docs/power.md). `interval`
        // says so, and the CPU figures are over that time.
        const int every = groups.contains(QStringLiteral("saving")) ? 2 * kInterval : kInterval;
        if (every != interval()) {
            setInterval(every);
            m_timer.setInterval(every);
        }
        setWatching(!m_consumers.isEmpty());
        if (m_consumers.isEmpty()) {
            // Nobody looks: stop; the last list stays (stale).
            m_timer.stop();
            m_last.clear(); // no CPU figure from a reading this old
        } else if (!m_timer.isActive()) {
            sample();
            // CPU needs two readings: the second one soon.
            QTimer::singleShot(500, this, [this] {
                if (m_timer.isActive())
                    sample();
            });
            m_timer.start();
        }
    }

    void end(quint64 pid) override
    {
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        // Like closing its windows; a process without windows is ended.
        struct Find { DWORD pid; int closed = 0; } find{DWORD(pid)};
        EnumWindows([](HWND h, LPARAM l) -> BOOL {
            auto *f = reinterpret_cast<Find *>(l);
            DWORD owner = 0;
            GetWindowThreadProcessId(h, &owner);
            if (owner == f->pid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
                PostMessageW(h, WM_CLOSE, 0, 0);
                ++f->closed;
            }
            return TRUE;
        }, LPARAM(&find));
        if (find.closed == 0)
            kill(pid);
#else
        if (::kill(pid_t(pid), SIGTERM) != 0)
            emit failed(pid, QStringLiteral("end"), QString::fromLocal8Bit(strerror(errno)));
#endif
    }

    void kill(quint64 pid) override
    {
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, DWORD(pid));
        if (!p || !TerminateProcess(p, 1))
            emit failed(pid, QStringLiteral("kill"), lastError());
        if (p)
            CloseHandle(p);
#else
        if (::kill(pid_t(pid), SIGKILL) != 0)
            emit failed(pid, QStringLiteral("kill"), QString::fromLocal8Bit(strerror(errno)));
#endif
    }

    void setPriority(quint64 pid, int priority) override
    {
        if (hermetic())
            return;
        priority = qBound(-2, priority, 2);
#ifdef Q_OS_WIN
        static const DWORD classes[] = {IDLE_PRIORITY_CLASS, BELOW_NORMAL_PRIORITY_CLASS, NORMAL_PRIORITY_CLASS,
                                        ABOVE_NORMAL_PRIORITY_CLASS, HIGH_PRIORITY_CLASS};
        HANDLE p = OpenProcess(PROCESS_SET_INFORMATION, FALSE, DWORD(pid));
        if (!p || !SetPriorityClass(p, classes[priority + 2]))
            emit failed(pid, QStringLiteral("priority"), lastError());
        if (p)
            CloseHandle(p);
#else
        static const int nice[] = {19, 10, 0, -5, -10};
        if (setpriority(PRIO_PROCESS, id_t(pid), nice[priority + 2]) != 0)
            emit failed(pid, QStringLiteral("priority"), QString::fromLocal8Bit(strerror(errno)));
#endif
    }

    void reveal(quint64 pid) override
    {
        if (hermetic())
            return;
        const QString path = m_fixed.value(pid).path;
        if (path.isEmpty()) {
            emit failed(pid, QStringLiteral("reveal"), QStringLiteral("the program's file is not readable"));
            return;
        }
#ifdef Q_OS_WIN
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
#else
        QProcess::startDetached(QStringLiteral("xdg-open"), {QFileInfo(path).absolutePath()});
#endif
    }

private:
    void sample()
    {
        QList<Sample> now = readAll();
        std::sort(now.begin(), now.end(), [](const Sample &a, const Sample &b) { return a.pid < b.pid; });
        const quint64 machine = machineTime();
        // Both sum all cores: a process's share of the whole machine.
        const quint64 machineDelta = machine > m_machine ? machine - m_machine : 0;
        m_machine = machine;

        QVariantList list;
        list.reserve(now.size());
        QHash<quint64, Fixed> fixedNow;
        for (const Sample &s : now) {
            Fixed fixed = m_fixed.value(s.pid);
            if (fixed.startTime != s.startTime || (fixed.path.isEmpty() && fixed.user.isEmpty()))
                fixed = readFixed(s.pid, s.startTime, &m_accounts);
            fixedNow.insert(s.pid, fixed);
            double cpu = -1;
            const Sample old = m_last.value(s.pid);
            if (machineDelta > 0 && old.pid == s.pid && old.startTime == s.startTime && s.cpuTime >= old.cpuTime)
                cpu = qBound(0.0, double(s.cpuTime - old.cpuTime) / double(machineDelta), 1.0);
            list.append(QVariantMap{{QStringLiteral("pid"), s.pid},
                                    {QStringLiteral("parentPid"), s.parentPid},
                                    {QStringLiteral("name"), s.name},
                                    {QStringLiteral("path"), fixed.path},
                                    {QStringLiteral("user"), fixed.user},
                                    {QStringLiteral("cpu"), cpu},
                                    {QStringLiteral("memory"), s.memory},
                                    {QStringLiteral("threads"), s.threads},
                                    {QStringLiteral("elevated"), fixed.elevated}});
        }
        m_fixed = fixedNow; // forget ended processes
        m_last.clear();
        for (const Sample &s : now)
            m_last.insert(s.pid, s);
        setProcesses(list);
        setCount(int(list.size()));
    }

    QHash<quint64, Fixed> m_fixed;
    QHash<quint64, Sample> m_last;
    QHash<QByteArray, QString> m_accounts;
    QSet<QString> m_consumers;
    QTimer m_timer;
    quint64 m_machine = 0;
};

} // namespace

class ProcessesPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<ProcessesV1_0SourceAPI>(&m_processes);
    }

private:
    Processes m_processes;
};

#include "processes.moc"
