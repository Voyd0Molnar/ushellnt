// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of keyboard/1.1 (and 1.0, from the same object): Caps Lock,
// Num Lock, the keyboard layout and a domain password's expiry.
//
// Windows: the lock keys from GetKeyState (their toggle state), every
// 300 ms; the layouts from GetKeyboardLayoutList, named by their locale,
// the one in use from the window in front's thread; switching posts
// WM_INPUTLANGCHANGEREQUEST to that window. The password (hourly, on a
// thread of its own: the domain controller may be slow or away): the
// domain from GetComputerNameEx, the user's object by its distinguished
// name (GetUserNameEx) read over LDAP from the domain's controllers
// (wldap32, signed in as the user: Negotiate, signed and sealed) -
// msDS-UserPasswordExpiryTimeComputed, which counts fine-grained password
// policies, else the user's msDS-ResultantPSO's maximum age, else the
// domain's maxPwdAge (passwordexpiry.h has the order). Without LDAP, the
// network API as before: the password's age (NetUserGetInfo level 3)
// against the domain's maximum (NetUserModalsGet level 0). With no domain
// controller at all, the last answer is kept (dates only, in the state
// folder) and said with its date. Changing it opens the Windows Security
// screen (the one Ctrl+Alt+Del shows), where "Change a password" is.
//
// Linux: the lock keys from the keyboard LEDs (/sys/class/leds/*::capslock,
// *::numlock); no layouts (each desktop keeps its own), no password expiry.
//
// USHELLNT_KEYBOARD_FAKE names a JSON file standing in (tests): { capsLock,
// numLock, layouts, layout, passwordDays, domain }, read every 100 ms;
// switchTo writes the layout into it, and both slots append a line to
// <file>.log. USHELLNT_KEYBOARD_DIRECTORY_FAKE names a JSON file standing
// in for the domain controller (PasswordExpiry::answerFromJson): while it
// exists it is what the password comes from (on any system), read again
// when it changes.

#include <ushellnt/provider.h>
#include <ushellnt/workerthread.h>
#include <ushellnt/pace.h>

#include "passwordexpiry.h"
#include "rep_keyboard_1_0_source.h"
#include "rep_keyboard_1_1_source.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRemoteObjectHostBase>
#include <QStandardPaths>
#include <QThread>
#include <QTimeZone>
#include <QTimer>

#include <memory>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <lm.h>
#  include <shellapi.h>
#  include <winldap.h>
#  ifndef SECURITY_WIN32
#    define SECURITY_WIN32
#  endif
#  include <security.h>
#endif

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): the input language is never
// switched, the Windows Security screen never opened.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_KEYBOARD_FAKE");
}

QJsonObject readFake()
{
    QFile f(fakeFile());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

void logFake(const QString &line)
{
    QFile f(fakeFile() + QStringLiteral(".log"));
    if (f.open(QIODevice::Append))
        f.write(line.toUtf8() + '\n');
}

// The made-up domain controller, when its file is there.
QString directoryFake()
{
    const QString path = qEnvironmentVariable("USHELLNT_KEYBOARD_DIRECTORY_FAKE");
    return !path.isEmpty() && QFileInfo::exists(path) ? path : QString();
}

PasswordExpiry::DirectoryAnswer readDirectoryFake(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return PasswordExpiry::answerFromJson(QJsonDocument::fromJson(f.readAll()).object());
}

// Where the last answer is kept: the shell's state folder (as
// ShellState::dir()), keyboard/password.json. Nowhere in a hermetic test
// run that gave no state folder of its own.
QString cacheFile()
{
    QString path = qEnvironmentVariable("USHELLNT_STATE_DIR");
    if (path.isEmpty()) {
        if (hermetic())
            return QString();
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).absoluteFilePath(QStringLiteral("uShellNT"));
    }
    return QDir(path).absoluteFilePath(QStringLiteral("keyboard/password.json"));
}

#ifdef Q_OS_WIN
QString hklId(HKL hkl)
{
    return QString::number(quintptr(hkl), 16);
}

QVariantList readLayouts()
{
    QVariantList out;
    const int n = GetKeyboardLayoutList(0, nullptr);
    QList<HKL> list(n);
    GetKeyboardLayoutList(n, list.data());
    for (HKL hkl : std::as_const(list)) {
        const LANGID lang = LOWORD(quintptr(hkl));
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
        LCIDToLocaleName(MAKELCID(lang, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0);
        wchar_t name[128] = {}, iso[16] = {};
        GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, 128);
        GetLocaleInfoEx(locale, LOCALE_SISO639LANGNAME, iso, 16);
        out.append(QVariantMap{{QStringLiteral("id"), hklId(hkl)},
                               {QStringLiteral("name"), QString::fromWCharArray(name)},
                               {QStringLiteral("short"), QString::fromWCharArray(iso).toUpper()}});
    }
    return out;
}

QString currentLayout()
{
    const HWND front = GetForegroundWindow();
    const DWORD thread = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    return hklId(GetKeyboardLayout(thread));
}

// One attribute of one object (scope base), as text; empty when not there
// or not readable. The values the directory has as large integers come as
// decimal text.
QString ldapValue(LDAP *ld, LDAPMessage *entry, const wchar_t *attribute)
{
    std::wstring name(attribute);
    PWCHAR *values = ldap_get_valuesW(ld, entry, name.data());
    if (!values)
        return QString();
    const QString out = values[0] ? QString::fromWCharArray(values[0]) : QString();
    ldap_value_freeW(values);
    return out;
}

// Reads `attributes` of the object `dn`; calls `take` with the entry.
template<class Take>
bool ldapRead(LDAP *ld, const QString &dn, std::initializer_list<const wchar_t *> attributes, Take take)
{
    std::wstring base = dn.toStdWString();
    std::wstring filter(L"(objectClass=*)");
    std::vector<std::wstring> names(attributes.begin(), attributes.end());
    std::vector<PWCHAR> list;
    for (std::wstring &n : names)
        list.push_back(n.data());
    list.push_back(nullptr);
    l_timeval timeout{20, 0};
    LDAPMessage *result = nullptr;
    const ULONG rc = ldap_search_ext_sW(ld, base.data(), LDAP_SCOPE_BASE, filter.data(), list.data(), 0,
                                        nullptr, nullptr, &timeout, 1, &result);
    bool ok = false;
    if (rc == LDAP_SUCCESS && result) {
        if (LDAPMessage *entry = ldap_first_entry(ld, result)) {
            take(entry);
            ok = true;
        }
    }
    if (result)
        ldap_msgfree(result);
    return ok;
}

// The domain's naming context from a distinguished name: its DC= parts.
QString domainNamingContext(const QString &dn)
{
    const int at = dn.indexOf(QLatin1String("DC="), 0, Qt::CaseInsensitive);
    return at < 0 ? QString() : dn.mid(at);
}

// The user's password over LDAP (slow: on a thread). False when no domain
// controller answered.
bool readOverLdap(const QString &domain, PasswordExpiry::DirectoryAnswer *a)
{
    // The user's distinguished name: asks a domain controller too, so this
    // failing is the first sign of being away from the domain.
    ULONG size = 0;
    GetUserNameExW(NameFullyQualifiedDN, nullptr, &size);
    if (size == 0)
        return false;
    std::wstring dnBuffer(size, L'\0');
    if (!GetUserNameExW(NameFullyQualifiedDN, dnBuffer.data(), &size))
        return false;
    const QString userDn = QString::fromWCharArray(dnBuffer.c_str());

    std::wstring host = domain.toStdWString();
    LDAP *ld = ldap_initW(host.data(), LDAP_PORT);
    if (!ld)
        return false;
    ULONG version = LDAP_VERSION3;
    ldap_set_optionW(ld, LDAP_OPT_PROTOCOL_VERSION, &version);
    ldap_set_optionW(ld, LDAP_OPT_SIGN, LDAP_OPT_ON);
    ldap_set_optionW(ld, LDAP_OPT_ENCRYPT, LDAP_OPT_ON);
    // No referrals: the user's own domain answers for the user.
    ldap_set_optionW(ld, LDAP_OPT_REFERRALS, LDAP_OPT_OFF);
    l_timeval connectTimeout{15, 0};
    bool reached = false;
    if (ldap_connect(ld, &connectTimeout) == LDAP_SUCCESS
        && ldap_bind_sW(ld, nullptr, nullptr, LDAP_AUTH_NEGOTIATE) == LDAP_SUCCESS) {
        QString pso;
        reached = ldapRead(ld, userDn, {L"msDS-UserPasswordExpiryTimeComputed", L"msDS-ResultantPSO", L"pwdLastSet", L"userAccountControl"},
                           [&](LDAPMessage *entry) {
                               bool ok = false;
                               const qint64 computed = ldapValue(ld, entry, L"msDS-UserPasswordExpiryTimeComputed").toLongLong(&ok);
                               if (ok) {
                                   a->hasComputed = true;
                                   a->computed = computed;
                               }
                               const qint64 lastSet = ldapValue(ld, entry, L"pwdLastSet").toLongLong(&ok);
                               if (ok)
                                   a->pwdLastSet = lastSet;
                               a->userAccountControl = ldapValue(ld, entry, L"userAccountControl").toUInt();
                               pso = ldapValue(ld, entry, L"msDS-ResultantPSO");
                           });
        // A PSO is often readable by administrators only: then its age
        // stays unknown, and the computed time above already counts it.
        if (reached && !a->hasComputed && !pso.isEmpty())
            ldapRead(ld, pso, {L"msDS-MaximumPasswordAge"}, [&](LDAPMessage *entry) {
                bool ok = false;
                const qint64 age = ldapValue(ld, entry, L"msDS-MaximumPasswordAge").toLongLong(&ok);
                if (ok) {
                    a->hasPso = true;
                    a->psoMaxAge = age;
                }
            });
        const QString nc = domainNamingContext(userDn);
        if (reached && !a->hasComputed && !a->hasPso && !nc.isEmpty())
            ldapRead(ld, nc, {L"maxPwdAge"}, [&](LDAPMessage *entry) {
                bool ok = false;
                const qint64 age = ldapValue(ld, entry, L"maxPwdAge").toLongLong(&ok);
                if (ok) {
                    a->hasDomainMaxAge = true;
                    a->domainMaxAge = age;
                }
            });
    }
    ldap_unbind(ld);
    return reached;
}

// Without LDAP: the network API's age and the domain's maximum (no fine-
// grained policies). False when no domain controller answered.
bool readOverNetApi(PasswordExpiry::DirectoryAnswer *a)
{
    wchar_t user[256] = {};
    DWORD userSize = 256;
    if (!GetUserNameW(user, &userSize))
        return false;
    LPBYTE dc = nullptr;
    if (NetGetDCName(nullptr, nullptr, &dc) != NERR_Success)
        return false;
    bool reached = false;
    USER_INFO_3 *info = nullptr;
    if (NetUserGetInfo(reinterpret_cast<LPCWSTR>(dc), user, 3, reinterpret_cast<LPBYTE *>(&info)) == NERR_Success && info) {
        reached = true;
        a->userAccountControl = info->usri3_flags;
        const QDateTime set = QDateTime::currentDateTimeUtc().addSecs(-qint64(info->usri3_password_age));
        a->pwdLastSet = PasswordExpiry::toFileTime(set);
        USER_MODALS_INFO_0 *modals = nullptr;
        if (NetUserModalsGet(reinterpret_cast<LPCWSTR>(dc), 0, reinterpret_cast<LPBYTE *>(&modals)) == NERR_Success && modals) {
            a->hasDomainMaxAge = true;
            // Seconds, TIMEQ_FOREVER for none; the directory's encoding is
            // negative 100 ns, 0 for none.
            a->domainMaxAge = modals->usrmod0_max_passwd_age == TIMEQ_FOREVER
                                  ? 0
                                  : -qint64(modals->usrmod0_max_passwd_age) * 10000000LL;
            NetApiBufferFree(modals);
        }
        NetApiBufferFree(info);
    }
    NetApiBufferFree(dc);
    return reached;
}

// What the domain says about the signed-in user's password (slow: on a thread).
PasswordExpiry::DirectoryAnswer readDirectory()
{
    PasswordExpiry::DirectoryAnswer a;
    wchar_t dns[256] = {};
    DWORD size = 256;
    if (!GetComputerNameExW(ComputerNameDnsDomain, dns, &size) || size == 0)
        return a; // not on a domain
    a.onDomain = true;
    a.domain = QString::fromWCharArray(dns);
    PasswordExpiry::DirectoryAnswer ldap = a;
    ldap.reached = readOverLdap(a.domain, &ldap);
    if (ldap.reached && PasswordExpiry::fromAnswer(ldap).state != PasswordExpiry::Expiry::Unknown)
        return ldap;
    // No LDAP, or nothing readable there: the network API's age and maximum.
    PasswordExpiry::DirectoryAnswer net = a;
    net.reached = readOverNetApi(&net);
    return net.reached ? net : ldap;
}
#else
bool led(const char *suffix)
{
    for (const QFileInfo &fi : QDir(QStringLiteral("/sys/class/leds")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        if (!fi.fileName().endsWith(QLatin1String(suffix)))
            continue;
        QFile f(fi.absoluteFilePath() + QStringLiteral("/brightness"));
        if (f.open(QIODevice::ReadOnly) && f.readAll().trimmed().toInt() > 0)
            return true;
    }
    return false;
}
#endif

class Keyboard : public KeyboardV1_1SimpleSource
{
public:
    Keyboard()
    {
        setPasswordDays(-1);
        // Caps Lock has no event a provider can hear: three looks a second,
        // fewer on battery, few while locked (docs/power.md).
        if (fakeFile().isEmpty()) {
            UShellNT::pace(m_poll, 300, [this] { poll(); });
        } else {
            m_poll.setInterval(100);
            QObject::connect(&m_poll, &QTimer::timeout, this, [this] { poll(); });
        }
        m_poll.start();
        m_hourly.setInterval(3600 * 1000);
        QObject::connect(&m_hourly, &QTimer::timeout, this, [this] {
            if (fakeFile().isEmpty() || !directoryFake().isEmpty())
                showPassword(); // a day may have passed
            askPassword();
        });
        m_hourly.start();
        poll();
        askPassword();
    }
    ~Keyboard() override
    {
        // A domain controller that does not answer can hold the reading
        // thread for longer: then it is left to the process exit (deleting
        // a running QThread aborts the process).
        if (UShellNT::stopWorker(m_thread, 5000))
            delete m_thread;
    }

    void switchTo(QString id) override
    {
        if (!fakeFile().isEmpty()) {
            QJsonObject o = readFake();
            o.insert(QStringLiteral("layout"), id);
            QFile f(fakeFile());
            if (f.open(QIODevice::WriteOnly))
                f.write(QJsonDocument(o).toJson());
            logFake(QStringLiteral("layout ") + id);
            return;
        }
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        bool ok = false;
        const HKL hkl = HKL(quintptr(id.toULongLong(&ok, 16)));
        if (ok)
            if (const HWND front = GetForegroundWindow())
                PostMessageW(front, WM_INPUTLANGCHANGEREQUEST, 0, LPARAM(hkl));
#endif
    }

    void changePassword() override
    {
        if (!fakeFile().isEmpty()) {
            logFake(QStringLiteral("change password"));
            return;
        }
        if (hermetic())
            return;
#ifdef Q_OS_WIN
        // The Windows Security screen (what Ctrl+Alt+Del shows).
        ShellExecuteW(nullptr, L"open", L"explorer.exe", L"shell:::{2559a1f2-21d7-11d4-bdaf-00c04f60b9f0}", nullptr, SW_SHOWNORMAL);
#endif
    }

private:
    void poll()
    {
#ifdef Q_OS_WIN
        // Three looks a second for Caps Lock: none while the session is
        // locked (the lock screen is another desktop; nobody sees ours).
        if (fakeFile().isEmpty()) {
            HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
            if (!desk)
                return;
            CloseDesktop(desk);
        }
#endif
        bool caps = false, num = false;
        QVariantList layouts;
        QString layout;
        if (!fakeFile().isEmpty()) {
            const QJsonObject o = readFake();
            caps = o.value(QStringLiteral("capsLock")).toBool();
            num = o.value(QStringLiteral("numLock")).toBool();
            layouts = o.value(QStringLiteral("layouts")).toArray().toVariantList();
            layout = o.value(QStringLiteral("layout")).toString();
            // The made-up domain controller, when there, says the password.
            if (directoryFake().isEmpty()) {
                setPasswordDays(o.value(QStringLiteral("passwordDays")).toInt(-1));
                setDomain(o.value(QStringLiteral("domain")).toString());
            }
        } else {
#ifdef Q_OS_WIN
            caps = GetKeyState(VK_CAPITAL) & 1;
            num = GetKeyState(VK_NUMLOCK) & 1;
            // The list rarely changes: every 10th look.
            if (m_layoutTicks++ % 10 == 0)
                m_layouts = readLayouts();
            layouts = m_layouts;
            layout = currentLayout();
#else
            caps = led("::capslock");
            num = led("::numlock");
#endif
        }
        askAgainIfTheDirectoryChanged();
        setCapsLock(caps);
        setNumLock(num);
        if (layouts != this->layouts())
            setLayouts(layouts);
        setLayout(layout);
    }

    void askPassword()
    {
        const QString fake = directoryFake();
#ifndef Q_OS_WIN
        if (fake.isEmpty())
            return; // no domain password off Windows
#else
        if (fake.isEmpty() && !fakeFile().isEmpty())
            return; // a made-up keyboard says the days itself
#endif
        if (m_thread && m_thread->isRunning()) {
            m_askAgain = true;
            return;
        }
        delete m_thread;
        // The thread does not capture `this`: it may outlive the provider
        // (see ~Keyboard). Its result is read when it has finished, by a
        // connection that goes with this object.
        auto result = std::make_shared<PasswordExpiry::Expiry>();
        const QString cache = cacheFile();
        m_thread = QThread::create([result, fake, cache] {
#ifdef Q_OS_WIN
            const PasswordExpiry::DirectoryAnswer answer = fake.isEmpty() ? readDirectory() : readDirectoryFake(fake);
#else
            const PasswordExpiry::DirectoryAnswer answer = readDirectoryFake(fake);
#endif
            *result = PasswordExpiry::resolve(answer, cache, QDateTime::currentDateTimeUtc());
        });
        QObject::connect(m_thread, &QThread::finished, this, [this, result] {
            m_expiry = *result;
            showPassword();
            if (m_askAgain) {
                // Asked again while it ran (the made-up directory changed):
                // once more, when the thread has quite ended (it says
                // finished a moment before; deleting it sooner aborts).
                m_askAgain = false;
                m_thread->wait();
                askPassword();
            }
        });
        m_thread->start();
    }

    // The days follow the clock between two asks (an hour apart).
    void showPassword()
    {
        setPasswordDays(PasswordExpiry::daysLeft(m_expiry, QDateTime::currentDateTimeUtc()));
        setDomain(m_expiry.domain);
        setPasswordExpires(m_expiry.state == PasswordExpiry::Expiry::Expires ? m_expiry.expires : QDateTime());
        setPasswordAsOf(m_expiry.asOf);
    }

    // Tests: the made-up domain controller's file changed (or came or went).
    void askAgainIfTheDirectoryChanged()
    {
        const QString path = qEnvironmentVariable("USHELLNT_KEYBOARD_DIRECTORY_FAKE");
        if (path.isEmpty())
            return;
        const QFileInfo fi(path);
        const QString stamp = fi.exists() ? QString::number(fi.lastModified(QTimeZone::utc()).toMSecsSinceEpoch()) + QLatin1Char('/')
                                                + QString::number(fi.size())
                                          : QString();
        if (stamp == m_directoryStamp)
            return;
        m_directoryStamp = stamp;
        if (!stamp.isEmpty()) {
            askPassword();
            return;
        }
        // Gone: nothing known (the made-up keyboard, if any, says the days again).
        m_expiry = PasswordExpiry::Expiry();
        if (fakeFile().isEmpty()) {
            showPassword();
        } else {
            setPasswordExpires(QDateTime());
            setPasswordAsOf(QDateTime());
        }
    }

    QTimer m_poll, m_hourly;
    QThread *m_thread = nullptr;
    PasswordExpiry::Expiry m_expiry;
    bool m_askAgain = false;
    QString m_directoryStamp;
#ifdef Q_OS_WIN
    QVariantList m_layouts;
    int m_layoutTicks = 0;
#endif
};

} // namespace

class KeyboardPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<KeyboardV1_0SourceAPI>(&m_keyboard)
               && host->enableRemoting<KeyboardV1_1SourceAPI>(&m_keyboard);
    }

private:
    Keyboard m_keyboard;
};

#include "keyboard.moc"
