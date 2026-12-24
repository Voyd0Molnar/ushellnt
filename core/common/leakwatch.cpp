// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "leakwatch.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QSet>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcLeakWatch, "ushellnt.leakwatch")

namespace {
constexpr int kReportMs = 60 * 60 * 1000; // an hour: growth, not noise
LeakWatch *g_instance = nullptr;
LeakWatch::Below g_below = nullptr; // set once at start (the host), read on the GUI thread
} // namespace

LeakWatch *LeakWatch::install(const QString &process, bool force)
{
    if (g_instance)
        return g_instance;
    if (!force && qEnvironmentVariableIntValue("USHELLNT_DEBUG") != 1)
        return nullptr;
    QCoreApplication *app = QCoreApplication::instance();
    if (!app)
        return nullptr;
    g_instance = new LeakWatch(process, app);
    return g_instance;
}

LeakWatch *LeakWatch::instance()
{
    return g_instance;
}

LeakWatch::LeakWatch(const QString &process, QObject *parent) : QObject(parent), m_process(process)
{
    m_report.setInterval(kReportMs);
    connect(&m_report, &QTimer::timeout, this, &LeakWatch::report);
    m_report.start();
}

LeakWatch::~LeakWatch()
{
    if (g_instance == this)
        g_instance = nullptr;
}

void LeakWatch::addProbe(const QString &name, QObject *context, std::function<QString()> probe)
{
    // One per name: a host that starts again (tests) replaces its own.
    m_probes.removeIf([&name](const Probe &p) { return p.name == name; });
    m_probes.append(Probe{name, context, std::move(probe)});
}

void LeakWatch::setBelow(Below below)
{
    g_below = below;
}

int LeakWatch::countObjects(const QObject *root)
{
    if (!root)
        return 0;
    // Breadth first over both trees; an object reached both as a QObject
    // child and as a child item counts once.
    QSet<const QObject *> seen{root};
    QList<const QObject *> queue{root};
    QList<QObject *> more;
    for (qsizetype i = 0; i < queue.size(); ++i) {
        const QObject *o = queue.at(i);
        for (const QObject *c : o->children())
            if (!seen.contains(c)) {
                seen.insert(c);
                queue.append(c);
            }
        if (g_below) {
            more.clear();
            g_below(o, more);
            for (const QObject *c : std::as_const(more))
                if (c && !seen.contains(c)) {
                    seen.insert(c);
                    queue.append(c);
                }
        }
    }
    return int(queue.size());
}

LeakWatch::Numbers LeakWatch::numbers() const
{
    Numbers n;
#ifdef Q_OS_WIN
    const HANDLE self = GetCurrentProcess();
    n.gdi = int(GetGuiResources(self, GR_GDIOBJECTS));
    n.gdiPeak = int(GetGuiResources(self, GR_GDIOBJECTS_PEAK));
    n.user = int(GetGuiResources(self, GR_USEROBJECTS));
    n.userPeak = int(GetGuiResources(self, GR_USEROBJECTS_PEAK));
    DWORD handles = 0;
    if (GetProcessHandleCount(self, &handles))
        n.handles = int(handles);
#endif
    n.appObjects = countObjects(QCoreApplication::instance());
    for (const Probe &p : m_probes)
        if (p.context && p.probe)
            n.probes.append({p.name, p.probe()});
    return n;
}

void LeakWatch::report()
{
    m_probes.removeIf([](const Probe &p) { return !p.context; });
    const Numbers n = numbers();
    QString line = m_process + QStringLiteral(" resources:");
    if (n.gdi >= 0)
        line += QStringLiteral(" gdi %1 (peak %2) user %3 (peak %4)").arg(n.gdi).arg(n.gdiPeak).arg(n.user).arg(n.userPeak);
    if (n.handles >= 0)
        line += QStringLiteral(" handles %1").arg(n.handles);
    line += QStringLiteral(" qobjects %1").arg(n.appObjects);
    qCDebug(lcLeakWatch).noquote() << line;
    for (const auto &probe : n.probes)
        qCDebug(lcLeakWatch).noquote() << "  " << probe.first + QStringLiteral(":") << probe.second;
}
