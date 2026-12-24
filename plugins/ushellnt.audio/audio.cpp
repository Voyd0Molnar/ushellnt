// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of audio/1.2 (and 1.1, 1.0): the default output device's volume
// and mute, the output devices, the apps playing sound with their own
// volume (the mixer), and (1.2) the default recording device's mute.
// Windows: Core Audio (IAudioEndpointVolume), with callbacks for volume
// changes and for a new default device, so nothing is polled. Linux: pactl
// (PulseAudio or PipeWire's pulse server), refreshed on `pactl subscribe`
// events.

#include <ushellnt/provider.h>
#include <ushellnt/lrucache.h>
#include <ushellnt/pace.h>

#include "audiologic.h"

#include "rep_audio_1_0_source.h"
#include "rep_audio_1_1_source.h"
#include "rep_audio_1_2_source.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRemoteObjectHostBase>
#include <QTimer>

#include <functional>
#include <iterator>
#include <string>
#include <QUrl>

namespace {
// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, the Linux build does not link it): what a test asks for is
// published, the machine's own volume, mute and devices never change.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}
} // namespace

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <initguid.h> // before the headers below: defines PKEY_Device_FriendlyName
#  include <mmdeviceapi.h>
#  include <endpointvolume.h>
#  include <propkeydef.h> // DEFINE_PROPERTYKEY, which the next one uses
#  include <functiondiscoverykeys_devpkey.h>
#  include <appmodel.h>
#  include <audioclient.h>
#  include <audiopolicy.h>
#  include <mmreg.h>
#  include "winshell.h"
#  include <QHash>
#  include <QMutex>
#  include <QSet>
#  include <QUrl>
#endif

namespace {

#ifdef Q_OS_WIN

// Making a device the default output: not in the public API. This COM
// interface is how the Sound control panel does it; it has kept its shape
// since Windows Vista (EarTrumpet and SoundSwitch use it the same way).
struct DeviceShareMode;
MIDL_INTERFACE("f8679f50-850a-41cf-9c72-430f290290c8")
IPolicyConfig : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX **) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX **) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX *, WAVEFORMATEX *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, DeviceShareMode *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, DeviceShareMode *) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY &, PROPVARIANT *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY &, PROPVARIANT *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR deviceId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
const CLSID CLSID_PolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

QString friendlyName(IMMDevice *device)
{
    QString name;
    IPropertyStore *store = nullptr;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
            name = QString::fromWCharArray(v.pwszVal);
        PropVariantClear(&v);
        store->Release();
    }
    return name;
}

QString deviceId(IMMDevice *device)
{
    LPWSTR id = nullptr;
    QString out;
    if (SUCCEEDED(device->GetId(&id)) && id) {
        out = QString::fromWCharArray(id);
        CoTaskMemFree(id);
    }
    return out;
}

// A packaged (Store) app's AUMID, which names it properly ("Media
// Player", not the exe's "Microsoft.Media.Player"); empty for other apps.
QString processAumid(DWORD pid)
{
    QString out;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        UINT32 length = 0;
        if (GetApplicationUserModelId(process, &length, nullptr) == ERROR_INSUFFICIENT_BUFFER && length > 0) {
            std::wstring buffer(length, L'\0');
            if (GetApplicationUserModelId(process, &length, buffer.data()) == ERROR_SUCCESS)
                out = QString::fromWCharArray(buffer.c_str());
        }
        CloseHandle(process);
    }
    return out;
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

// Has this process ended? Only "no such process" or an exit code count:
// a process we may not open (another user's, a protected one) still runs.
bool processGone(DWORD pid)
{
    if (pid == 0)
        return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return GetLastError() == ERROR_INVALID_PARAMETER;
    DWORD code = 0;
    const bool gone = GetExitCodeProcess(process, &code) && code != STILL_ACTIVE;
    CloseHandle(process);
    return gone;
}

// Passed with every change the provider makes itself, so the callback of
// that change is known as ours: a dragged slider then does not get the
// older values back one by one while it moves on.
const GUID kOwnChange = {0x6f1c2a4e, 0x93b7, 0x4d5a, {0x8e, 0x21, 0x5c, 0x0b, 0x7d, 0x44, 0xa9, 0x13}};

// Core Audio calls these on its own threads: they only post to the
// provider's thread. They are unregistered before the provider goes, and
// detached first: a callback already running on Core Audio's thread then
// posts to nobody instead of to a provider being destroyed.
class Callbacks : public IAudioEndpointVolumeCallback, public IMMNotificationClient
{
public:
    explicit Callbacks(QObject *target) : m_target(target) {}

    std::function<void(float, bool)> onVolume;
    std::function<void()> onDevice;

    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_refs); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = InterlockedDecrement(&m_refs);
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override
    {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioEndpointVolumeCallback))
            *out = static_cast<IAudioEndpointVolumeCallback *>(this);
        else if (iid == __uuidof(IMMNotificationClient))
            *out = static_cast<IMMNotificationClient *>(this);
        else
            return *out = nullptr, E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    void detach()
    {
        QMutexLocker lock(&m_lock);
        m_target = nullptr;
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override
    {
        if (!data || IsEqualGUID(data->guidEventContext, kOwnChange))
            return S_OK; // ours: the provider has shown that value already
        const float volume = data->fMasterVolume;
        const bool muted = data->bMuted;
        post([this, volume, muted] { onVolume(volume, muted); });
        return S_OK;
    }
    // Any role: a tool that sets only the console default still moves
    // where the sound goes; the recording side changes the microphone.
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return deviceChanged(), S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return deviceChanged(), S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return deviceChanged(), S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return deviceChanged(), S_OK; }
    // A device renamed in the Sound settings; other properties change often
    // and say nothing the provider shows.
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY key) override
    {
        if (IsEqualGUID(key.fmtid, PKEY_Device_FriendlyName.fmtid) && key.pid == PKEY_Device_FriendlyName.pid)
            deviceChanged();
        return S_OK;
    }

private:
    void deviceChanged()
    {
        post([this] { onDevice(); });
    }
    template <typename F>
    void post(F &&f)
    {
        QMutexLocker lock(&m_lock);
        if (m_target)
            QMetaObject::invokeMethod(m_target, std::forward<F>(f), Qt::QueuedConnection);
    }

    QMutex m_lock;
    QObject *m_target;
    LONG m_refs = 1;
};

class Audio : public AudioV1_2SimpleSource
{
public:
    Audio()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_callbacks = new Callbacks(this);
        m_callbacks->onVolume = [this](float v, bool m) {
            setVolume(double(v));
            setMuted(m);
        };
        m_callbacks->onDevice = [this] { m_rebind.start(); };
        // A new default device arrives as several events: bind once.
        m_rebind.setSingleShot(true);
        m_rebind.setInterval(150);
        QObject::connect(&m_rebind, &QTimer::timeout, this, [this] { bind(); });
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof(IMMDeviceEnumerator), reinterpret_cast<void **>(&m_enumerator))))
            m_enumerator->RegisterEndpointNotificationCallback(m_callbacks);
        bind();
        // The apps' sessions: read once a second (cheap, and a session's own
        // events would need a callback object per session).
        // Locked: nobody sees the mixer or the microphone dot, so none then;
        // every 2 s on battery (docs/power.md).
        UShellNT::pace(m_sessionPoll, 1000, [this] {
            readSessions();
            readMicrophone();
        });
        m_sessionPoll.start();
        readSessions();
    }
    ~Audio() override
    {
        m_callbacks->detach();
        unbind();
        if (m_enumerator) {
            m_enumerator->UnregisterEndpointNotificationCallback(m_callbacks);
            m_enumerator->Release();
        }
        m_callbacks->Release();
    }

    void requestVolume(double volume) override
    {
        if (hermetic())
            return AudioV1_2SimpleSource::setVolume(qBound(0.0, volume, 1.0));
        if (!m_endpoint)
            return;
        volume = qBound(0.0, volume, 1.0);
        if (FAILED(m_endpoint->SetMasterVolumeLevelScalar(float(volume), &kOwnChange)))
            return m_rebind.start(); // the device went (AUDCLNT_E_DEVICE_INVALIDATED): find the new one
        AudioV1_2SimpleSource::setVolume(volume);
    }
    void stepVolume(double delta) override
    {
        float now = 0;
        if (m_endpoint && SUCCEEDED(m_endpoint->GetMasterVolumeLevelScalar(&now)))
            requestVolume(double(now) + delta);
        else if (m_endpoint)
            m_rebind.start(); // the device went: the next key press finds the new one
    }
    void requestMuted(bool muted) override
    {
        if (hermetic())
            return AudioV1_2SimpleSource::setMuted(muted);
        if (!m_endpoint)
            return;
        if (FAILED(m_endpoint->SetMute(muted, &kOwnChange)))
            return m_rebind.start();
        AudioV1_2SimpleSource::setMuted(muted);
    }
    void setDefaultDevice(QString id) override
    {
        if (hermetic())
            return;
        IPolicyConfig *policy = nullptr;
        if (FAILED(CoCreateInstance(CLSID_PolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig),
                                    reinterpret_cast<void **>(&policy))) || !policy)
            return;
        const std::wstring wid = id.toStdWString();
        for (ERole role : {eConsole, eMultimedia, eCommunications})
            policy->SetDefaultEndpoint(wid.c_str(), role);
        policy->Release();
        // OnDefaultDeviceChanged follows and binds the new one.
    }
    void requestMicrophoneMuted(bool muted) override
    {
        if (hermetic())
            return;
        if (IAudioEndpointVolume *mic = microphone(nullptr)) {
            mic->SetMute(muted, &kOwnChange);
            mic->Release();
        }
        readMicrophone();
    }
    void requestAppVolume(QString sessionId, double volume) override
    {
        if (hermetic())
            return;
        withSession(sessionId, [volume](ISimpleAudioVolume *v) { v->SetMasterVolume(float(qBound(0.0, volume, 1.0)), &kOwnChange); });
        readSessions();
    }
    void requestAppMuted(QString sessionId, bool muted) override
    {
        if (hermetic())
            return;
        withSession(sessionId, [muted](ISimpleAudioVolume *v) { v->SetMute(muted, &kOwnChange); });
        readSessions();
    }

private:
    // Every session on the default device: fn(control, volume) for each.
    void eachSession(const std::function<void(IAudioSessionControl2 *, ISimpleAudioVolume *)> &fn)
    {
        IMMDevice *device = nullptr;
        if (!m_enumerator || FAILED(m_enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)))
            return;
        IAudioSessionManager2 *manager = nullptr;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&manager)))) {
            IAudioSessionEnumerator *sessions = nullptr;
            if (SUCCEEDED(manager->GetSessionEnumerator(&sessions))) {
                int count = 0;
                sessions->GetCount(&count);
                for (int i = 0; i < count; ++i) {
                    IAudioSessionControl *control = nullptr;
                    if (FAILED(sessions->GetSession(i, &control)) || !control)
                        continue;
                    IAudioSessionControl2 *control2 = nullptr;
                    ISimpleAudioVolume *volume = nullptr;
                    if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void **>(&control2)))
                        && SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume), reinterpret_cast<void **>(&volume))))
                        fn(control2, volume);
                    if (volume)
                        volume->Release();
                    if (control2)
                        control2->Release();
                    control->Release();
                }
                sessions->Release();
            }
            manager->Release();
        }
        device->Release();
    }
    static QString sessionIdOf(IAudioSessionControl2 *c)
    {
        LPWSTR id = nullptr;
        QString out;
        if (SUCCEEDED(c->GetSessionInstanceIdentifier(&id)) && id) {
            out = QString::fromWCharArray(id);
            CoTaskMemFree(id);
        }
        return out;
    }
    void withSession(const QString &sessionId, const std::function<void(ISimpleAudioVolume *)> &fn)
    {
        eachSession([&](IAudioSessionControl2 *c, ISimpleAudioVolume *v) {
            if (sessionIdOf(c) == sessionId)
                fn(v);
        });
    }
    void readSessions()
    {
        QVariantList apps;
        QSet<DWORD> seen;
        eachSession([&](IAudioSessionControl2 *c, ISimpleAudioVolume *v) {
            AudioSessionState state = AudioSessionStateInactive;
            c->GetState(&state);
            DWORD pid = 0;
            c->GetProcessId(&pid);
            const bool system = c->IsSystemSoundsSession() == S_OK;
            const AudioLogic::SessionState s = state == AudioSessionStateExpired ? AudioLogic::SessionState::Expired
                                               : state == AudioSessionStateActive ? AudioLogic::SessionState::Active
                                                                                  : AudioLogic::SessionState::Inactive;
            // Only an inactive app's session asks Windows whether the app still runs.
            if (!AudioLogic::showSession(s, system, s == AudioLogic::SessionState::Inactive && !system && processGone(pid)))
                return;
            seen.insert(pid);
            // The app: its AUMID when packaged, else its exe (the appIds the
            // other providers use, see sdk/interfaces/README.md).
            QString path = system ? QString() : m_paths.value(pid);
            if (!system && path.isEmpty()) {
                path = processAumid(pid);
                if (path.isEmpty())
                    path = processPath(pid);
                m_paths.insert(pid, path);
            }
            QString name;
            QString nameId; // the shell shows it in the user's language (core/host/providertext.h)
            if (system) {
                name = QStringLiteral("System sounds");
                nameId = QStringLiteral("audio.system");
            } else {
                LPWSTR display = nullptr;
                if (SUCCEEDED(c->GetDisplayName(&display)) && display) {
                    name = QString::fromWCharArray(display);
                    CoTaskMemFree(display);
                }
                // "@%SystemRoot%\..." resource names and empty ones: the app's own name.
                if (AudioLogic::wantsAppName(name)) {
                    name = path.isEmpty() ? QStringLiteral("App %1").arg(pid) : m_names.value(path);
                    if (path.isEmpty())
                        nameId = QStringLiteral("audio.app");
                }
                if (name.isEmpty()) {
                    name = WinShell::displayName(path);
                    m_names.insert(path, name);
                }
            }
            QUrl icon;
            if (!path.isEmpty()) {
                if (!m_icons.contains(path))
                    m_icons.insert(path, WinShell::iconFor(path));
                icon = m_icons.value(path);
            }
            float level = 0;
            BOOL muted = FALSE;
            v->GetMasterVolume(&level);
            v->GetMute(&muted);
            apps.append(QVariantMap{{QStringLiteral("sessionId"), sessionIdOf(c)},
                                    {QStringLiteral("appId"), path},
                                    {QStringLiteral("name"), name},
                                    {QStringLiteral("nameId"), nameId},
                                    {QStringLiteral("nameArgs"), QVariantList{qulonglong(pid)}},
                                    {QStringLiteral("iconUrl"), icon},
                                    {QStringLiteral("volume"), double(level)},
                                    {QStringLiteral("muted"), bool(muted)},
                                    {QStringLiteral("active"), state == AudioSessionStateActive}});
        });
        AudioLogic::keepOnly(m_paths, seen);
        if (apps != this->apps())
            setApps(apps);
    }
    void readDevices()
    {
        QVariantList list;
        IMMDeviceCollection *all = nullptr;
        QString defaultId;
        IMMDevice *def = nullptr;
        if (m_enumerator && SUCCEEDED(m_enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &def))) {
            defaultId = deviceId(def);
            def->Release();
        }
        if (m_enumerator && SUCCEEDED(m_enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all))) {
            UINT count = 0;
            all->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice *d = nullptr;
                if (FAILED(all->Item(i, &d)) || !d)
                    continue;
                const QString id = deviceId(d);
                list.append(QVariantMap{{QStringLiteral("id"), id},
                                        {QStringLiteral("name"), friendlyName(d)},
                                        {QStringLiteral("isDefault"), id == defaultId}});
                d->Release();
            }
            all->Release();
        }
        setDevices(list);
    }
    // The default recording device: the communications one (call apps use
    // it), else the console one. The caller releases it.
    IAudioEndpointVolume *microphone(QString *name)
    {
        IMMDevice *device = nullptr;
        if (!m_enumerator
            || (FAILED(m_enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &device))
                && FAILED(m_enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device))))
            return nullptr;
        if (name) {
            IPropertyStore *store = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
                    *name = QString::fromWCharArray(v.pwszVal);
                PropVariantClear(&v);
                store->Release();
            }
        }
        IAudioEndpointVolume *volume = nullptr;
        device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&volume));
        device->Release();
        return volume;
    }
    void readMicrophone()
    {
        QString name;
        IAudioEndpointVolume *mic = microphone(&name);
        BOOL muted = FALSE;
        if (mic) {
            mic->GetMute(&muted);
            mic->Release();
        }
        setHasMicrophone(mic != nullptr);
        setMicrophoneName(name);
        setMicrophoneMuted(muted);
    }

    void unbind()
    {
        if (m_endpoint) {
            m_endpoint->UnregisterControlChangeNotify(m_callbacks);
            m_endpoint->Release();
            m_endpoint = nullptr;
        }
    }
    void bind()
    {
        unbind();
        IMMDevice *device = nullptr;
        if (!m_enumerator || FAILED(m_enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) {
            setHasDevice(false);
            setDeviceName(QString());
            AudioV1_2SimpleSource::setVolume(-1);
            readDevices();
            readMicrophone();
            return;
        }
        QString name;
        IPropertyStore *store = nullptr;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
                name = QString::fromWCharArray(v.pwszVal);
            PropVariantClear(&v);
            store->Release();
        }
        if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void **>(&m_endpoint)))) {
            m_endpoint->RegisterControlChangeNotify(m_callbacks);
            float volume = 0;
            BOOL muted = FALSE;
            m_endpoint->GetMasterVolumeLevelScalar(&volume);
            m_endpoint->GetMute(&muted);
            AudioV1_2SimpleSource::setVolume(double(volume));
            AudioV1_2SimpleSource::setMuted(muted);
        }
        device->Release();
        setDeviceName(name);
        setHasDevice(m_endpoint != nullptr);
        readDevices();
        readMicrophone(); // a new default recording device arrives the same way
    }

    IMMDeviceEnumerator *m_enumerator = nullptr;
    IAudioEndpointVolume *m_endpoint = nullptr;
    Callbacks *m_callbacks = nullptr;
    QTimer m_rebind;
    QTimer m_sessionPoll;
    QHash<DWORD, QString> m_paths;   // pid -> AUMID or exe
    // Capped (sdk/include/ushellnt/lrucache.h): every app that ever made a
    // sound, for weeks - an updated app in a new versioned folder is a new key.
    UShellNT::LruCache<QString, QString> m_names{256}; // exe -> display name
    UShellNT::LruCache<QString, QUrl> m_icons{256};    // exe -> icon file
};

#else

// pactl in the C locale and with JSON output (pactl 16+): the numbers and
// words of the plain output are translated.
class Audio : public AudioV1_2SimpleSource
{
public:
    Audio()
    {
        m_refresh.setSingleShot(true);
        m_refresh.setInterval(60); // events come in bursts
        QObject::connect(&m_refresh, &QTimer::timeout, this, [this] { refresh(); });

        m_subscribe.setProcessEnvironment(env());
        QObject::connect(&m_subscribe, &QProcess::readyReadStandardOutput, this, [this] {
            while (m_subscribe.canReadLine()) {
                const QByteArray line = m_subscribe.readLine();
                if (line.contains("sink") || line.contains("server"))
                    m_refresh.start();
            }
        });
        // Without events (no pactl, server restarting) look every 5 s.
        m_poll.setInterval(5000);
        QObject::connect(&m_poll, &QTimer::timeout, this, [this] { subscribe(); refresh(); });
        m_poll.start();
        subscribe();
        refresh();
    }
    ~Audio() override
    {
        m_subscribe.kill();
        m_subscribe.waitForFinished(1000);
    }

    void requestVolume(double volume) override
    {
        volume = qBound(0.0, volume, 1.0);
        if (hermetic())
            return AudioV1_2SimpleSource::setVolume(volume);
        pactl({QStringLiteral("set-sink-volume"), QStringLiteral("@DEFAULT_SINK@"),
               QString::number(qRound(volume * 65536))});
        AudioV1_2SimpleSource::setVolume(volume);
    }
    void stepVolume(double delta) override
    {
        // pactl adds relative steps itself, but past 100 % too: clamp here
        // from the last known value, then read back.
        if (volume() >= 0)
            requestVolume(volume() + delta);
    }
    void requestMuted(bool muted) override
    {
        if (hermetic())
            return AudioV1_2SimpleSource::setMuted(muted);
        pactl({QStringLiteral("set-sink-mute"), QStringLiteral("@DEFAULT_SINK@"),
               muted ? QStringLiteral("1") : QStringLiteral("0")});
        AudioV1_2SimpleSource::setMuted(muted);
    }
    void requestMicrophoneMuted(bool muted) override
    {
        if (hermetic())
            return setMicrophoneMuted(muted);
        pactl({QStringLiteral("set-source-mute"), QStringLiteral("@DEFAULT_SOURCE@"),
               muted ? QStringLiteral("1") : QStringLiteral("0")});
        setMicrophoneMuted(muted);
    }
    void setDefaultDevice(QString id) override
    {
        if (hermetic())
            return;
        pactl({QStringLiteral("set-default-sink"), id});
    }
    void requestAppVolume(QString sessionId, double volume) override
    {
        if (hermetic())
            return;
        pactl({QStringLiteral("set-sink-input-volume"), sessionId, QString::number(qRound(qBound(0.0, volume, 1.0) * 65536))});
    }
    void requestAppMuted(QString sessionId, bool muted) override
    {
        if (hermetic())
            return;
        pactl({QStringLiteral("set-sink-input-mute"), sessionId, muted ? QStringLiteral("1") : QStringLiteral("0")});
    }

private:
    static QProcessEnvironment env()
    {
        QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
        e.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
        return e;
    }
    void pactl(const QStringList &args)
    {
        auto *p = new QProcess(this);
        p->setProcessEnvironment(env());
        QObject::connect(p, &QProcess::finished, p, &QObject::deleteLater);
        QObject::connect(p, &QProcess::errorOccurred, p, &QObject::deleteLater);
        p->start(QStringLiteral("pactl"), args);
    }
    void subscribe()
    {
        if (m_subscribe.state() == QProcess::NotRunning)
            m_subscribe.start(QStringLiteral("pactl"), {QStringLiteral("subscribe")});
        if (m_subscribe.state() != QProcess::NotRunning)
            m_poll.setInterval(30000); // events work; a slow look only for a restarted server
    }
    void refresh()
    {
        if (m_reading)
            return m_refresh.start();
        m_reading = true;
        auto *p = new QProcess(this);
        p->setProcessEnvironment(env());
        QObject::connect(p, &QProcess::finished, this, [this, p](int code) {
            m_reading = false;
            p->deleteLater();
            QJsonObject info;
            QJsonArray sinks, inputs, sources;
            int arrays = 0;
            for (const QByteArray &line : p->readAllStandardOutput().split('\n')) {
                const QJsonDocument doc = QJsonDocument::fromJson(line);
                if (doc.isObject())
                    info = doc.object();
                else if (doc.isArray())
                    (arrays == 0 ? sinks : arrays == 1 ? inputs : sources) = doc.array(), ++arrays;
            }
            // The microphone: the default source (never an output's monitor).
            const QString source = info.value(QLatin1String("default_source_name")).toString();
            QJsonObject mic;
            for (const QJsonValue &v : std::as_const(sources))
                if (v.toObject().value(QLatin1String("name")).toString() == source && !source.endsWith(QLatin1String(".monitor")))
                    mic = v.toObject();
            setHasMicrophone(!mic.isEmpty());
            setMicrophoneName(mic.value(QLatin1String("description")).toString());
            setMicrophoneMuted(mic.value(QLatin1String("mute")).toBool());
            const QString sink = info.value(QLatin1String("default_sink_name")).toString();
            // The devices, and the apps (sink inputs) with their loudest channel.
            auto loudest = [](const QJsonObject &o) {
                double v = 0;
                for (const QJsonValue &c : o.value(QLatin1String("volume")).toObject())
                    v = qMax(v, c.toObject().value(QLatin1String("value")).toDouble() / 65536.0);
                return qMin(v, 1.0);
            };
            QVariantList devices;
            for (const QJsonValue &v : std::as_const(sinks)) {
                const QJsonObject o = v.toObject();
                devices.append(QVariantMap{{QStringLiteral("id"), o.value(QLatin1String("name")).toString()},
                                           {QStringLiteral("name"), o.value(QLatin1String("description")).toString()},
                                           {QStringLiteral("isDefault"), o.value(QLatin1String("name")).toString() == sink}});
            }
            setDevices(devices);
            QVariantList apps;
            for (const QJsonValue &v : std::as_const(inputs)) {
                const QJsonObject o = v.toObject();
                const QJsonObject props = o.value(QLatin1String("properties")).toObject();
                QString name = props.value(QLatin1String("application.name")).toString();
                if (name.isEmpty())
                    name = props.value(QLatin1String("media.name")).toString();
                apps.append(QVariantMap{{QStringLiteral("sessionId"), QString::number(o.value(QLatin1String("index")).toInt())},
                                        {QStringLiteral("appId"), props.value(QLatin1String("application.process.binary")).toString()},
                                        {QStringLiteral("name"), name},
                                        {QStringLiteral("iconUrl"), QUrl()},
                                        {QStringLiteral("volume"), loudest(o)},
                                        {QStringLiteral("muted"), o.value(QLatin1String("mute")).toBool()},
                                        {QStringLiteral("active"), !o.value(QLatin1String("corked")).toBool()}});
            }
            setApps(apps);
            QJsonObject found;
            for (const QJsonValue &v : std::as_const(sinks))
                if (v.toObject().value(QLatin1String("name")).toString() == sink)
                    found = v.toObject();
            if (code != 0 || found.isEmpty()) {
                setHasDevice(false);
                setDeviceName(QString());
                AudioV1_2SimpleSource::setVolume(-1);
                return;
            }
            // The loudest channel, as pactl's own "volume" shows it.
            double volume = 0;
            const QJsonObject channels = found.value(QLatin1String("volume")).toObject();
            for (const QJsonValue &c : channels)
                volume = qMax(volume, c.toObject().value(QLatin1String("value")).toDouble() / 65536.0);
            setHasDevice(true);
            setDeviceName(found.value(QLatin1String("description")).toString());
            AudioV1_2SimpleSource::setVolume(qMin(volume, 1.0));
            AudioV1_2SimpleSource::setMuted(found.value(QLatin1String("mute")).toBool());
        });
        QObject::connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            m_reading = false;
            p->deleteLater();
            setHasDevice(false);
        });
        // One call, four JSON documents, each on its own line.
        p->start(QStringLiteral("sh"), {QStringLiteral("-c"),
                                        QStringLiteral("pactl -f json info && echo && pactl -f json list sinks"
                                                       " && echo && pactl -f json list sink-inputs"
                                                       " && echo && pactl -f json list sources")});
    }

    QProcess m_subscribe;
    QTimer m_refresh;
    QTimer m_poll;
    bool m_reading = false;
};

#endif

} // namespace

class AudioPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<AudioV1_0SourceAPI>(&m_audio) &&
               host->enableRemoting<AudioV1_1SourceAPI>(&m_audio) &&
               host->enableRemoting<AudioV1_2SourceAPI>(&m_audio);
    }

private:
    Audio m_audio;
};

#include "audio.moc"
