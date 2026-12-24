// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of sysstats/1.0: CPU load, memory, network rates and disks, on
// Windows and Linux. Samples once a second (every 5 s while the core says
// "quiet", Game mode), and only the groups some consumer asked for
// (setInterest); with no interest it does nothing.
// Not yet: CPU temperature, top processes.

#include <ushellnt/provider.h>
#include <ushellnt/modelrows.h>

#include "rep_sysstats_1_0_source.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QRemoteObjectHostBase>
#include <QSet>
#include <QStandardItemModel>
#include <QStorageInfo>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
// This order: netioapi.h (pulled in by iphlpapi.h) declares GetIfTable2
// only after ws2ipdef.h.
#  include <winsock2.h>
#  include <ws2ipdef.h>
#  include <windows.h>
#  include <iphlpapi.h>
#endif

namespace {

#ifndef Q_OS_WIN
// The drives worth showing, from /proc/self/mountinfo (USHELLNT_MOUNTINFO
// stands in for tests). Not QStorageInfo::mountedVolumes(): that asks every
// mount point for its size, and asking an automount point (autofs) mounts it
// - a network share whose server is away then holds the whole provider for
// minutes. Network file systems are left out for the same reason.
QStringList localMountPoints()
{
    static const QSet<QByteArray> skipped = {
        "autofs", "nfs", "nfs4", "cifs", "smb3", "smbfs", "ncpfs", "afs", "9p", "ceph", "glusterfs",
        "davfs", "fuse.sshfs", "fuse.rclone", "fuse.gvfsd-fuse", "fuse.portal", "tmpfs", "devtmpfs"};
    const QString path = qEnvironmentVariableIsSet("USHELLNT_MOUNTINFO") ? qEnvironmentVariable("USHELLNT_MOUNTINFO")
                                                                         : QStringLiteral("/proc/self/mountinfo");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QStringList points;
    // "36 35 98:0 /mnt1 /mnt/parent rw - ext3 /dev/root rw": the mount point
    // is the fifth field, the type the first one after " - ".
    for (const QByteArray &line : f.readAll().split('\n')) {
        const int dash = line.indexOf(" - ");
        if (dash < 0)
            continue;
        const QList<QByteArray> fields = line.left(dash).split(' ');
        const QList<QByteArray> after = line.mid(dash + 3).split(' ');
        if (fields.size() < 5 || after.isEmpty() || skipped.contains(after.first()))
            continue;
        // Spaces and the like come as octal escapes ("\040").
        QByteArray point;
        const QByteArray &raw = fields[4];
        for (int i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 3 < raw.size()) {
                bool ok = false;
                const int c = raw.mid(i + 1, 3).toInt(&ok, 8);
                if (ok) {
                    point.append(char(c));
                    i += 3;
                    continue;
                }
            }
            point.append(raw[i]);
        }
        const QString p = QString::fromLocal8Bit(point);
        const auto under = [&p](const QString &root) { return p == root || p.startsWith(root + QLatin1Char('/')); };
        if (under(QStringLiteral("/sys")) || under(QStringLiteral("/proc")) || under(QStringLiteral("/run")) ||
            under(QStringLiteral("/dev")))
            continue;
        if (!points.contains(p))
            points.append(p);
    }
    return points;
}

// Files in /proc report size 0, so QFile::atEnd() is true at once and
// line-by-line reading stops early: read them whole.
QList<QByteArray> procLines(const char *path)
{
    QFile f(QString::fromLatin1(path));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll().split('\n');
}
#endif

struct CpuTimes
{
    quint64 idle = 0;
    quint64 total = 0;
};

CpuTimes readCpu()
{
    CpuTimes t;
#ifdef Q_OS_WIN
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        auto v = [](const FILETIME &f) { return (quint64(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        t.idle = v(idle);
        t.total = v(kernel) + v(user); // kernel time includes idle time
    }
#else
    const QList<QByteArray> lines = procLines("/proc/stat");
    if (!lines.isEmpty()) {
        // cpu  user nice system idle iowait irq softirq steal ...
        const QList<QByteArray> parts = lines.first().simplified().split(' ');
        for (int i = 1; i < parts.size() && i <= 8; ++i) {
            const quint64 v = parts[i].toULongLong();
            t.total += v;
            if (i == 4 || i == 5)
                t.idle += v;
        }
    }
#endif
    return t;
}

void readMemory(quint64 *used, quint64 *total)
{
#ifdef Q_OS_WIN
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) {
        *total = m.ullTotalPhys;
        *used = m.ullTotalPhys - m.ullAvailPhys;
    }
#else
    quint64 memTotal = 0, available = 0;
    for (const QByteArray &line : procLines("/proc/meminfo")) {
        const QList<QByteArray> parts = line.simplified().split(' ');
        if (parts.size() < 2)
            continue;
        if (parts[0] == "MemTotal:")
            memTotal = parts[1].toULongLong() * 1024;
        else if (parts[0] == "MemAvailable:")
            available = parts[1].toULongLong() * 1024;
    }
    *total = memTotal;
    *used = memTotal > available ? memTotal - available : 0;
#endif
}

// Bytes received and sent so far on all real interfaces.
void readNetwork(quint64 *rx, quint64 *tx)
{
    *rx = *tx = 0;
#ifdef Q_OS_WIN
    MIB_IF_TABLE2 *table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR)
        return;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2 &row = table->Table[i];
        // Filter interfaces repeat the counts of the adapter below them.
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.InterfaceAndOperStatusFlags.FilterInterface ||
            row.OperStatus != IfOperStatusUp)
            continue;
        *rx += row.InOctets;
        *tx += row.OutOctets;
    }
    FreeMibTable(table);
#else
    const QList<QByteArray> lines = procLines("/proc/net/dev");
    for (qsizetype i = 2; i < lines.size(); ++i) { // two header lines
        const QByteArray &line = lines[i];
        const int colon = line.indexOf(':');
        if (colon < 0 || line.left(colon).trimmed() == "lo")
            continue;
        const QList<QByteArray> v = line.mid(colon + 1).simplified().split(' ');
        if (v.size() >= 9) {
            *rx += v[0].toULongLong();
            *tx += v[8].toULongLong();
        }
    }
#endif
}

class SysStats : public SysStatsV1_0SimpleSource
{
public:
    SysStats()
    {
        m_disks.setItemRoleNames({{Qt::UserRole + 1, "mountPoint"},
                                  {Qt::UserRole + 2, "label"},
                                  {Qt::UserRole + 3, "used"},
                                  {Qt::UserRole + 4, "total"},
                                  {Qt::UserRole + 5, "removable"}});
        m_processes.setItemRoleNames({{Qt::UserRole + 1, "pid"},
                                      {Qt::UserRole + 2, "name"},
                                      {Qt::UserRole + 3, "appId"},
                                      {Qt::UserRole + 4, "cpu"},
                                      {Qt::UserRole + 5, "memory"}});
        setDisks(&m_disks);
        setTopProcesses(&m_processes);
        setCpuCores(QThread::idealThreadCount());
        m_timer.setInterval(1000);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { sample(); });
    }

    void setInterest(QString consumerId, QStringList groups) override
    {
        if (groups.isEmpty())
            m_interest.remove(consumerId);
        else
            m_interest.insert(consumerId, QSet<QString>(groups.begin(), groups.end()));
        m_groups.clear();
        for (const QSet<QString> &g : std::as_const(m_interest))
            m_groups.unite(g);
        // Game mode (the core's "quiet", next to the real groups): every
        // 5 s instead of every second; on battery or with energy saver
        // ("saving") every 2 s (docs/power.md); back at once when it ends.
        const bool quiet = m_groups.remove(QStringLiteral("quiet"));
        const bool saving = m_groups.remove(QStringLiteral("saving"));
        const int interval = quiet ? 5000 : saving ? 2000 : 1000;
        if (m_timer.interval() != interval) {
            const bool faster = interval < m_timer.interval();
            m_timer.setInterval(interval);
            if (faster && m_timer.isActive()) {
                sample(); // catch up now, not in a second
                m_timer.start();
            }
        }
        if (m_groups.isEmpty()) {
            m_timer.stop();
        } else if (!m_timer.isActive()) {
            // The first values soon, not a second later: CPU load needs two
            // readings, so take one now and the next after 250 ms.
            sample();
            QTimer::singleShot(250, this, [this] {
                if (m_timer.isActive())
                    sample();
            });
            m_timer.start();
        }
    }

private:
    void sample()
    {
        if (m_groups.contains(QStringLiteral("cpu"))) {
            const CpuTimes now = readCpu();
            if (m_cpu.total && now.total > m_cpu.total) {
                const double busy = 1.0 - double(now.idle - m_cpu.idle) / double(now.total - m_cpu.total);
                setCpuLoad(qBound(0.0, busy, 1.0));
            }
            m_cpu = now;
        }
        if (m_groups.contains(QStringLiteral("memory"))) {
            quint64 used = 0, total = 0;
            readMemory(&used, &total);
            setMemoryUsed(used);
            setMemoryTotal(total);
        }
        if (m_groups.contains(QStringLiteral("network"))) {
            quint64 rx = 0, tx = 0;
            readNetwork(&rx, &tx);
            if (m_netClock.isValid()) {
                const double seconds = qMax<qint64>(m_netClock.restart(), 1) / 1000.0;
                setNetRxRate(rx >= m_rx ? quint64((rx - m_rx) / seconds) : 0);
                setNetTxRate(tx >= m_tx ? quint64((tx - m_tx) / seconds) : 0);
            } else {
                m_netClock.start();
            }
            m_rx = rx;
            m_tx = tx;
        }
        if (m_groups.contains(QStringLiteral("disks")) && ++m_diskTick % 10 == 1)
            sampleDisks(); // disks change slowly: every 10 s
        setSampledAt(QDateTime::currentDateTimeUtc());
    }

    void sampleDisks()
    {
#ifdef Q_OS_WIN
        const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
#else
        QList<QStorageInfo> volumes;
        for (const QString &point : localMountPoints())
            volumes.append(QStorageInfo(point));
#endif
        QList<QStorageInfo> real;
        for (const QStorageInfo &v : volumes) {
            if (v.isValid() && v.isReady() && v.bytesTotal() > 0 &&
                !v.fileSystemType().startsWith("tmpfs") && !v.rootPath().startsWith(QLatin1String("/sys")) &&
                !v.rootPath().startsWith(QLatin1String("/proc")) && !v.rootPath().startsWith(QLatin1String("/run")))
                real.append(v);
        }
        // Every 10 s, but only what changed goes to the core (new items in
        // place of equal ones were sent whole each time).
        UShellNT::ModelRows::resize(m_disks, int(real.size()));
        for (int i = 0; i < real.size(); ++i) {
            const QStorageInfo &v = real[i];
            UShellNT::ModelRows::set(m_disks, i,
                                     {{Qt::UserRole + 1, v.rootPath()},
                                      {Qt::UserRole + 2, v.displayName()},
                                      {Qt::UserRole + 3, quint64(v.bytesTotal() - v.bytesAvailable())},
                                      {Qt::UserRole + 4, quint64(v.bytesTotal())},
                                      {Qt::UserRole + 5, false}});
        }
    }

    QStandardItemModel m_disks;
    QStandardItemModel m_processes;
    QTimer m_timer;
    QHash<QString, QSet<QString>> m_interest;
    QSet<QString> m_groups;
    CpuTimes m_cpu;
    QElapsedTimer m_netClock;
    quint64 m_rx = 0, m_tx = 0;
    int m_diskTick = 0;
};

} // namespace

class SysStatsPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<SysStatsV1_0SourceAPI>(&m_stats);
    }

private:
    SysStats m_stats;
};

#include "sysstats.moc"
