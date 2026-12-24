// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of privacy/1.0: which apps use the microphone, the camera or the
// location right now.
//
// Windows: the capability access manager's ConsentStore - one key per app
// under HKCU (and HKLM) ...\CapabilityAccessManager\ConsentStore\<kind>
// (microphone, webcam, location), Store apps by package family name and the
// others under NonPackaged by path ("C:#Program Files#app.exe"); an app is
// using the device while LastUsedTimeStart is set and LastUsedTimeStop is 0.
// Windows stopped updating the store on some 26H2 machines, so for the
// microphone the active capture sessions of Core Audio count too (read
// without opening a stream of our own, which would itself light the icon).
//
// Linux: the microphone from PipeWire / PulseAudio (`pactl -f json list
// source-outputs`, monitors of outputs left out), the camera from the
// processes of this user holding /dev/video*; no location.
//
// Read every 2 s (3 s on Linux): cheap, and an indicator must not lag.
// USHELLNT_PRIVACY_FAKE names a JSON file with the rows to report instead
// (tests); openSettings then appends the kind to <file>.opened.

#include <ushellnt/provider.h>
#include <ushellnt/pace.h>

#include "hermetic.h"
#include "rep_privacy_1_0_source.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRemoteObjectHostBase>
#include <QSet>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <mmdeviceapi.h>
#  include <audioclient.h>
#  include <audiopolicy.h>
#  include <shellapi.h>
#  include "winshell.h"
#  include <iterator>
#endif

namespace {

struct Row
{
    QString kind, appId, appName, iconUrl;
    qint64 since = 0;
    QVariantMap toMap() const
    {
        return {{QStringLiteral("kind"), kind}, {QStringLiteral("appId"), appId}, {QStringLiteral("appName"), appName},
                {QStringLiteral("iconUrl"), iconUrl}, {QStringLiteral("since"), since}};
    }
};

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_PRIVACY_FAKE");
}

QList<Row> readFake()
{
    QList<Row> rows;
    QFile f(fakeFile());
    if (!f.open(QIODevice::ReadOnly))
        return rows;
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        rows.append({o.value(QStringLiteral("kind")).toString(), o.value(QStringLiteral("appId")).toString(),
                     o.value(QStringLiteral("appName")).toString(), o.value(QStringLiteral("iconUrl")).toString(),
                     qint64(o.value(QStringLiteral("since")).toDouble())});
    }
    return rows;
}

#ifdef Q_OS_WIN

qint64 fileTimeToMs(quint64 ft)
{
    // FILETIME counts 100 ns since 1601; the epoch is 11644473600 s later.
    return ft > 116444736000000000ULL ? qint64((ft - 116444736000000000ULL) / 10000) : 0;
}

quint64 qwordValue(HKEY key, const wchar_t *name)
{
    quint64 value = 0;
    DWORD size = sizeof value;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_QWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return 0;
    return value;
}

QStringList subkeys(HKEY key)
{
    QStringList names;
    wchar_t name[512];
    for (DWORD i = 0;; ++i) {
        DWORD length = DWORD(std::size(name));
        if (RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        names << QString::fromWCharArray(name, int(length));
    }
    return names;
}

// "Microsoft.WindowsCamera_8wekyb3d8bbwe" → its display name, through the
// usual "<family>!App" AUMID; else the last part of the package name.
QString packagedName(const QString &family)
{
    const QString name = WinShell::displayName(family + QStringLiteral("!App"));
    if (!name.isEmpty() && !name.contains(QLatin1Char('!')))
        return name;
    return family.section(QLatin1Char('_'), 0, 0).section(QLatin1Char('.'), -1);
}

QString desktopName(const QString &path)
{
    const QString name = WinShell::displayName(path);
    return name.isEmpty() ? QFileInfo(path).completeBaseName() : name;
}

// One ConsentStore capability: the apps using it now.
void readConsent(HKEY root, const wchar_t *capability, const QString &kind, QList<Row> *rows)
{
    const std::wstring base = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + capability;
    HKEY store = nullptr;
    if (RegOpenKeyExW(root, base.c_str(), 0, KEY_READ, &store) != ERROR_SUCCESS)
        return;
    auto check = [&](HKEY parent, const QString &sub, bool packaged) {
        HKEY app = nullptr;
        if (RegOpenKeyExW(parent, reinterpret_cast<const wchar_t *>(sub.utf16()), 0, KEY_READ, &app) != ERROR_SUCCESS)
            return;
        const quint64 start = qwordValue(app, L"LastUsedTimeStart");
        const quint64 stop = qwordValue(app, L"LastUsedTimeStop");
        RegCloseKey(app);
        if (start == 0 || stop != 0)
            return;
        Row r;
        r.kind = kind;
        r.since = fileTimeToMs(start);
        if (packaged) {
            r.appId = sub;
            r.appName = packagedName(sub);
            r.iconUrl = WinShell::iconFor(sub + QStringLiteral("!App")).toString();
        } else {
            r.appId = QString(sub).replace(QLatin1Char('#'), QLatin1Char('\\'));
            r.appName = desktopName(r.appId);
            r.iconUrl = WinShell::iconFor(r.appId).toString();
        }
        rows->append(r);
    };
    for (const QString &sub : subkeys(store)) {
        if (sub == QLatin1String("NonPackaged")) {
            HKEY nonPackaged = nullptr;
            if (RegOpenKeyExW(store, L"NonPackaged", 0, KEY_READ, &nonPackaged) == ERROR_SUCCESS) {
                for (const QString &app : subkeys(nonPackaged))
                    check(nonPackaged, app, false);
                RegCloseKey(nonPackaged);
            }
        } else {
            check(store, sub, true);
        }
    }
    RegCloseKey(store);
}

QString processPath(DWORD pid)
{
    QString path;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buffer[MAX_PATH * 2];
        DWORD size = DWORD(std::size(buffer));
        if (QueryFullProcessImageNameW(process, 0, buffer, &size))
            path = QString::fromWCharArray(buffer, int(size));
        CloseHandle(process);
    }
    return path;
}

// The programs with an active capture session on any microphone.
QStringList capturingPrograms()
{
    QStringList paths;
    IMMDeviceEnumerator *enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void **>(&enumerator))))
        return paths;
    IMMDeviceCollection *devices = nullptr;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &devices))) {
        UINT count = 0;
        devices->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice *device = nullptr;
            if (FAILED(devices->Item(i, &device)))
                continue;
            IAudioSessionManager2 *manager = nullptr;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void **>(&manager)))) {
                IAudioSessionEnumerator *sessions = nullptr;
                if (SUCCEEDED(manager->GetSessionEnumerator(&sessions))) {
                    int n = 0;
                    sessions->GetCount(&n);
                    for (int s = 0; s < n; ++s) {
                        IAudioSessionControl *control = nullptr;
                        if (FAILED(sessions->GetSession(s, &control)))
                            continue;
                        IAudioSessionControl2 *c = nullptr;
                        if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void **>(&c)))) {
                            AudioSessionState state = AudioSessionStateInactive;
                            c->GetState(&state);
                            DWORD pid = 0;
                            c->GetProcessId(&pid);
                            if (state == AudioSessionStateActive && c->IsSystemSoundsSession() != S_OK && pid != 0) {
                                const QString path = processPath(pid);
                                if (!path.isEmpty())
                                    paths << path;
                            }
                            c->Release();
                        }
                        control->Release();
                    }
                    sessions->Release();
                }
                manager->Release();
            }
            device->Release();
        }
        devices->Release();
    }
    enumerator->Release();
    return paths;
}

QList<Row> readSystem()
{
    QList<Row> rows;
    const struct { const wchar_t *capability; const char *kind; } caps[] = {
        {L"microphone", "microphone"}, {L"webcam", "camera"}, {L"location", "location"}};
    for (const auto &cap : caps) {
        readConsent(HKEY_CURRENT_USER, cap.capability, QString::fromLatin1(cap.kind), &rows);
        readConsent(HKEY_LOCAL_MACHINE, cap.capability, QString::fromLatin1(cap.kind), &rows);
    }
    // Core Audio's capture sessions, for what the store did not say.
    for (const QString &path : capturingPrograms()) {
        const bool known = std::any_of(rows.begin(), rows.end(), [&](const Row &r) {
            return r.kind == QLatin1String("microphone") && r.appId.compare(path, Qt::CaseInsensitive) == 0;
        });
        if (!known)
            rows.append({QStringLiteral("microphone"), path, desktopName(path), WinShell::iconFor(path).toString(), 0});
    }
    return rows;
}

void openSystemSettings(const QString &kind)
{
    const QString page = kind == QLatin1String("camera") ? QStringLiteral("ms-settings:privacy-webcam")
                       : kind == QLatin1String("location") ? QStringLiteral("ms-settings:privacy-location")
                                                           : QStringLiteral("ms-settings:privacy-microphone");
    ShellExecuteW(nullptr, L"open", reinterpret_cast<const wchar_t *>(page.utf16()), nullptr, nullptr, SW_SHOWNORMAL);
}

#else

// PipeWire / PulseAudio streams recording from a real source (not the
// monitor of an output: a visualiser is not using the microphone).
void readMicrophone(QList<Row> *rows)
{
    auto pactl = [](const QStringList &args) {
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
        p.setProcessEnvironment(env);
        p.start(QStringLiteral("pactl"), args);
        if (!p.waitForFinished(2000))
            p.kill();
        return QJsonDocument::fromJson(p.readAllStandardOutput()).array();
    };
    QSet<qint64> monitors;
    for (const QJsonValue &v : pactl({QStringLiteral("-f"), QStringLiteral("json"), QStringLiteral("list"), QStringLiteral("sources")})) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("name")).toString().endsWith(QLatin1String(".monitor")))
            monitors.insert(o.value(QStringLiteral("index")).toInteger());
    }
    QSet<QString> seen;
    for (const QJsonValue &v : pactl({QStringLiteral("-f"), QStringLiteral("json"), QStringLiteral("list"), QStringLiteral("source-outputs")})) {
        const QJsonObject o = v.toObject();
        if (monitors.contains(o.value(QStringLiteral("source")).toInteger()))
            continue;
        const QJsonObject props = o.value(QStringLiteral("properties")).toObject();
        const QString binary = props.value(QStringLiteral("application.process.binary")).toString();
        QString name = props.value(QStringLiteral("application.name")).toString();
        if (name.isEmpty())
            name = binary;
        const QString id = binary.isEmpty() ? name : binary;
        if (id.isEmpty() || seen.contains(id))
            continue;
        seen.insert(id);
        rows->append({QStringLiteral("microphone"), id, name, QString(), 0});
    }
}

// The processes of this user that hold a video device open.
void readCamera(QList<Row> *rows)
{
    QSet<QString> seen;
    const QDir proc(QStringLiteral("/proc"));
    for (const QString &pid : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        pid.toLongLong(&numeric);
        if (!numeric)
            continue;
        const QDir fds(proc.absoluteFilePath(pid + QStringLiteral("/fd")));
        const QStringList entries = fds.entryList(QDir::System | QDir::NoDotAndDotDot);
        const bool video = std::any_of(entries.begin(), entries.end(), [&](const QString &fd) {
            return QFileInfo(fds.absoluteFilePath(fd)).symLinkTarget().startsWith(QLatin1String("/dev/video"));
        });
        if (!video)
            continue;
        const QString exe = QFileInfo(proc.absoluteFilePath(pid + QStringLiteral("/exe"))).symLinkTarget();
        QFile comm(proc.absoluteFilePath(pid + QStringLiteral("/comm")));
        QString name = comm.open(QIODevice::ReadOnly) ? QString::fromUtf8(comm.readAll().trimmed()) : QString();
        if (name.isEmpty())
            name = QFileInfo(exe).fileName();
        const QString id = exe.isEmpty() ? name : exe;
        if (seen.contains(id))
            continue;
        seen.insert(id);
        rows->append({QStringLiteral("camera"), id, name, QString(), 0});
    }
}

QList<Row> readSystem()
{
    QList<Row> rows;
    readMicrophone(&rows);
    readCamera(&rows);
    return rows;
}

void openSystemSettings(const QString &)
{
    // No common privacy page on Linux desktops.
}

#endif

class Privacy : public PrivacyV1_0SimpleSource
{
public:
    Privacy()
    {
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const int every = 2000;
#else
        const int every = 3000;
#endif
        if (!fakeFile().isEmpty()) {
            m_timer.setInterval(200);
            QObject::connect(&m_timer, &QTimer::timeout, this, [this] { update(); });
        } else {
            // The camera and microphone in use: for the eye (the dot), so
            // none while locked, half as often on battery (docs/power.md).
            UShellNT::pace(m_timer, every, [this] { update(); });
        }
        m_timer.start();
        update();
    }

    void openSettings(QString kind) override
    {
        if (!fakeFile().isEmpty()) {
            QFile f(fakeFile() + QStringLiteral(".opened"));
            if (f.open(QIODevice::Append))
                f.write(kind.toUtf8() + '\n');
            return;
        }
        if (Hermetic::on())
            return; // a hermetic test run (core/common/hermetic.h): no Settings page
        openSystemSettings(kind);
    }

private:
    void update()
    {
#ifdef Q_OS_WIN
        // Locked: nobody sees the dots; the next look after unlocking tells.
        if (fakeFile().isEmpty() && !WinShell::inputDesktopIsUsers())
            return;
#endif
        QList<Row> rows = fakeFile().isEmpty() ? readSystem() : readFake();
        // A steady order: by kind, then name - the list is compared whole.
        std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
            return a.kind != b.kind ? a.kind < b.kind : a.appName.localeAwareCompare(b.appName) < 0;
        });
        QVariantList list;
        for (const Row &r : std::as_const(rows))
            list.append(r.toMap());
        if (list != inUse())
            setInUse(list);
    }

    QTimer m_timer;
};

} // namespace

class PrivacyPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<PrivacyV1_0SourceAPI>(&m_privacy);
    }

private:
    Privacy m_privacy;
};

#include "privacy.moc"
