// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of machine/1.0, 1.1 and 1.2: this machine at a glance.
//
// Windows: GetComputerNameEx, GetUserNameEx (DOMAIN\name),
// NetGetJoinInformation (domain or workgroup); the version from
// HKLM\...\Windows NT\CurrentVersion (ProductName says "Windows 10" on 11
// too: the build decides), DisplayVersion, the build and UBR; the boot from
// GetTickCount64; a restart waiting when Component Based Servicing or
// Windows Update left their RebootPending / RebootRequired keys;
// SM_REMOTESESSION for Remote Desktop. 1.1: the model from
// HKLM\HARDWARE\DESCRIPTION\System\BIOS, the logon from the process
// token's logon session (LsaGetLogonSessionData), gateways and DNS servers
// from GetAdaptersAddresses. 1.2: the sign-in before, from the same logon
// session's LastLogonInfo (filled when the "previous logons" policy is on).
// Linux: /etc/os-release and the kernel, /proc/stat's btime,
// /run/reboot-required (Debian, Ubuntu; .pkgs names the packages) or the
// running kernel's modules gone (Arch after a kernel update),
// SSH_CONNECTION / XRDP_SESSION. 1.1: the model from /sys/class/dmi/id,
// the logon from systemd-logind's /run/systemd/sessions/$XDG_SESSION_ID,
// gateways from /proc/net/route and /proc/net/ipv6_route, DNS servers from
// /etc/resolv.conf (systemd-resolved's own list behind its 127.0.0.53).
// 1.2: the sign-in before, from /var/log/wtmp (the user's logins on a
// console or from another host; terminal windows on the desktop left out).
// USHELLNT_MACHINE_ROOT puts a folder in front of those paths (tests).
// Both: the addresses of the interfaces that are up (QNetworkInterface).
//
// Read every minute and on refresh(). USHELLNT_MACHINE_FAKE names a JSON
// file whose keys (the property names) win over what is read (tests).

#include <ushellnt/provider.h>

#include "rep_machine_1_0_source.h"
#include "rep_machine_1_1_source.h"
#include "rep_machine_1_2_source.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRemoteObjectHostBase>
#include <QSysInfo>
#include <QTimer>

#include <algorithm>
#include <cstring>

#ifdef Q_OS_WIN
#  include <winsock2.h>
#  include <ws2ipdef.h>
#  include <windows.h>
#  include <iphlpapi.h>
#  include <lm.h>
#  define SECURITY_WIN32
#  include <security.h>
#  include <ntsecapi.h>
#  include <QSettings>
#else
#  include <utmp.h>
#endif

namespace {

struct Facts
{
    QString hostName, userName, domain, osName;
    bool domainJoined = false;
    QStringList addresses;
    qint64 bootTime = 0;
    bool rebootPending = false;
    bool remoteSession = false;
    // 1.1
    QString model, osBuild;
    qint64 logonTime = 0;
    QStringList gateways, dnsServers, rebootReasons;
    // 1.2
    qint64 lastLogonTime = 0;
    QString lastLogonFrom;
};

QStringList interfaceAddresses()
{
    QStringList v4, v6;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        const auto flags = i.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries()) {
            const QHostAddress a = e.ip();
            if (a.isLoopback() || a.isNull())
                continue;
            if (a.protocol() == QAbstractSocket::IPv4Protocol)
                v4 << a.toString();
            else if (!a.isLinkLocal()) // fe80:: on every interface tells nobody anything
                v6 << a.toString().section(QLatin1Char('%'), 0, 0);
        }
    }
    v4.removeDuplicates();
    v6.removeDuplicates();
    return v4 + v6;
}

// IPv4 first, each once.
QStringList ordered(const QStringList &addresses)
{
    QStringList v4, v6;
    for (const QString &a : addresses) {
        if (a.isEmpty())
            continue;
        (a.contains(QLatin1Char(':')) ? v6 : v4) << a;
    }
    v4.removeDuplicates();
    v6.removeDuplicates();
    return v4 + v6;
}

// "LENOVO" + "ThinkPad T495", without the firmware's placeholders and
// without saying the maker twice.
QString modelName(QString maker, QString product)
{
    static const QStringList placeholders = {QStringLiteral("To Be Filled By O.E.M."),
                                             QStringLiteral("System manufacturer"),
                                             QStringLiteral("System Product Name"),
                                             QStringLiteral("Default string"),
                                             QStringLiteral("Not Applicable"),
                                             QStringLiteral("None")};
    maker = maker.trimmed();
    product = product.trimmed();
    for (const QString &p : placeholders) {
        if (maker.compare(p, Qt::CaseInsensitive) == 0)
            maker.clear();
        if (product.compare(p, Qt::CaseInsensitive) == 0)
            product.clear();
    }
    if (maker.isEmpty() || product.startsWith(maker, Qt::CaseInsensitive))
        return product;
    return product.isEmpty() ? maker : maker + QLatin1Char(' ') + product;
}

#ifdef Q_OS_WIN

QString fromWide(const wchar_t *s, int n = -1)
{
    return s ? QString::fromWCharArray(s, n) : QString();
}

bool keyExists(const wchar_t *path)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

// FILETIME (100 ns since 1601) to ms since 1970.
qint64 fromFileTime(qint64 t)
{
    return t > 116444736000000000LL ? (t - 116444736000000000LL) / 10000 : 0;
}

// This logon session's start, and the sign-in before it when Windows keeps
// that (LastLogonInfo; older systems hand a shorter structure).
void readLogon(Facts &f)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return;
    TOKEN_STATISTICS stats = {};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenStatistics, &stats, sizeof stats, &size);
    CloseHandle(token);
    if (!ok)
        return;
    PSECURITY_LOGON_SESSION_DATA data = nullptr;
    if (LsaGetLogonSessionData(&stats.AuthenticationId, &data) != 0 || !data)
        return;
    f.logonTime = fromFileTime(data->LogonTime.QuadPart);
    if (data->Size >= offsetof(SECURITY_LOGON_SESSION_DATA, LastLogonInfo) + sizeof(LSA_LAST_INTER_LOGON_INFO))
        f.lastLogonTime = fromFileTime(data->LastLogonInfo.LastSuccessfulLogon.QuadPart);
    LsaFreeReturnBuffer(data);
}

// The gateways and DNS servers of the adapters that are up.
void readNetwork(QStringList *gateways, QStringList *dns)
{
    ULONG size = 16 * 1024;
    QByteArray buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && result == ERROR_BUFFER_OVERFLOW; ++tries) {
        buffer.resize(int(size));
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
                                      nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
    }
    if (result != NO_ERROR)
        return;
    QStringList g, d;
    for (auto *a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        for (auto *x = a->FirstGatewayAddress; x; x = x->Next) {
            const QHostAddress h(x->Address.lpSockaddr);
            if (!h.isNull() && !h.isLinkLocal())
                g << h.toString().section(QLatin1Char('%'), 0, 0);
        }
        for (auto *x = a->FirstDnsServerAddress; x; x = x->Next) {
            const QHostAddress h(x->Address.lpSockaddr);
            // fec0:0:0:ffff::1-3: Windows' old site-local placeholders.
            if (!h.isNull() && !h.toString().startsWith(QLatin1String("fec0:0:0:ffff::")))
                d << h.toString().section(QLatin1Char('%'), 0, 0);
        }
    }
    *gateways = ordered(g);
    *dns = ordered(d);
}

Facts readSystem()
{
    Facts f;
    wchar_t buffer[512];
    DWORD size = 512;
    if (GetComputerNameExW(ComputerNameDnsHostname, buffer, &size))
        f.hostName = fromWide(buffer, int(size));
    if (f.hostName.isEmpty())
        f.hostName = QSysInfo::machineHostName();
    size = 512;
    if (GetUserNameExW(NameSamCompatible, buffer, &size))
        f.userName = fromWide(buffer, int(size));
    if (f.userName.isEmpty())
        f.userName = qEnvironmentVariable("USERNAME");

    LPWSTR name = nullptr;
    NETSETUP_JOIN_STATUS status = NetSetupUnknownStatus;
    if (NetGetJoinInformation(nullptr, &name, &status) == NERR_Success) {
        if (status == NetSetupDomainName || status == NetSetupWorkgroupName)
            f.domain = fromWide(name);
        f.domainJoined = status == NetSetupDomainName;
        NetApiBufferFree(name);
    }

    const QSettings cv(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"),
                       QSettings::NativeFormat);
    QString product = cv.value(QStringLiteral("ProductName")).toString();
    const QString build = cv.value(QStringLiteral("CurrentBuildNumber")).toString();
    if (build.toInt() >= 22000 && product.startsWith(QLatin1String("Windows 10")))
        product.replace(0, 10, QStringLiteral("Windows 11"));
    const QString display = cv.value(QStringLiteral("DisplayVersion")).toString();
    const int ubr = cv.value(QStringLiteral("UBR")).toInt();
    f.osBuild = build + (ubr > 0 ? QLatin1Char('.') + QString::number(ubr) : QString());
    f.osName = QStringLiteral("%1%2 (build %3)")
                   .arg(product.isEmpty() ? QStringLiteral("Windows") : product,
                        display.isEmpty() ? QString() : QLatin1Char(' ') + display, f.osBuild);

    const QSettings bios(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\BIOS"),
                         QSettings::NativeFormat);
    const QString maker = bios.value(QStringLiteral("SystemManufacturer")).toString();
    // Lenovo puts a part number in SystemProductName and the model in SystemVersion.
    const QString version = bios.value(QStringLiteral("SystemVersion")).toString();
    f.model = modelName(maker, maker.compare(QLatin1String("LENOVO"), Qt::CaseInsensitive) == 0 && !version.isEmpty()
                                   ? version
                                   : bios.value(QStringLiteral("SystemProductName")).toString());

    f.bootTime = QDateTime::currentMSecsSinceEpoch() - qint64(GetTickCount64());
    readLogon(f);
    if (keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired"))
        f.rebootReasons << QStringLiteral("Windows Update");
    if (keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending"))
        f.rebootReasons << QStringLiteral("Component servicing");
    f.rebootPending = !f.rebootReasons.isEmpty();
    f.remoteSession = GetSystemMetrics(SM_REMOTESESSION) != 0;
    readNetwork(&f.gateways, &f.dnsServers);
    return f;
}

#else

// A system path, behind USHELLNT_MACHINE_ROOT when tests set it.
QString sysPath(const char *path)
{
    return qEnvironmentVariable("USHELLNT_MACHINE_ROOT") + QLatin1String(path);
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString readLine(const QString &path)
{
    return QString::fromUtf8(readAll(path)).trimmed();
}

// /proc/net/route: "eth0 00000000 0102A8C0 0003 ..." - the default route
// (destination and mask 0) with its gateway, little-endian hex.
QStringList gatewaysV4(const QString &path)
{
    QStringList out;
    const QList<QByteArray> lines = readAll(path).split('\n');
    for (int i = 1; i < lines.size(); ++i) {
        const QList<QByteArray> c = lines[i].simplified().split(' ');
        if (c.size() < 8 || c[1] != "00000000" || c[7] != "00000000")
            continue;
        bool ok = false;
        const quint32 le = c[2].toUInt(&ok, 16);
        if (!ok || le == 0)
            continue;
        const quint32 ip = ((le & 0xff) << 24) | ((le & 0xff00) << 8) | ((le >> 8) & 0xff00) | (le >> 24);
        out << QHostAddress(ip).toString();
    }
    return out;
}

// /proc/net/ipv6_route: destination, its prefix length, source, its
// length, the next hop, metric, ..., interface. The default route goes to
// ::/0 through a next hop that is not ::.
QStringList gatewaysV6(const QString &path)
{
    QStringList out;
    for (const QByteArray &line : readAll(path).split('\n')) {
        const QList<QByteArray> c = line.simplified().split(' ');
        if (c.size() < 10 || c[0] != QByteArray(32, '0') || c[1] != "00" || c[4] == QByteArray(32, '0')
            || c[9] == "lo")
            continue;
        QString text;
        for (int i = 0; i < 32; i += 4)
            text += (i ? QStringLiteral(":") : QString()) + QString::fromLatin1(c[4].mid(i, 4));
        const QHostAddress a(text);
        if (!a.isNull())
            out << a.toString();
    }
    return out;
}

QStringList nameservers(const QString &path)
{
    QStringList out;
    for (const QByteArray &line : readAll(path).split('\n')) {
        const QList<QByteArray> c = line.simplified().split(' ');
        if (c.size() >= 2 && c[0] == "nameserver")
            out << QString::fromLatin1(c[1]).section(QLatin1Char('%'), 0, 0);
    }
    return out;
}

// The user's sign-in before the one at `current` (ms; 0: the newest is the
// current one) from wtmp: logins on a console (tty*) or from another host.
// A terminal window on the desktop logs a "pts/N" from ":0" - not a sign-in.
void lastLogon(const QString &path, const QString &user, qint64 current, Facts &f)
{
    QFile file(path);
    if (user.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    const qint64 record = qint64(sizeof(struct utmp));
    // The last 4 MB are months of sign-ins.
    const qint64 start = qMax<qint64>(0, (file.size() - 4 * 1024 * 1024) / record * record);
    file.seek(start);
    const QByteArray all = file.readAll();
    struct Login { qint64 at; QString from; };
    QList<Login> logins;
    for (qint64 off = 0; off + record <= all.size(); off += record) {
        struct utmp u;
        memcpy(&u, all.constData() + off, sizeof u);
        if (u.ut_type != USER_PROCESS)
            continue;
        const QString who = QString::fromUtf8(u.ut_user, int(qstrnlen(u.ut_user, sizeof u.ut_user)));
        const QString line = QString::fromUtf8(u.ut_line, int(qstrnlen(u.ut_line, sizeof u.ut_line)));
        const QString host = QString::fromUtf8(u.ut_host, int(qstrnlen(u.ut_host, sizeof u.ut_host)));
        if (who != user)
            continue;
        const bool remote = !host.isEmpty() && !host.startsWith(QLatin1Char(':'));
        if (!remote && !line.startsWith(QLatin1String("tty")))
            continue;
        logins.append({qint64(u.ut_tv.tv_sec) * 1000 + u.ut_tv.tv_usec / 1000, remote ? host : line});
    }
    std::sort(logins.begin(), logins.end(), [](const Login &a, const Login &b) { return a.at > b.at; });
    // A minute's slack: logind and the login record are not written at once.
    for (int i = 0; i < logins.size(); ++i) {
        if (current > 0 ? logins[i].at < current - 60000 : i > 0) {
            f.lastLogonTime = logins[i].at;
            f.lastLogonFrom = logins[i].from;
            return;
        }
    }
}

Facts readSystem()
{
    Facts f;
    f.hostName = QSysInfo::machineHostName();
    f.userName = qEnvironmentVariable("USER");
    f.domain = QHostInfo::localDomainName();

    QString pretty;
    for (const QByteArray &raw : readAll(sysPath("/etc/os-release")).split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.startsWith(QLatin1String("PRETTY_NAME=")))
            pretty = line.mid(12).remove(QLatin1Char('"'));
    }
    f.osBuild = QSysInfo::kernelVersion();
    f.osName = QStringLiteral("%1 (%2)").arg(pretty.isEmpty() ? QSysInfo::prettyProductName() : pretty, f.osBuild);

    for (const QByteArray &line : readAll(sysPath("/proc/stat")).split('\n'))
        if (line.startsWith("btime "))
            f.bootTime = line.mid(6).trimmed().toLongLong() * 1000;

    // Lenovo puts a part number in product_name and the model in product_version.
    const QString maker = readLine(sysPath("/sys/class/dmi/id/sys_vendor"));
    const QString version = readLine(sysPath("/sys/class/dmi/id/product_version"));
    f.model = modelName(maker, maker.compare(QLatin1String("LENOVO"), Qt::CaseInsensitive) == 0 && !version.isEmpty()
                                   ? version
                                   : readLine(sysPath("/sys/class/dmi/id/product_name")));

    // systemd-logind: REALTIME= is when the session began, in µs.
    const QString session = qEnvironmentVariable("XDG_SESSION_ID");
    if (!session.isEmpty() && !session.contains(QLatin1Char('/')))
        for (const QByteArray &line : readAll(sysPath("/run/systemd/sessions/") + session).split('\n'))
            if (line.startsWith("REALTIME="))
                f.logonTime = line.mid(9).trimmed().toLongLong() / 1000;
    lastLogon(sysPath("/var/log/wtmp"), f.userName, f.logonTime, f);

    f.gateways = ordered(gatewaysV4(sysPath("/proc/net/route")) + gatewaysV6(sysPath("/proc/net/ipv6_route")));
    // systemd-resolved's stub stands for the servers it asks: name those.
    QStringList dns = nameservers(sysPath("/etc/resolv.conf"));
    if (dns == QStringList{QStringLiteral("127.0.0.53")} || dns == QStringList{QStringLiteral("127.0.0.54")}) {
        const QStringList upstream = nameservers(sysPath("/run/systemd/resolve/resolv.conf"));
        if (!upstream.isEmpty())
            dns = upstream;
    }
    f.dnsServers = ordered(dns);

    if (QFile::exists(sysPath("/run/reboot-required"))) {
        QStringList packages;
        for (const QByteArray &line : readAll(sysPath("/run/reboot-required.pkgs")).split('\n'))
            if (!line.trimmed().isEmpty())
                packages << QString::fromUtf8(line.trimmed());
        packages.removeDuplicates();
        f.rebootReasons << (packages.isEmpty() ? QStringLiteral("An update")
                                               : QStringLiteral("Packages: ") + packages.join(QStringLiteral(", ")));
    }
    // Arch replaces the modules of the running kernel on an update.
    if (QDir(sysPath("/usr/lib/modules")).exists()
        && !QDir(sysPath("/usr/lib/modules/") + QSysInfo::kernelVersion()).exists())
        f.rebootReasons << QStringLiteral("Kernel updated");
    f.rebootPending = !f.rebootReasons.isEmpty();
    f.remoteSession = !qEnvironmentVariableIsEmpty("SSH_CONNECTION") || !qEnvironmentVariableIsEmpty("XRDP_SESSION");
    return f;
}

#endif

// The made-up values of USHELLNT_MACHINE_FAKE over the real ones. False
// when the file is not a JSON object - caught half written by a test (VM run
// 13: the machine's own "restart waiting" between two made-up states): the
// last values stay.
bool applyFake(Facts &f, const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject o = doc.object();
    auto has = [&o](const char *key) { return o.contains(QLatin1String(key)); };
    auto str = [&](const char *key, QString *out) {
        if (has(key))
            *out = o.value(QLatin1String(key)).toString();
    };
    auto list = [&](const char *key, QStringList *out) {
        if (has(key))
            *out = o.value(QLatin1String(key)).toVariant().toStringList();
    };
    auto flag = [&](const char *key, bool *out) {
        if (has(key))
            *out = o.value(QLatin1String(key)).toBool();
    };
    auto stamp = [&](const char *key, qint64 *out) {
        if (has(key))
            *out = qint64(o.value(QLatin1String(key)).toDouble());
    };
    str("hostName", &f.hostName);
    str("userName", &f.userName);
    str("domain", &f.domain);
    str("osName", &f.osName);
    flag("domainJoined", &f.domainJoined);
    list("addresses", &f.addresses);
    stamp("bootTime", &f.bootTime);
    flag("remoteSession", &f.remoteSession);
    str("model", &f.model);
    str("osBuild", &f.osBuild);
    stamp("logonTime", &f.logonTime);
    list("gateways", &f.gateways);
    list("dnsServers", &f.dnsServers);
    stamp("lastLogonTime", &f.lastLogonTime);
    str("lastLogonFrom", &f.lastLogonFrom);
    // A made-up restart keeps only made-up reasons, and the other way round.
    if (has("rebootPending")) {
        flag("rebootPending", &f.rebootPending);
        f.rebootReasons.clear();
    }
    if (has("rebootReasons")) {
        list("rebootReasons", &f.rebootReasons);
        if (!has("rebootPending"))
            f.rebootPending = !f.rebootReasons.isEmpty();
    }
    if (!f.rebootPending)
        f.rebootReasons.clear();
    return true;
}

class Machine : public MachineV1_2SimpleSource
{
public:
    Machine()
    {
        m_timer.setInterval(qEnvironmentVariableIsEmpty("USHELLNT_MACHINE_FAKE") ? 60000 : 300);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { refresh(); });
        m_timer.start();
        refresh();
    }

    void refresh() override
    {
        Facts f = readSystem();
        f.addresses = interfaceAddresses();
        const QString fake = qEnvironmentVariable("USHELLNT_MACHINE_FAKE");
        if (!fake.isEmpty() && !applyFake(f, fake))
            return;
        setHostName(f.hostName);
        setUserName(f.userName);
        setDomain(f.domain);
        setDomainJoined(f.domainJoined);
        setAddresses(f.addresses);
        setOsName(f.osName);
        setBootTime(f.bootTime);
        setRebootPending(f.rebootPending);
        setRemoteSession(f.remoteSession);
        setModel(f.model);
        setOsBuild(f.osBuild);
        setLogonTime(f.logonTime);
        setGateways(f.gateways);
        setDnsServers(f.dnsServers);
        setRebootReasons(f.rebootReasons);
        setLastLogonTime(f.lastLogonTime);
        setLastLogonFrom(f.lastLogonFrom);
    }

private:
    QTimer m_timer;
};

} // namespace

class MachinePlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<MachineV1_0SourceAPI>(&m_machine)
               && host->enableRemoting<MachineV1_1SourceAPI>(&m_machine)
               && host->enableRemoting<MachineV1_2SourceAPI>(&m_machine);
    }

private:
    Machine m_machine;
};

#include "machine.moc"
