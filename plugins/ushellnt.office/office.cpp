// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of office/1.0: the VPN, the network drives, the printers.
//
// Windows:
//  - VPN: the phonebook's entries (RasEnumEntries) and the active ones
//    (RasEnumConnections, RasGetConnectStatus). Connecting runs
//    `rasphone -d <name>`, which asks for what it needs itself; we never
//    see a password. Disconnecting: `rasdial <name> /disconnect`.
//  - Drives: the remembered ones (WNetOpenEnum, RESOURCE_REMEMBERED),
//    connected when WNetGetConnection answers without
//    ERROR_CONNECTION_UNAVAIL; reconnect with WNetAddConnection2 (the saved
//    credentials) on a thread of its own (a server that is gone takes its time).
//  - Printers: EnumPrinters (local and connections, level 2), the default
//    from GetDefaultPrinter, the state from Status and "work offline", the
//    jobs from EnumJobs; cancel with SetJob(JOB_CONTROL_DELETE).
// Linux:
//  - VPN: NetworkManager's vpn and wireguard connections (nmcli), up / down.
//  - Drives: cifs, smb3, nfs, nfs4 and fuse.sshfs lines of /etc/fstab,
//    connected when /proc/mounts has their mount point; reconnect: mount.
//  - Printers: CUPS (lpstat -d, -p, -o), cancel.
//
// Read every 5 s. USHELLNT_OFFICE_FAKE names a JSON file with "vpns",
// "drives" and "printers" to report instead (tests, read every 300 ms);
// the actions then append "<action> <id>" lines to <file>.log.

#include <ushellnt/provider.h>
#include <ushellnt/pace.h>

#include "rep_office_1_0_source.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QRemoteObjectHostBase>
#include <QThread>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <ras.h>
#  include <raserror.h>
#  include <shellapi.h>
#  include <winnetwk.h>
#  include <winspool.h>
#endif

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): VPNs, drives and print jobs are
// never touched, no Settings page opened, without a fake of the test's own.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_OFFICE_FAKE");
}

void logFake(const QString &line)
{
    QFile f(fakeFile() + QStringLiteral(".log"));
    if (f.open(QIODevice::Append))
        f.write(line.toUtf8() + '\n');
}

struct Snapshot
{
    QVariantList vpns, drives, printers;
};

#ifdef Q_OS_WIN

QString fromWide(const wchar_t *s)
{
    return s ? QString::fromWCharArray(s) : QString();
}

QVariantList readVpns()
{
    QVariantList out;
    DWORD size = sizeof(RASENTRYNAMEW), count = 0;
    QByteArray buffer(size, 0);
    auto *entries = reinterpret_cast<RASENTRYNAMEW *>(buffer.data());
    entries->dwSize = sizeof(RASENTRYNAMEW);
    DWORD r = RasEnumEntriesW(nullptr, nullptr, entries, &size, &count);
    if (r == ERROR_BUFFER_TOO_SMALL) {
        buffer.resize(size);
        entries = reinterpret_cast<RASENTRYNAMEW *>(buffer.data());
        entries->dwSize = sizeof(RASENTRYNAMEW);
        r = RasEnumEntriesW(nullptr, nullptr, entries, &size, &count);
    }
    if (r != ERROR_SUCCESS)
        return out;
    // What is connected now, and how far.
    QHash<QString, QString> states;
    DWORD csize = sizeof(RASCONNW), ccount = 0;
    QByteArray cbuffer(csize, 0);
    auto *conns = reinterpret_cast<RASCONNW *>(cbuffer.data());
    conns->dwSize = sizeof(RASCONNW);
    r = RasEnumConnectionsW(conns, &csize, &ccount);
    if (r == ERROR_BUFFER_TOO_SMALL) {
        cbuffer.resize(csize);
        conns = reinterpret_cast<RASCONNW *>(cbuffer.data());
        conns->dwSize = sizeof(RASCONNW);
        r = RasEnumConnectionsW(conns, &csize, &ccount);
    }
    if (r == ERROR_SUCCESS)
        for (DWORD i = 0; i < ccount; ++i) {
            RASCONNSTATUSW status{};
            status.dwSize = sizeof status;
            QString state = QStringLiteral("connecting");
            if (RasGetConnectStatusW(conns[i].hrasconn, &status) == ERROR_SUCCESS && status.rasconnstate == RASCS_Connected)
                state = QStringLiteral("connected");
            states.insert(fromWide(conns[i].szEntryName), state);
        }
    for (DWORD i = 0; i < count; ++i) {
        const QString name = fromWide(entries[i].szEntryName);
        out.append(QVariantMap{{QStringLiteral("id"), name},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("state"), states.value(name, QStringLiteral("disconnected"))}});
    }
    return out;
}

QVariantList readDrives()
{
    QVariantList out;
    HANDLE e = nullptr;
    if (WNetOpenEnumW(RESOURCE_REMEMBERED, RESOURCETYPE_DISK, 0, nullptr, &e) != NO_ERROR)
        return out;
    QByteArray buffer(16384, 0);
    for (;;) {
        DWORD count = DWORD(-1), size = DWORD(buffer.size());
        const DWORD r = WNetEnumResourceW(e, &count, buffer.data(), &size);
        if (r == ERROR_MORE_DATA) {
            buffer.resize(int(size));
            continue;
        }
        if (r != NO_ERROR)
            break;
        auto *res = reinterpret_cast<NETRESOURCEW *>(buffer.data());
        for (DWORD i = 0; i < count; ++i) {
            const QString local = fromWide(res[i].lpLocalName);
            if (local.isEmpty())
                continue;
            wchar_t remote[1024];
            DWORD rsize = 1024;
            const DWORD c = WNetGetConnectionW(res[i].lpLocalName, remote, &rsize);
            out.append(QVariantMap{{QStringLiteral("id"), local},
                                   {QStringLiteral("name"), local},
                                   {QStringLiteral("remote"), fromWide(res[i].lpRemoteName)},
                                   {QStringLiteral("connected"), c == NO_ERROR}});
        }
    }
    WNetCloseEnum(e);
    return out;
}

QString printerState(DWORD status, DWORD attributes, DWORD jobs)
{
    if ((attributes & PRINTER_ATTRIBUTE_WORK_OFFLINE) || (status & (PRINTER_STATUS_OFFLINE | PRINTER_STATUS_NOT_AVAILABLE)))
        return QStringLiteral("offline");
    if (status & PRINTER_STATUS_PAPER_JAM)
        return QStringLiteral("jam");
    if (status & (PRINTER_STATUS_PAPER_OUT | PRINTER_STATUS_PAPER_PROBLEM))
        return QStringLiteral("paper");
    if (status & (PRINTER_STATUS_ERROR | PRINTER_STATUS_USER_INTERVENTION | PRINTER_STATUS_DOOR_OPEN
                  | PRINTER_STATUS_NO_TONER | PRINTER_STATUS_OUTPUT_BIN_FULL))
        return QStringLiteral("error");
    if (status & (PRINTER_STATUS_PAUSED | PRINTER_STATUS_PENDING_DELETION))
        return QStringLiteral("paused");
    if ((status & PRINTER_STATUS_PRINTING) || jobs > 0)
        return QStringLiteral("printing");
    return QStringLiteral("ready");
}

QVariantList readJobs(const QString &printer)
{
    QVariantList out;
    HANDLE h = nullptr;
    if (!OpenPrinterW(const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(printer.utf16())), &h, nullptr))
        return out;
    DWORD needed = 0, count = 0;
    EnumJobsW(h, 0, 64, 1, nullptr, 0, &needed, &count);
    if (needed > 0) {
        QByteArray buffer(int(needed), 0);
        if (EnumJobsW(h, 0, 64, 1, reinterpret_cast<BYTE *>(buffer.data()), needed, &needed, &count)) {
            auto *jobs = reinterpret_cast<JOB_INFO_1W *>(buffer.data());
            for (DWORD i = 0; i < count; ++i) {
                const DWORD s = jobs[i].Status;
                const QString state = (s & (JOB_STATUS_ERROR | JOB_STATUS_OFFLINE | JOB_STATUS_PAPEROUT | JOB_STATUS_BLOCKED_DEVQ))
                                          ? QStringLiteral("error")
                                      : (s & JOB_STATUS_PAUSED) ? QStringLiteral("paused")
                                      : (s & JOB_STATUS_PRINTING) ? QStringLiteral("printing")
                                                                  : QStringLiteral("waiting");
                out.append(QVariantMap{{QStringLiteral("id"), int(jobs[i].JobId)},
                                       {QStringLiteral("document"), fromWide(jobs[i].pDocument)},
                                       {QStringLiteral("owner"), fromWide(jobs[i].pUserName)},
                                       {QStringLiteral("state"), state}});
            }
        }
    }
    ClosePrinter(h);
    return out;
}

QVariantList readPrinters()
{
    QVariantList out;
    wchar_t def[512];
    DWORD dsize = 512;
    const QString defaultName = GetDefaultPrinterW(def, &dsize) ? fromWide(def) : QString();
    DWORD needed = 0, count = 0;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    EnumPrintersW(flags, nullptr, 2, nullptr, 0, &needed, &count);
    if (!needed)
        return out;
    QByteArray buffer(int(needed), 0);
    if (!EnumPrintersW(flags, nullptr, 2, reinterpret_cast<BYTE *>(buffer.data()), needed, &needed, &count))
        return out;
    auto *p = reinterpret_cast<PRINTER_INFO_2W *>(buffer.data());
    for (DWORD i = 0; i < count; ++i) {
        const QString name = fromWide(p[i].pPrinterName);
        const QVariantMap printer{{QStringLiteral("id"), name},
                                  {QStringLiteral("name"), name},
                                  {QStringLiteral("isDefault"), name == defaultName},
                                  {QStringLiteral("state"), printerState(p[i].Status, p[i].Attributes, p[i].cJobs)},
                                  {QStringLiteral("jobs"), p[i].cJobs > 0 ? readJobs(name) : QVariantList()}};
        if (name == defaultName)
            out.prepend(printer);
        else
            out.append(printer);
    }
    return out;
}

void startHidden(const QString &program, const QStringList &args)
{
    QProcess::startDetached(program, args);
}

#else

QString run(const QString &program, const QStringList &args)
{
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(3000)) {
        p.kill();
        return QString();
    }
    return QString::fromUtf8(p.readAllStandardOutput());
}

// nmcli -t escapes ':' in fields as '\:'.
QStringList terse(const QString &line)
{
    QStringList out;
    QString cur;
    for (qsizetype i = 0; i < line.size(); ++i) {
        if (line[i] == QLatin1Char('\\') && i + 1 < line.size()) {
            cur += line[++i];
        } else if (line[i] == QLatin1Char(':')) {
            out << cur;
            cur.clear();
        } else {
            cur += line[i];
        }
    }
    out << cur;
    return out;
}

QVariantList readVpns()
{
    QVariantList out;
    const QString text = run(QStringLiteral("nmcli"), {QStringLiteral("-t"), QStringLiteral("-f"),
                                                        QStringLiteral("NAME,UUID,TYPE,STATE"), QStringLiteral("connection"),
                                                        QStringLiteral("show")});
    for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList f = terse(line);
        if (f.size() < 4 || (f[2] != QLatin1String("vpn") && f[2] != QLatin1String("wireguard")))
            continue;
        const QString state = f[3] == QLatin1String("activated") ? QStringLiteral("connected")
                            : f[3] == QLatin1String("activating") ? QStringLiteral("connecting")
                                                                  : QStringLiteral("disconnected");
        out.append(QVariantMap{{QStringLiteral("id"), f[1]}, {QStringLiteral("name"), f[0]}, {QStringLiteral("state"), state}});
    }
    return out;
}

QVariantList readDrives()
{
    QVariantList out;
    QSet<QString> mounted;
    QFile mounts(QStringLiteral("/proc/mounts"));
    if (mounts.open(QIODevice::ReadOnly | QIODevice::Text))
        for (const QByteArray &line : mounts.readAll().split('\n'))
            if (const QList<QByteArray> f = line.split(' '); f.size() > 2)
                mounted.insert(QString::fromUtf8(f[1]).replace(QLatin1String("\\040"), QLatin1String(" ")));
    QFile fstab(QStringLiteral("/etc/fstab"));
    if (!fstab.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    static const QStringList network{QStringLiteral("cifs"), QStringLiteral("smb3"), QStringLiteral("nfs"),
                                     QStringLiteral("nfs4"), QStringLiteral("fuse.sshfs")};
    for (const QByteArray &raw : fstab.readAll().split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const QStringList f = line.split(QRegularExpression(QStringLiteral("\\s+")));
        if (f.size() < 3 || !network.contains(f[2]))
            continue;
        const QString point = QString(f[1]).replace(QLatin1String("\\040"), QLatin1String(" "));
        out.append(QVariantMap{{QStringLiteral("id"), point},
                               {QStringLiteral("name"), point},
                               {QStringLiteral("remote"), f[0]},
                               {QStringLiteral("connected"), mounted.contains(point)}});
    }
    return out;
}

QVariantList readPrinters()
{
    QVariantList out;
    const QString def = run(QStringLiteral("lpstat"), {QStringLiteral("-d")}).section(QLatin1Char(':'), 1).trimmed();
    QHash<QString, QVariantList> jobs;
    for (const QString &line : run(QStringLiteral("lpstat"), {QStringLiteral("-o")}).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        // "Office-123  ana  1024  Fri 05 Dec ..."
        const QStringList f = line.simplified().split(QLatin1Char(' '));
        const QString job = f.value(0);
        const int dash = int(job.lastIndexOf(QLatin1Char('-')));
        if (dash <= 0)
            continue;
        jobs[job.left(dash)].append(QVariantMap{{QStringLiteral("id"), job.mid(dash + 1).toInt()},
                                                {QStringLiteral("document"), job},
                                                {QStringLiteral("owner"), f.value(1)},
                                                {QStringLiteral("state"), QStringLiteral("waiting")}});
    }
    for (const QString &line : run(QStringLiteral("lpstat"), {QStringLiteral("-p")}).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (!line.startsWith(QLatin1String("printer ")))
            continue;
        const QString name = line.section(QLatin1Char(' '), 1, 1);
        QString state = QStringLiteral("ready");
        if (line.contains(QLatin1String("disabled")))
            state = QStringLiteral("paused");
        else if (line.contains(QLatin1String("now printing")))
            state = QStringLiteral("printing");
        QVariantMap p{{QStringLiteral("id"), name},
                      {QStringLiteral("name"), name},
                      {QStringLiteral("isDefault"), name == def},
                      {QStringLiteral("state"), state},
                      {QStringLiteral("jobs"), jobs.value(name)}};
        if (name == def)
            out.prepend(p);
        else
            out.append(p);
    }
    return out;
}

#endif

Snapshot readFake()
{
    Snapshot s;
    QFile f(fakeFile());
    if (!f.open(QIODevice::ReadOnly))
        return s;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    s.vpns = o.value(QStringLiteral("vpns")).toArray().toVariantList();
    s.drives = o.value(QStringLiteral("drives")).toArray().toVariantList();
    s.printers = o.value(QStringLiteral("printers")).toArray().toVariantList();
    return s;
}

class Office : public OfficeV1_0SimpleSource
{
public:
    Office()
    {
        // Every 15 s: a printer's queue on the network or a mapped drive can
        // answer slowly, and its state seldom changes faster; an action of
        // the user's here reads again at once (soon()).
        if (fakeFile().isEmpty()) {
            UShellNT::pace(m_timer, 15000, [this] { update(); }); // docs/power.md
        } else {
            m_timer.setInterval(300);
            QObject::connect(&m_timer, &QTimer::timeout, this, [this] { update(); });
        }
        m_timer.start();
        update();
    }

    void connectVpn(QString id) override
    {
        if (!fakeFile().isEmpty())
            return logFake(QStringLiteral("connectVpn ") + id);
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        startHidden(QStringLiteral("rasphone.exe"), {QStringLiteral("-d"), id});
#else
        QProcess::startDetached(QStringLiteral("nmcli"), {QStringLiteral("connection"), QStringLiteral("up"), QStringLiteral("uuid"), id});
#endif
        soon();
    }
    void disconnectVpn(QString id) override
    {
        if (!fakeFile().isEmpty())
            return logFake(QStringLiteral("disconnectVpn ") + id);
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        startHidden(QStringLiteral("rasdial.exe"), {id, QStringLiteral("/disconnect")});
#else
        QProcess::startDetached(QStringLiteral("nmcli"), {QStringLiteral("connection"), QStringLiteral("down"), QStringLiteral("uuid"), id});
#endif
        soon();
    }
    void reconnectDrive(QString id) override
    {
        if (!fakeFile().isEmpty())
            return logFake(QStringLiteral("reconnectDrive ") + id);
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        // Its remembered remote path, connected again with the user's saved
        // credentials. A server that is gone answers late: not on our thread.
        QString remote;
        for (const QVariant &v : drives())
            if (v.toMap().value(QStringLiteral("id")).toString() == id)
                remote = v.toMap().value(QStringLiteral("remote")).toString();
        if (remote.isEmpty())
            return;
        QThread *t = QThread::create([id, remote] {
            NETRESOURCEW nr{};
            nr.dwType = RESOURCETYPE_DISK;
            nr.lpLocalName = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(id.utf16()));
            nr.lpRemoteName = const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(remote.utf16()));
            WNetAddConnection2W(&nr, nullptr, nullptr, 0);
        });
        QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
        QObject::connect(t, &QThread::finished, this, [this] { update(); });
        t->start();
#else
        QProcess::startDetached(QStringLiteral("mount"), {id});
        soon();
#endif
    }
    void cancelJob(QString printerId, int jobId) override
    {
        if (!fakeFile().isEmpty())
            return logFake(QStringLiteral("cancelJob %1 %2").arg(printerId).arg(jobId));
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        HANDLE h = nullptr;
        if (OpenPrinterW(const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(printerId.utf16())), &h, nullptr)) {
            SetJobW(h, DWORD(jobId), 0, nullptr, JOB_CONTROL_DELETE);
            ClosePrinter(h);
        }
#else
        QProcess::startDetached(QStringLiteral("cancel"), {QStringLiteral("%1-%2").arg(printerId).arg(jobId)});
#endif
        soon();
    }
    void openSettings(QString page) override
    {
        if (!fakeFile().isEmpty())
            return logFake(QStringLiteral("openSettings ") + page);
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        const wchar_t *uri = page == QLatin1String("vpn") ? L"ms-settings:network-vpn" : L"ms-settings:printers";
        ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
#else
        if (page == QLatin1String("vpn"))
            QProcess::startDetached(QStringLiteral("nm-connection-editor"), {});
        else
            QProcess::startDetached(QStringLiteral("xdg-open"), {QStringLiteral("http://localhost:631/printers/")});
#endif
    }

private:
    // After an action: look again shortly (and the usual 5 s later).
    void soon()
    {
        QTimer::singleShot(800, this, [this] { update(); });
    }

    void update()
    {
        Snapshot s;
        if (!fakeFile().isEmpty()) {
            s = readFake();
        } else {
#ifdef Q_OS_WIN
            // Locked: nobody sees it; the first look after unlocking tells.
            if (HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS))
                CloseDesktop(desk);
            else
                return;
#endif
            s.vpns = readVpns();
            s.drives = readDrives();
            s.printers = readPrinters();
        }
        if (s.vpns != vpns())
            setVpns(s.vpns);
        if (s.drives != drives())
            setDrives(s.drives);
        if (s.printers != printers())
            setPrinters(s.printers);
    }

    QTimer m_timer;
};

} // namespace

class OfficePlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<OfficeV1_0SourceAPI>(&m_office);
    }

private:
    Office m_office;
};

#include "office.moc"
