// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// brightness/1.0: the displays whose brightness can be set.
//
// Windows: external monitors over DDC/CI (dxva2: GetMonitorBrightness /
// SetMonitorBrightness, slow - tens of ms each) and a laptop's own panel
// through WMI (root\WMI WmiMonitorBrightness / WmiSetBrightness), all on a
// worker thread so the provider stays responsive; read every 5 s.
//
// Linux: /sys/class/backlight (a laptop's panel), read every 2 s; set
// through logind's Session.SetBrightness, which needs no root. Tests point
// USHELLNT_BACKLIGHT at a made-up folder, and then the files are written
// directly - a test never changes the real brightness.

#include <ushellnt/provider.h>
#include <ushellnt/workerthread.h>
#include <ushellnt/pace.h>

#include "rep_brightness_1_0_source.h"

#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QRemoteObjectHostBase>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <physicalmonitorenumerationapi.h>
#  include <highlevelmonitorconfigurationapi.h>
#  include <wbemidl.h>
#  include <vector>
#else
#  include <QDBusConnection>
#  include <QDBusMessage>
#endif

Q_LOGGING_CATEGORY(lcBright, "ushellnt.brightness")

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): the screens' brightness is read,
// never set.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

#ifdef Q_OS_WIN

// DDC/CI and WMI, on their own thread.
class Worker : public QObject
{
    Q_OBJECT

public:
    void start()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        connectWmi();
        auto *timer = new QTimer(this);
        // Nobody sees the screen while the session is locked: none then;
        // half as often on battery (docs/power.md).
        UShellNT::pace(*timer, 5000, [this] {
            if (!inputDesktopIsOurs())
                return;
            // DDC/CI talks to the monitor over its cable (tens of ms each,
            // some monitors flicker their own menu): every 30 s at rest,
            // the laptop panel's WMI value every 5 s. A change the user
            // makes here reads both at once (set()).
            refresh(++m_ticks % 6 == 0);
        });
        timer->start();
        refresh();
    }
    void refresh(bool ddc = true)
    {
        QVariantList list;
        // External monitors.
        if (!ddc)
            list = m_ddc;
        else forEachMonitor([&](const QString &device, int index, HANDLE physical, const QString &name) {
            DWORD low = 0, now = 0, high = 0;
            if (!GetMonitorBrightness(physical, &low, &now, &high) || high <= low)
                return;
            list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("ddc:%1#%2").arg(device).arg(index)},
                                    {QStringLiteral("name"), name.isEmpty() ? QStringLiteral("Monitor") : name},
                                    {QStringLiteral("nameId"), name.isEmpty() ? QStringLiteral("brightness.monitor") : QString()},
                                    {QStringLiteral("brightness"), double(now - low) / double(high - low)},
                                    {QStringLiteral("screen"), device},
                                    {QStringLiteral("internal"), false}});
        });
        if (ddc)
            m_ddc = list;
        // A laptop's own panel.
        for (const auto &[instance, level] : wmiPanels())
            list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("wmi:") + instance},
                                    {QStringLiteral("name"), QStringLiteral("Built-in display")},
                                    {QStringLiteral("nameId"), QStringLiteral("brightness.builtin")},
                                    {QStringLiteral("brightness"), level / 100.0},
                                    {QStringLiteral("screen"), QString()},
                                    {QStringLiteral("internal"), true}});
        emit displays(list);
    }
    void set(const QString &id, double value)
    {
        value = qBound(0.0, value, 1.0);
        if (id.startsWith(QLatin1String("ddc:"))) {
            const QString rest = id.mid(4);
            const QString device = rest.section(QLatin1Char('#'), 0, 0);
            const int wanted = rest.section(QLatin1Char('#'), 1).toInt();
            forEachMonitor([&](const QString &d, int index, HANDLE physical, const QString &) {
                if (d != device || index != wanted)
                    return;
                DWORD low = 0, now = 0, high = 0;
                if (GetMonitorBrightness(physical, &low, &now, &high) && high > low)
                    SetMonitorBrightness(physical, low + DWORD(qRound(value * (high - low))));
            });
        } else if (id.startsWith(QLatin1String("wmi:"))) {
            setWmi(id.mid(4), qRound(value * 100));
        }
        refresh();
    }

signals:
    void displays(const QVariantList &list);

private:
    // The locked screen (and the secure desktop of UAC) is not the user's
    // input desktop: OpenInputDesktop is refused then.
    static bool inputDesktopIsOurs()
    {
        HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (!desk)
            return false;
        CloseDesktop(desk);
        return true;
    }
    QVariantList m_ddc; // the monitors' last DDC/CI reading
    int m_ticks = 0;

    template<typename Fn>
    static void forEachMonitor(Fn fn)
    {
        std::vector<HMONITOR> monitors;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM data) -> BOOL {
            reinterpret_cast<std::vector<HMONITOR> *>(data)->push_back(m);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&monitors));
        for (HMONITOR m : monitors) {
            MONITORINFOEXW info{};
            info.cbSize = sizeof info;
            GetMonitorInfoW(m, &info);
            const QString device = QString::fromWCharArray(info.szDevice);
            DWORD count = 0;
            if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &count) || count == 0)
                continue;
            std::vector<PHYSICAL_MONITOR> physical(count);
            if (!GetPhysicalMonitorsFromHMONITOR(m, count, physical.data()))
                continue;
            for (DWORD i = 0; i < count; ++i)
                fn(device, int(i), physical[i].hPhysicalMonitor, QString::fromWCharArray(physical[i].szPhysicalMonitorDescription).trimmed());
            DestroyPhysicalMonitors(count, physical.data());
        }
    }
    void connectWmi()
    {
        IWbemLocator *locator = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                    reinterpret_cast<void **>(&locator))))
            return;
        BSTR ns = SysAllocString(L"ROOT\\WMI");
        if (SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &m_wmi)))
            CoSetProxyBlanket(m_wmi, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                              RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        SysFreeString(ns);
        locator->Release();
    }
    // Every active panel WMI knows: instance name and level 0..100.
    std::vector<std::pair<QString, int>> wmiPanels()
    {
        std::vector<std::pair<QString, int>> out;
        if (!m_wmi)
            return out;
        IEnumWbemClassObject *rows = nullptr;
        BSTR wql = SysAllocString(L"WQL");
        BSTR query = SysAllocString(L"SELECT InstanceName, CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        const HRESULT hr = m_wmi->ExecQuery(wql, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &rows);
        SysFreeString(wql);
        SysFreeString(query);
        if (FAILED(hr) || !rows)
            return out; // no such class: not a laptop
        IWbemClassObject *row = nullptr;
        ULONG got = 0;
        while (rows->Next(WBEM_INFINITE, 1, &row, &got) == S_OK && got) {
            VARIANT name, level;
            VariantInit(&name);
            VariantInit(&level);
            if (SUCCEEDED(row->Get(L"InstanceName", 0, &name, nullptr, nullptr)) && name.vt == VT_BSTR
                && SUCCEEDED(row->Get(L"CurrentBrightness", 0, &level, nullptr, nullptr)))
                out.emplace_back(QString::fromWCharArray(name.bstrVal), level.vt == VT_UI1 ? int(level.bVal) : int(level.lVal));
            VariantClear(&name);
            VariantClear(&level);
            row->Release();
        }
        rows->Release();
        return out;
    }
    void setWmi(const QString &instance, int level)
    {
        if (!m_wmi)
            return;
        IWbemClassObject *cls = nullptr, *signature = nullptr, *args = nullptr;
        BSTR className = SysAllocString(L"WmiMonitorBrightnessMethods");
        if (SUCCEEDED(m_wmi->GetObject(className, 0, nullptr, &cls, nullptr)) && cls
            && SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &signature, nullptr)) && signature
            && SUCCEEDED(signature->SpawnInstance(0, &args)) && args) {
            VARIANT timeout, value;
            VariantInit(&timeout);
            VariantInit(&value);
            timeout.vt = VT_I4;
            timeout.lVal = 0;
            value.vt = VT_UI1;
            value.bVal = BYTE(qBound(0, level, 100));
            args->Put(L"Timeout", 0, &timeout, 0);
            args->Put(L"Brightness", 0, &value, 0);
            const QString path = QStringLiteral("WmiMonitorBrightnessMethods.InstanceName='%1'")
                                     .arg(QString(instance).replace(QLatin1String("\\"), QLatin1String("\\\\")));
            BSTR objectPath = SysAllocString(reinterpret_cast<const wchar_t *>(path.utf16()));
            BSTR method = SysAllocString(L"WmiSetBrightness");
            m_wmi->ExecMethod(objectPath, method, 0, nullptr, args, nullptr, nullptr);
            SysFreeString(objectPath);
            SysFreeString(method);
        }
        if (args) args->Release();
        if (signature) signature->Release();
        if (cls) cls->Release();
        SysFreeString(className);
    }

    IWbemServices *m_wmi = nullptr;
};

class Brightness : public BrightnessV1_0SimpleSource
{
    Q_OBJECT

public:
    Brightness()
    {
        m_worker->moveToThread(m_thread);
        connect(m_worker, &Worker::displays, this, [this](const QVariantList &list) {
            if (list != displays())
                setDisplays(list);
        }, Qt::QueuedConnection);
        m_thread->start();
        QMetaObject::invokeMethod(m_worker, &Worker::start, Qt::QueuedConnection);
    }
    ~Brightness() override
    {
        // A monitor that does not answer over DDC/CI can hold the worker
        // for seconds: then the thread and its worker are left to the
        // process exit (a running QThread destroyed aborts the process).
        if (UShellNT::stopWorker(m_thread, 3000)) {
            delete m_worker;
            delete m_thread;
        }
    }
    void setBrightness(QString id, double value) override
    {
        if (hermetic())
            return; // a hermetic test run: the monitors' own brightness never changes
        Worker *worker = m_worker; // not `this`: the call runs on the worker's thread
        QMetaObject::invokeMethod(m_worker, [worker, id, value] { worker->set(id, value); }, Qt::QueuedConnection);
    }
    void stepBrightness(QString id, double delta) override
    {
        for (const QVariant &v : displays())
            if (v.toMap().value(QStringLiteral("id")).toString() == id)
                setBrightness(id, v.toMap().value(QStringLiteral("brightness")).toDouble() + delta);
    }

private:
    QThread *m_thread = new QThread;
    Worker *m_worker = new Worker;
};

#else

class Brightness : public BrightnessV1_0SimpleSource
{
    Q_OBJECT

public:
    Brightness()
    {
        m_root = qEnvironmentVariableIsSet("USHELLNT_BACKLIGHT") ? qEnvironmentVariable("USHELLNT_BACKLIGHT")
                                                                   : QStringLiteral("/sys/class/backlight");
        m_test = qEnvironmentVariableIsSet("USHELLNT_BACKLIGHT");
        m_timer.setInterval(2000);
        connect(&m_timer, &QTimer::timeout, this, &Brightness::read);
        m_timer.start();
        read();
    }
    void setBrightness(QString id, double value) override
    {
        const QDir dir(m_root + QLatin1Char('/') + id);
        const int max = number(dir, "max_brightness");
        if (max <= 0 || id.contains(QLatin1Char('/')))
            return;
        // Never quite 0: some panels go black and the user cannot find the
        // way back.
        const int raw = qBound(qMax(1, max / 100), int(qRound(qBound(0.0, value, 1.0) * max)), max);
        if (m_test) {
            QFile f(dir.filePath(QStringLiteral("brightness")));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(QByteArray::number(raw) + '\n');
        } else if (!hermetic()) {
            QDBusMessage call = QDBusMessage::createMethodCall(
                QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1/session/auto"),
                QStringLiteral("org.freedesktop.login1.Session"), QStringLiteral("SetBrightness"));
            call << QStringLiteral("backlight") << id << uint(raw);
            QDBusConnection::systemBus().call(call, QDBus::Block, 2000);
        }
        read();
    }
    void stepBrightness(QString id, double delta) override
    {
        for (const QVariant &v : displays())
            if (v.toMap().value(QStringLiteral("id")).toString() == id)
                setBrightness(id, v.toMap().value(QStringLiteral("brightness")).toDouble() + delta);
    }

private:
    static int number(const QDir &dir, const char *name)
    {
        QFile f(dir.filePath(QString::fromLatin1(name)));
        return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().toInt() : -1;
    }
    void read()
    {
        QVariantList list;
        for (const QString &name : QDir(m_root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System, QDir::Name)) {
            const QDir dir(m_root + QLatin1Char('/') + name);
            const int max = number(dir, "max_brightness");
            const int now = number(dir, "brightness");
            if (max <= 0 || now < 0)
                continue;
            list.append(QVariantMap{{QStringLiteral("id"), name},
                                    {QStringLiteral("name"), QStringLiteral("Built-in display")},
                                    {QStringLiteral("nameId"), QStringLiteral("brightness.builtin")},
                                    {QStringLiteral("brightness"), qBound(0.0, double(now) / max, 1.0)},
                                    {QStringLiteral("screen"), QString()},
                                    {QStringLiteral("internal"), true}});
        }
        if (list != displays())
            setDisplays(list);
    }

    QString m_root;
    bool m_test = false;
    QTimer m_timer;
};

#endif

} // namespace

class BrightnessPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_brightness = new Brightness;
        return host->enableRemoting<BrightnessV1_0SourceAPI>(m_brightness);
    }
    ~BrightnessPlugin() override { delete m_brightness; }

private:
    Brightness *m_brightness = nullptr;
};

#include "brightness.moc"
