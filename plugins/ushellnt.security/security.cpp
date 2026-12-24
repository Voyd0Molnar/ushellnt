// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of security/1.0: the machine's security at a glance. Read only.
//
// Windows:
//  - antivirus: Security Center's AntiVirusProduct (WMI root\SecurityCenter2),
//    productState: bits 12-15 = 1 on, bits 4-7 = 0 up to date;
//  - firewall: INetFwPolicy2, each of domain / private / public;
//  - encryption: the shell's System.Volume.BitLockerProtection of the
//    system drive (no administrator needed): 1 on, 3 encrypting, 5
//    suspended, 2 off;
//  - updates: the Windows Update agent's search "IsInstalled=0 and
//    IsHidden=0", on a thread of its own (it can take minutes), every 4 h.
// Linux:
//  - antivirus: clamd running, else "unknown" (Linux has no common one);
//  - firewall: firewalld, ufw, nftables or iptables active (systemctl);
//  - encryption: a crypt device under / (findmnt, lsblk);
//  - updates: checkupdates (Arch), apt list --upgradable, dnf, every 4 h.
//
// Read every 10 minutes and on refresh(). USHELLNT_SECURITY_FAKE names a
// JSON file with "checks" to report instead (tests); openSettings then
// appends "openSettings <id>" to <file>.log.

#include <ushellnt/provider.h>

#include "rep_security_1_0_source.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QPointer>
#include <QProcess>
#include <QRemoteObjectHostBase>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <comdef.h>
#  include <netfw.h>
#  include <propsys.h>
#  include <shellapi.h>
#  include <shobjidl.h>
#  include <wbemidl.h>
#  include <wuapi.h>
#endif

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): no Windows Security or Settings
// page is opened.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_SECURITY_FAKE");
}

// `detail` is English, for consumers that predate the code; the shell shows
// `detailId` with `detailArgs` in the user's language (core/host/providertext.h).
QVariantMap check(const char *id, const char *state, const char *detailId, const QString &detail,
                  const QVariantList &detailArgs = {})
{
    return {{QStringLiteral("id"), QLatin1String(id)}, {QStringLiteral("state"), QLatin1String(state)},
            {QStringLiteral("detail"), detail}, {QStringLiteral("detailId"), QLatin1String(detailId)},
            {QStringLiteral("detailArgs"), detailArgs}};
}

#ifdef Q_OS_WIN

QVariantMap antivirus()
{
    IWbemLocator *locator = nullptr;
    IWbemServices *services = nullptr;
    IEnumWbemClassObject *rows = nullptr;
    QString onName, offName;
    bool upToDate = true;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator)))
        && SUCCEEDED(locator->ConnectServer(_bstr_t(L"ROOT\\SecurityCenter2"), nullptr, nullptr, nullptr, 0, nullptr,
                                            nullptr, &services))) {
        CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        if (SUCCEEDED(services->ExecQuery(_bstr_t(L"WQL"), _bstr_t(L"SELECT displayName, productState FROM AntiVirusProduct"),
                                          WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &rows))) {
            for (;;) {
                IWbemClassObject *row = nullptr;
                ULONG got = 0;
                if (rows->Next(5000, 1, &row, &got) != S_OK || !got)
                    break;
                VARIANT name, state;
                VariantInit(&name);
                VariantInit(&state);
                row->Get(L"displayName", 0, &name, nullptr, nullptr);
                row->Get(L"productState", 0, &state, nullptr, nullptr);
                const QString n = name.vt == VT_BSTR ? QString::fromWCharArray(name.bstrVal) : QString();
                const quint32 s = state.vt == VT_I4 || state.vt == VT_UI4 ? quint32(state.lVal) : 0;
                if (((s >> 12) & 0xF) == 1) {
                    if (onName.isEmpty() || !n.contains(QLatin1String("Defender"))) { // a third party's wins
                        onName = n;
                        upToDate = ((s >> 4) & 0xF) == 0;
                    }
                } else if (offName.isEmpty()) {
                    offName = n;
                }
                VariantClear(&name);
                VariantClear(&state);
                row->Release();
            }
        }
    }
    if (rows)
        rows->Release();
    if (services)
        services->Release();
    if (locator)
        locator->Release();
    if (!onName.isEmpty())
        return upToDate ? check("antivirus", "ok", "security.antivirus.upToDate", QStringLiteral("%1, up to date").arg(onName), {onName})
                        : check("antivirus", "warning", "security.antivirus.outOfDate", QStringLiteral("%1, out of date").arg(onName), {onName});
    if (!offName.isEmpty())
        return check("antivirus", "off", "security.antivirus.off", QStringLiteral("%1 is off").arg(offName), {offName});
    return check("antivirus", "unknown", "security.antivirus.noAnswer", QStringLiteral("Security Center did not answer"));
}

QVariantMap firewall()
{
    INetFwPolicy2 *policy = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))) || !policy)
        return check("firewall", "unknown", "security.firewall.noAnswer", QStringLiteral("no answer"));
    QStringList off;
    QVariantList offIds; // each {id}: the networks' names in the user's language
    const struct
    {
        NET_FW_PROFILE_TYPE2 type;
        const char *name;
    } profiles[] = {{NET_FW_PROFILE2_DOMAIN, "domain"}, {NET_FW_PROFILE2_PRIVATE, "private"}, {NET_FW_PROFILE2_PUBLIC, "public"}};
    for (const auto &p : profiles) {
        VARIANT_BOOL on = VARIANT_FALSE;
        if (SUCCEEDED(policy->get_FirewallEnabled(p.type, &on)) && on == VARIANT_FALSE) {
            off << QLatin1String(p.name);
            offIds << QVariantMap{{QStringLiteral("id"), QStringLiteral("security.firewall.") + QLatin1String(p.name)}};
        }
    }
    policy->Release();
    if (off.isEmpty())
        return check("firewall", "ok", "security.firewall.allOn", QStringLiteral("on for every network"));
    if (off.size() == 3)
        return check("firewall", "off", "security.firewall.off", QStringLiteral("off"));
    return check("firewall", "off", "security.firewall.offFor", QStringLiteral("off for %1 networks").arg(off.join(QStringLiteral(", "))),
                 {QVariant(offIds)});
}

QVariantMap encryption()
{
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    const QString drive = QString::fromWCharArray(windows).left(2); // "C:"
    PROPERTYKEY key;
    IPropertyStore *store = nullptr;
    int value = -1;
    if (SUCCEEDED(PSGetPropertyKeyFromName(L"System.Volume.BitLockerProtection", &key))
        && SUCCEEDED(SHGetPropertyStoreFromParsingName(reinterpret_cast<const wchar_t *>((drive + QLatin1Char('\\')).utf16()),
                                                       nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store)))) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(store->GetValue(key, &pv)) && (pv.vt == VT_I4 || pv.vt == VT_UI4))
            value = pv.lVal;
        PropVariantClear(&pv);
        store->Release();
    }
    switch (value) {
    case 1:
    case 6:
        return check("encryption", "ok", "security.encryption.on", QStringLiteral("BitLocker on %1").arg(drive), {drive});
    case 3:
        return check("encryption", "warning", "security.encryption.encrypting", QStringLiteral("BitLocker is encrypting %1").arg(drive), {drive});
    case 5:
        return check("encryption", "warning", "security.encryption.suspended", QStringLiteral("BitLocker suspended on %1").arg(drive), {drive});
    case 4:
        return check("encryption", "warning", "security.encryption.decrypting", QStringLiteral("BitLocker is decrypting %1").arg(drive), {drive});
    case 2:
        return check("encryption", "off", "security.encryption.notEncrypted", QStringLiteral("%1 is not encrypted").arg(drive), {drive});
    default:
        return check("encryption", "unknown", "security.encryption.noBitLocker", QStringLiteral("no BitLocker on this Windows"));
    }
}

// On its own thread: COM for it alone, a search that can take minutes.
QVariantMap updates()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    QVariantMap result = check("updates", "unknown", "security.updates.noAnswer", QStringLiteral("Windows Update did not answer"));
    IUpdateSession *session = nullptr;
    IUpdateSearcher *searcher = nullptr;
    ISearchResult *found = nullptr;
    IUpdateCollection *list = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_UpdateSession, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&session)))
        && SUCCEEDED(session->CreateUpdateSearcher(&searcher))
        && SUCCEEDED(searcher->Search(_bstr_t(L"IsInstalled=0 and IsHidden=0"), &found))
        && SUCCEEDED(found->get_Updates(&list))) {
        LONG count = 0;
        list->get_Count(&count);
        result = count == 0 ? check("updates", "ok", "security.updates.upToDate", QStringLiteral("up to date"))
                            : check("updates", "warning", "security.updates.waiting",
                                    count == 1 ? QStringLiteral("1 update waiting") : QStringLiteral("%1 updates waiting").arg(count),
                                    {int(count)});
    }
    if (list)
        list->Release();
    if (found)
        found->Release();
    if (searcher)
        searcher->Release();
    if (session)
        session->Release();
    CoUninitialize();
    return result;
}

void openPage(const QString &id)
{
    const wchar_t *uri = id == QLatin1String("updates") ? L"ms-settings:windowsupdate"
                       : id == QLatin1String("encryption") ? L"ms-settings:deviceencryption"
                       : id == QLatin1String("firewall") ? L"windowsdefender://network/"
                                                          : L"windowsdefender://threat/";
    ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
}

#else

QString run(const QString &program, const QStringList &args, int *exitCode = nullptr, int ms = 5000)
{
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(ms)) {
        p.kill();
        p.waitForFinished(500);
        if (exitCode)
            *exitCode = -1;
        return QString();
    }
    if (exitCode)
        *exitCode = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    return QString::fromUtf8(p.readAllStandardOutput());
}

bool active(const QString &unit)
{
    return run(QStringLiteral("systemctl"), {QStringLiteral("is-active"), unit}).trimmed() == QLatin1String("active");
}

QVariantMap antivirus()
{
    for (const char *unit : {"clamav-daemon", "clamd", "clamav-clamonacc"})
        if (active(QLatin1String(unit)))
            return check("antivirus", "ok", "security.antivirus.clamav", QStringLiteral("ClamAV is running"));
    return check("antivirus", "unknown", "security.antivirus.none", QStringLiteral("none running (most Linux desktops have none)"));
}

QVariantMap firewall()
{
    for (const char *unit : {"firewalld", "ufw", "nftables", "iptables"})
        if (active(QLatin1String(unit)))
            return check("firewall", "ok", "security.firewall.unitOn", QStringLiteral("%1 is on").arg(QLatin1String(unit)), {QString::fromLatin1(unit)});
    return check("firewall", "off", "security.firewall.none", QStringLiteral("no firewall service is on"));
}

QVariantMap encryption()
{
    const QString source = run(QStringLiteral("findmnt"), {QStringLiteral("-no"), QStringLiteral("SOURCE"), QStringLiteral("/")})
                               .trimmed().section(QLatin1Char('['), 0, 0); // btrfs: "/dev/x[/@]"
    if (source.isEmpty())
        return check("encryption", "unknown", "security.encryption.cannotTell", QStringLiteral("cannot tell"));
    const QString types = run(QStringLiteral("lsblk"), {QStringLiteral("-s"), QStringLiteral("-no"), QStringLiteral("TYPE"), source});
    if (types.contains(QLatin1String("crypt")))
        return check("encryption", "ok", "security.encryption.luks", QStringLiteral("encrypted (LUKS) under /"));
    return check("encryption", "off", "security.encryption.rootPlain", QStringLiteral("/ is not encrypted"));
}

QVariantMap updates()
{
    int code = 0;
    if (!QStandardPaths::findExecutable(QStringLiteral("checkupdates")).isEmpty()) { // Arch
        const QString out = run(QStringLiteral("checkupdates"), {}, &code, 120000);
        if (code == 0 || code == 2) { // 2: none
            const int n = int(out.split(QLatin1Char('\n'), Qt::SkipEmptyParts).size());
            return n == 0 ? check("updates", "ok", "security.updates.upToDate", QStringLiteral("up to date"))
                          : check("updates", "warning", "security.updates.waiting", QStringLiteral("%1 updates waiting").arg(n), {n});
        }
    } else if (!QStandardPaths::findExecutable(QStringLiteral("apt")).isEmpty()) {
        const QString out = run(QStringLiteral("apt"), {QStringLiteral("list"), QStringLiteral("--upgradable")}, &code, 60000);
        const int n = int(out.split(QLatin1Char('\n'), Qt::SkipEmptyParts).filter(QStringLiteral("upgradable")).size());
        return n == 0 ? check("updates", "ok", "security.updates.upToDate", QStringLiteral("up to date"))
                      : check("updates", "warning", "security.updates.waiting", QStringLiteral("%1 updates waiting").arg(n), {n});
    } else if (!QStandardPaths::findExecutable(QStringLiteral("dnf")).isEmpty()) {
        const QString out = run(QStringLiteral("dnf"), {QStringLiteral("-q"), QStringLiteral("check-update")}, &code, 120000);
        const int n = int(out.split(QLatin1Char('\n'), Qt::SkipEmptyParts).size());
        if (code == 0 || code == 100)
            return code == 0 ? check("updates", "ok", "security.updates.upToDate", QStringLiteral("up to date"))
                             : check("updates", "warning", "security.updates.waiting", QStringLiteral("%1 updates waiting").arg(n), {n});
    }
    return check("updates", "unknown", "security.updates.cannotAsk", QStringLiteral("cannot ask this system"));
}

void openPage(const QString &id)
{
    if (id == QLatin1String("updates") && !QStandardPaths::findExecutable(QStringLiteral("plasma-discover")).isEmpty())
        QProcess::startDetached(QStringLiteral("plasma-discover"), {QStringLiteral("--mode"), QStringLiteral("update")});
    else if (id == QLatin1String("updates") && !QStandardPaths::findExecutable(QStringLiteral("gnome-software")).isEmpty())
        QProcess::startDetached(QStringLiteral("gnome-software"), {QStringLiteral("--mode=updates")});
}

#endif

class Security : public SecurityV1_0SimpleSource
{
public:
    Security()
    {
        m_timer.setInterval(fakeFile().isEmpty() ? 10 * 60 * 1000 : 300);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { readQuick(); });
        m_timer.start();
        m_updatesTimer.setInterval(4 * 3600 * 1000);
        QObject::connect(&m_updatesTimer, &QTimer::timeout, this, [this] { readUpdates(); });
        m_updatesTimer.start();
        readQuick();
        readUpdates();
    }

    ~Security() override
    {
        if (m_worker) {
            m_worker->wait(2000); // a search still running is left to end with the process
        }
    }

    void refresh() override
    {
        readQuick();
        readUpdates();
    }

    void openSettings(QString id) override
    {
        if (!fakeFile().isEmpty()) {
            QFile f(fakeFile() + QStringLiteral(".log"));
            if (f.open(QIODevice::Append))
                f.write("openSettings " + id.toUtf8() + '\n');
            return;
        }
        if (hermetic())
            return;
        openPage(id);
    }

private:
    void readQuick()
    {
        if (!fakeFile().isEmpty()) {
            QFile f(fakeFile());
            if (f.open(QIODevice::ReadOnly)) {
                const QVariantList list = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("checks")).toArray().toVariantList();
                if (list != checks())
                    setChecks(list);
            }
            return;
        }
        m_antivirus = antivirus();
        m_firewall = firewall();
        m_encryption = encryption();
        publish();
    }

    void readUpdates()
    {
        if (!fakeFile().isEmpty() || (m_worker && m_worker->isRunning()))
            return;
        QPointer<Security> self(this);
        m_worker = QThread::create([self] {
            const QVariantMap result = updates();
            // From a thread that may outlive the application (the exit does not wait for it).
            if (QCoreApplication *app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, [self, result] {
                if (self) {
                    self->m_updates = result;
                    self->publish();
                }
            }, Qt::QueuedConnection);
        });
        QObject::connect(m_worker, &QThread::finished, m_worker, &QObject::deleteLater);
        m_worker->start();
    }

    void publish()
    {
        if (m_antivirus.isEmpty())
            return;
        const QVariantList list{m_antivirus, m_firewall, m_encryption,
                                m_updates.isEmpty() ? check("updates", "unknown", "security.updates.asking", QStringLiteral("asking…")) : m_updates};
        if (list != checks())
            setChecks(list);
    }

    QVariantMap m_antivirus, m_firewall, m_encryption, m_updates;
    QTimer m_timer, m_updatesTimer;
    QPointer<QThread> m_worker;
};

} // namespace

class SecurityPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif
        m_security = new Security;
        return host->enableRemoting<SecurityV1_0SourceAPI>(m_security);
    }

private:
    Security *m_security = nullptr;
};

#include "security.moc"
