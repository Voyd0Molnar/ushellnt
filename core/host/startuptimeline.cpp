// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "startuptimeline.h"

#include <algorithm>

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QMutex>
#include <QMutexLocker>

#ifdef Q_OS_WIN
#  include <windows.h>
#elif defined(Q_OS_LINUX)
#  include <unistd.h>
#endif

namespace StartupTimeline {
namespace {

struct State
{
    QElapsedTimer clock;
    qint64 beforeMain = -1;
    QHash<QString, qint64> marks;
};

// Marked from the GUI thread and the provider registry (same thread), read
// by `msg startup`: a mutex all the same, it costs nothing here.
QMutex &lock()
{
    static QMutex m;
    return m;
}

State &state()
{
    static State s;
    return s;
}

// How long the process ran before the clock started: its creation time as
// the system recorded it, against now.
qint64 readBeforeMain()
{
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        return -1;
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME &f) {
        return (qint64(f.dwHighDateTime) << 32) | qint64(f.dwLowDateTime); // 100 ns
    };
    const qint64 ms = (ticks(now) - ticks(created)) / 10000;
    return ms >= 0 && ms < 600000 ? ms : -1;
#elif defined(Q_OS_LINUX)
    // /proc/self/stat field 22: the start, in clock ticks after boot;
    // /proc/uptime: now, in seconds after boot.
    QFile stat(QStringLiteral("/proc/self/stat"));
    QFile uptime(QStringLiteral("/proc/uptime"));
    if (!stat.open(QIODevice::ReadOnly) || !uptime.open(QIODevice::ReadOnly))
        return -1;
    const QByteArray s = stat.readAll();
    // The command's name (field 2) may hold spaces: count after its ')'.
    const int close = s.lastIndexOf(')');
    if (close < 0)
        return -1;
    const QList<QByteArray> fields = s.mid(close + 2).split(' ');
    // fields[0] is field 3 (state): field 22 is fields[19].
    if (fields.size() < 20)
        return -1;
    const long hz = sysconf(_SC_CLK_TCK);
    bool ok1 = false, ok2 = false;
    const double startedS = fields.at(19).toDouble(&ok1) / double(hz > 0 ? hz : 100);
    const double nowS = uptime.readAll().split(' ').value(0).toDouble(&ok2);
    if (!ok1 || !ok2)
        return -1;
    const qint64 ms = qint64((nowS - startedS) * 1000.0);
    return ms >= 0 && ms < 600000 ? ms : -1;
#else
    return -1;
#endif
}

void beginLocked(State &s)
{
    if (s.clock.isValid())
        return;
    s.beforeMain = readBeforeMain();
    s.clock.start();
}

} // namespace

QStringList phases()
{
    return {QLatin1String(kMain), QLatin1String(kApplication), QLatin1String(kHost), QLatin1String(kPlugins),
            QLatin1String(kLayout), QLatin1String(kTheme), QLatin1String(kEngine), QLatin1String(kBars),
            QLatin1String(kFirstFrame), QLatin1String(kProvidersStarted), QLatin1String(kServices)};
}

void begin()
{
    QMutexLocker guard(&lock());
    State &s = state();
    if (s.clock.isValid())
        return;
    beginLocked(s);
    s.marks.insert(QLatin1String(kMain), 0);
}

void hostStarting()
{
    QMutexLocker guard(&lock());
    State &s = state();
    // An earlier host's timeline, through its first frame: a new one. The
    // time before main() belongs to the process, not to this host.
    if (s.marks.contains(QLatin1String(kFirstFrame)) || s.marks.contains(QLatin1String(kHost))) {
        s.marks.clear();
        s.beforeMain = -1;
        s.clock.start();
    }
    beginLocked(s);
}

void mark(const char *phase)
{
    QMutexLocker guard(&lock());
    State &s = state();
    beginLocked(s);
    const QString name = QLatin1String(phase);
    if (!s.marks.contains(name))
        s.marks.insert(name, s.clock.elapsed());
}

qint64 at(const char *phase)
{
    QMutexLocker guard(&lock());
    return state().marks.value(QLatin1String(phase), -1);
}

qint64 beforeMainMs()
{
    QMutexLocker guard(&lock());
    return state().beforeMain;
}

bool complete()
{
    return at(kServices) >= 0 && at(kFirstFrame) >= 0;
}

namespace {

// Reached phases, by time (a phase may come out of the expected order: the
// services can all answer before the first frame when none were asked for).
QList<QPair<QString, qint64>> reached()
{
    QMutexLocker guard(&lock());
    QList<QPair<QString, qint64>> list;
    const QHash<QString, qint64> &marks = state().marks;
    for (const QString &p : phases())
        if (marks.contains(p))
            list.append({p, marks.value(p)});
    std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
    return list;
}

} // namespace

QJsonObject json()
{
    QJsonArray list;
    qint64 previous = 0;
    for (const auto &[phase, ms] : reached()) {
        list.append(QJsonObject{{QStringLiteral("phase"), phase},
                                {QStringLiteral("ms"), ms},
                                {QStringLiteral("step"), ms - previous}});
        previous = ms;
    }
    return QJsonObject{{QStringLiteral("beforeMainMs"), beforeMainMs()},
                       {QStringLiteral("complete"), complete()},
                       {QStringLiteral("phases"), list}};
}

QString line()
{
    QStringList parts;
    qint64 previous = 0;
    qint64 last = 0;
    bool first = true;
    for (const auto &[phase, ms] : reached()) {
        parts << (first ? QStringLiteral("%1 %2").arg(phase).arg(ms)
                        : QStringLiteral("%1 +%2").arg(phase).arg(ms - previous));
        previous = last = ms;
        first = false;
    }
    const qint64 before = beforeMainMs();
    QString text = QStringLiteral("startup: ");
    if (before >= 0)
        text += QStringLiteral("before main %1 ms; ").arg(before);
    text += parts.join(QStringLiteral(", "));
    text += QStringLiteral(" = %1 ms").arg(last + qMax<qint64>(0, before));
    return text;
}

} // namespace StartupTimeline
