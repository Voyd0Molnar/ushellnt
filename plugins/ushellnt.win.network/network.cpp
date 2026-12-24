// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// network/1 on Windows, from documented APIs only:
//   - the connection: Windows.Networking.Connectivity.NetworkInformation
//     (the internet connection profile, its connectivity level, signal
//     bars and cost), read again on NetworkStatusChanged;
//   - the radios: Windows.Devices.Radios.Radio (the Store's "radios"
//     capability), read again on each radio's StateChanged;
//   - Wi-Fi: the Native Wifi API (wlanapi.h) - the networks in reach,
//     joining one Windows has a profile for or an open one, leaving.
//     Its notifications (scan done, connected, disconnected) come on a
//     thread of Windows' own and are handed to the worker.
// Nothing polls: the connection and the radios follow Windows' events, and
// the Wi-Fi list is scanned only while a consumer watches it (an open
// popover), again every 20 s until it stops - five minutes at most after
// the last watcher came. Since Windows 11 24H2 the networks' names are
// Windows' location data: they are read only while the list is watched,
// so the location prompt, if any, comes when the user opens the list,
// never at sign-in. The bar's name is the connection profile's.
//
// Every WinRT and wlanapi call runs on a worker thread of its own in the
// multithreaded apartment (waiting on an async operation is not allowed on
// Qt's single-threaded one); the worker hands plain snapshots to the main
// thread, which publishes them. A hermetic test run (core/common/hermetic.h)
// reads the connection but never scans, joins, leaves or switches a radio.
// No password is ever asked for or handled here: a secured network without
// a profile answers "needsSettings" and the widget opens Windows' own list.

#include <ushellnt/provider.h>
#include <ushellnt/workerthread.h>

#include "hermetic.h"
#include "rep_network_1_0_source.h"

#include <QHash>
#include <QLoggingCategory>
#include <QRemoteObjectHostBase>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <vector>

#include <windows.h>
#include <wlanapi.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Networking.Connectivity.h>

Q_LOGGING_CATEGORY(lcNetwork, "ushellnt.network")

namespace {

using namespace winrt::Windows::Networking::Connectivity;
using winrt::Windows::Devices::Radios::Radio;
using winrt::Windows::Devices::Radios::RadioAccessStatus;
using winrt::Windows::Devices::Radios::RadioKind;
using winrt::Windows::Devices::Radios::RadioState;

constexpr int kRescanMs = 20000;

QString text(const winrt::hstring &s)
{
    return QString::fromWCharArray(s.c_str(), int(s.size()));
}

QString ssidText(const DOT11_SSID &ssid)
{
    const ULONG length = std::min<ULONG>(ssid.uSSIDLength, DOT11_SSID_MAX_LENGTH);
    return QString::fromUtf8(reinterpret_cast<const char *>(ssid.ucSSID), int(length));
}

int radioState(RadioState s)
{
    switch (s) {
    case RadioState::On: return 1;
    case RadioState::Off:
    case RadioState::Disabled: return 0;
    default: return -1;
    }
}

// A network in reach as the last list had it: what joining it takes.
struct Seen
{
    GUID iface{};
    DOT11_SSID ssid{};
    DOT11_BSS_TYPE bssType = dot11_BSS_type_infrastructure;
    std::wstring profile; // "" without one
    bool secured = false;
};

// Lives on its own thread, in the multithreaded apartment.
class Worker : public QObject
{
    Q_OBJECT

public:
    ~Worker() override { finish(); }

    // On the worker's own thread as it ends (QThread::finished, a direct
    // connection), else from the destructor: the timer stops on its thread,
    // and unregistering waits for a notification being delivered - none
    // comes after it (the Native Wifi API's documented behaviour).
    void finish()
    {
        if (m_rescan)
            m_rescan->stop();
        if (m_wlan) {
            WlanRegisterNotification(m_wlan, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr, nullptr);
            WlanCloseHandle(m_wlan, nullptr);
            m_wlan = nullptr;
        }
        m_radioRevokers.clear();
        m_statusChanged.revoke();
    }

    void start(bool hermetic)
    {
        m_hermetic = hermetic;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already initialised on this thread: fine.
        }
        m_rescan = new QTimer(this);
        m_rescan->setInterval(kRescanMs);
        connect(m_rescan, &QTimer::timeout, this, &Worker::scan);

        try {
            m_statusChanged = NetworkInformation::NetworkStatusChanged(winrt::auto_revoke, [this](auto &&) { later(); });
        } catch (const winrt::hresult_error &e) {
            qCWarning(lcNetwork).noquote() << "no network status events:" << text(e.message());
        }
        openRadios();
        DWORD version = 0;
        if (WlanOpenHandle(2, nullptr, &version, &m_wlan) != ERROR_SUCCESS) {
            m_wlan = nullptr; // no WLAN service (a desktop without Wi-Fi): no list, no Wi-Fi radio from here
        } else if (WlanRegisterNotification(m_wlan, WLAN_NOTIFICATION_SOURCE_ACM, TRUE, &Worker::notified, this, nullptr, nullptr)
                   != ERROR_SUCCESS) {
            qCWarning(lcNetwork) << "no Wi-Fi notifications";
        }
        refresh();
    }

    // The consumers' watching, as the source counts it.
    void setWatching(bool on)
    {
        if (on == m_watching)
            return;
        m_watching = on;
        if (on) {
            readList();
            scan();
            m_rescan->start();
        } else {
            m_rescan->stop();
            m_scanning = false;
            m_seen.clear();
            m_list.clear();
        }
        refresh();
    }

    void connectTo(const QString &ssid)
    {
        if (!m_wlan || !m_seen.contains(ssid)) {
            emit connectFinished(ssid, QStringLiteral("failed"));
            return;
        }
        const Seen seen = m_seen.value(ssid);
        WLAN_CONNECTION_PARAMETERS params{};
        DOT11_SSID dot11 = seen.ssid;
        params.dot11BssType = seen.bssType;
        if (!seen.profile.empty()) {
            // Windows' own profile: its key stays with Windows.
            params.wlanConnectionMode = wlan_connection_mode_profile;
            params.strProfile = seen.profile.c_str();
        } else if (!seen.secured) {
            // An open network (the widget warned): Windows makes a temporary profile.
            params.wlanConnectionMode = wlan_connection_mode_discovery_unsecure;
            params.pDot11Ssid = &dot11;
        } else {
            emit connectFinished(ssid, QStringLiteral("needsSettings"));
            return;
        }
        const DWORD r = WlanConnect(m_wlan, &seen.iface, &params, nullptr);
        if (r != ERROR_SUCCESS) {
            qCInfo(lcNetwork) << "WlanConnect failed:" << r;
            emit connectFinished(ssid, QStringLiteral("failed"));
            return;
        }
        m_joining = ssid; // connection_complete or connection_attempt_fail says how it went
    }

    void disconnectNow()
    {
        if (!m_wlan)
            return;
        PWLAN_INTERFACE_INFO_LIST ifaces = nullptr;
        if (WlanEnumInterfaces(m_wlan, nullptr, &ifaces) != ERROR_SUCCESS || !ifaces)
            return;
        for (DWORD i = 0; i < ifaces->dwNumberOfItems; ++i)
            if (ifaces->InterfaceInfo[i].isState == wlan_interface_state_connected)
                WlanDisconnect(m_wlan, &ifaces->InterfaceInfo[i].InterfaceGuid, nullptr);
        WlanFreeMemory(ifaces);
    }

    void setRadio(const QString &which, bool on)
    {
        const RadioKind kind = which == QLatin1String("bluetooth") ? RadioKind::Bluetooth : RadioKind::WiFi;
        for (const Radio &radio : m_radios) {
            try {
                if (radio.Kind() != kind)
                    continue;
                const RadioAccessStatus status = radio.SetStateAsync(on ? RadioState::On : RadioState::Off).get();
                if (status != RadioAccessStatus::Allowed)
                    qCInfo(lcNetwork) << "radio switch refused:" << int(status);
            } catch (const winrt::hresult_error &e) {
                qCInfo(lcNetwork).noquote() << "radio switch failed:" << text(e.message());
            }
        }
        // StateChanged reads them again.
    }

    // Reads everything again (queued from events; coalesced).
    void refresh()
    {
        m_pending = false;
        QVariantMap snap;
        readConnection(snap);
        readRadios(snap);
        snap.insert(QStringLiteral("hasWifi"), hasWifiAdapter());
        snap.insert(QStringLiteral("networks"), m_list);
        snap.insert(QStringLiteral("scanning"), m_scanning);
        snap.insert(QStringLiteral("namesHidden"), m_namesHidden);
        emit snapshot(snap);
    }

signals:
    void snapshot(const QVariantMap &snap);
    void connectFinished(const QString &ssid, const QString &result);

private:
    void openRadios()
    {
        try {
            if (Radio::RequestAccessAsync().get() != RadioAccessStatus::Allowed) {
                qCInfo(lcNetwork) << "radios not allowed";
                return;
            }
            for (const Radio &radio : Radio::GetRadiosAsync().get()) {
                const RadioKind kind = radio.Kind();
                if (kind != RadioKind::WiFi && kind != RadioKind::Bluetooth)
                    continue;
                m_radios.push_back(radio);
                m_radioRevokers.push_back(radio.StateChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(); }));
            }
        } catch (const winrt::hresult_error &e) {
            qCInfo(lcNetwork).noquote() << "no radios:" << text(e.message());
        }
    }

    void readRadios(QVariantMap &snap)
    {
        int wifi = -1, bluetooth = -1;
        for (const Radio &radio : m_radios) {
            try {
                const int state = radioState(radio.State());
                int &slot = radio.Kind() == RadioKind::Bluetooth ? bluetooth : wifi;
                slot = std::max(slot, state); // two adapters: on if either is
            } catch (const winrt::hresult_error &) {
            }
        }
        snap.insert(QStringLiteral("wifiRadio"), wifi);
        snap.insert(QStringLiteral("bluetoothRadio"), bluetooth);
    }

    void readConnection(QVariantMap &snap)
    {
        int kind = 0, connectivity = 0, signal = -1;
        bool metered = false;
        QString name;
        try {
            const ConnectionProfile profile = NetworkInformation::GetInternetConnectionProfile();
            if (profile) {
                switch (profile.GetNetworkConnectivityLevel()) {
                case NetworkConnectivityLevel::LocalAccess: connectivity = 1; break;
                case NetworkConnectivityLevel::ConstrainedInternetAccess: connectivity = 2; break;
                case NetworkConnectivityLevel::InternetAccess: connectivity = 3; break;
                default: connectivity = 0; break;
                }
                if (profile.IsWlanConnectionProfile())
                    kind = 2;
                else if (profile.IsWwanConnectionProfile())
                    kind = 3;
                else if (const NetworkAdapter adapter = profile.NetworkAdapter())
                    kind = adapter.IanaInterfaceType() == 6 ? 1 : 4; // 6: ethernetCsmacd
                else
                    kind = 4;
                // The profile's name, not the SSID: no location data at sign-in.
                name = text(profile.ProfileName());
                if (kind == 2 || kind == 3) {
                    if (const auto bars = profile.GetSignalBars())
                        signal = std::clamp(int(bars.Value()), 0, 5);
                }
                if (const ConnectionCost cost = profile.GetConnectionCost()) {
                    const NetworkCostType type = cost.NetworkCostType();
                    metered = type == NetworkCostType::Fixed || type == NetworkCostType::Variable || cost.Roaming()
                              || cost.OverDataLimit();
                }
            }
        } catch (const winrt::hresult_error &e) {
            qCInfo(lcNetwork).noquote() << "connection not read:" << text(e.message());
        }
        snap.insert(QStringLiteral("kind"), kind);
        snap.insert(QStringLiteral("connectivity"), connectivity);
        snap.insert(QStringLiteral("name"), name);
        snap.insert(QStringLiteral("signalBars"), signal);
        snap.insert(QStringLiteral("metered"), metered);
    }

    bool hasWifiAdapter()
    {
        if (!m_wlan)
            return false;
        PWLAN_INTERFACE_INFO_LIST ifaces = nullptr;
        if (WlanEnumInterfaces(m_wlan, nullptr, &ifaces) != ERROR_SUCCESS || !ifaces)
            return false;
        const bool any = ifaces->dwNumberOfItems > 0;
        WlanFreeMemory(ifaces);
        return any;
    }

    // Asks every Wi-Fi adapter to look again; scan_complete reads the list.
    void scan()
    {
        if (!m_wlan || !m_watching || m_hermetic)
            return;
        PWLAN_INTERFACE_INFO_LIST ifaces = nullptr;
        if (WlanEnumInterfaces(m_wlan, nullptr, &ifaces) != ERROR_SUCCESS || !ifaces)
            return;
        bool asked = false;
        for (DWORD i = 0; i < ifaces->dwNumberOfItems; ++i)
            asked = WlanScan(m_wlan, &ifaces->InterfaceInfo[i].InterfaceGuid, nullptr, nullptr, nullptr) == ERROR_SUCCESS || asked;
        WlanFreeMemory(ifaces);
        if (asked != m_scanning) {
            m_scanning = asked;
            later();
        }
    }

    // The networks Windows saw last (no radio work: its own cached list).
    void readList()
    {
        if (!m_wlan || !m_watching || m_hermetic)
            return;
        PWLAN_INTERFACE_INFO_LIST ifaces = nullptr;
        if (WlanEnumInterfaces(m_wlan, nullptr, &ifaces) != ERROR_SUCCESS || !ifaces)
            return;
        struct Row
        {
            QString ssid;
            int signal = 0;
            bool secured = false, known = false, connected = false;
        };
        QHash<QString, Row> rows;
        QHash<QString, Seen> seen;
        bool hidden = false;
        for (DWORD i = 0; i < ifaces->dwNumberOfItems; ++i) {
            const GUID iface = ifaces->InterfaceInfo[i].InterfaceGuid;
            PWLAN_AVAILABLE_NETWORK_LIST list = nullptr;
            const DWORD r = WlanGetAvailableNetworkList(m_wlan, &iface, 0, nullptr, &list);
            if (r == ERROR_ACCESS_DENIED) {
                hidden = true; // Windows' location switch is off for the shell
                continue;
            }
            if (r != ERROR_SUCCESS || !list)
                continue;
            for (DWORD n = 0; n < list->dwNumberOfItems; ++n) {
                const WLAN_AVAILABLE_NETWORK &net = list->Network[n];
                if (net.dot11BssType != dot11_BSS_type_infrastructure || net.dot11Ssid.uSSIDLength == 0)
                    continue;
                const QString ssid = ssidText(net.dot11Ssid);
                Row &row = rows[ssid];
                row.ssid = ssid;
                row.signal = std::max(row.signal, int(net.wlanSignalQuality));
                row.secured = row.secured || net.bSecurityEnabled != FALSE;
                const bool known = (net.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0 && net.strProfileName[0] != L'\0';
                row.known = row.known || known;
                row.connected = row.connected || (net.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
                Seen &s = seen[ssid];
                if (s.profile.empty()) { // an entry with a profile wins
                    s.iface = iface;
                    s.ssid = net.dot11Ssid;
                    s.bssType = net.dot11BssType;
                    s.secured = net.bSecurityEnabled != FALSE;
                    if (known)
                        s.profile = net.strProfileName;
                }
            }
            WlanFreeMemory(list);
        }
        WlanFreeMemory(ifaces);

        std::vector<Row> sorted;
        sorted.reserve(rows.size());
        for (const Row &row : std::as_const(rows))
            sorted.push_back(row);
        std::sort(sorted.begin(), sorted.end(), [](const Row &a, const Row &b) {
            if (a.connected != b.connected)
                return a.connected;
            if (a.signal != b.signal)
                return a.signal > b.signal;
            return a.ssid < b.ssid;
        });
        QVariantList out;
        for (const Row &row : sorted) {
            if (out.size() >= 40)
                break;
            out.append(QVariantMap{{QStringLiteral("ssid"), row.ssid},
                                   {QStringLiteral("strength"), row.signal},
                                   {QStringLiteral("secured"), row.secured},
                                   {QStringLiteral("known"), row.known},
                                   {QStringLiteral("connected"), row.connected}});
        }
        m_list = out;
        m_seen = seen;
        m_namesHidden = hidden && out.isEmpty();
    }

    // From the Native Wifi API's own thread: copies what it needs and
    // queues it on the worker.
    static void WINAPI notified(PWLAN_NOTIFICATION_DATA data, PVOID context)
    {
        if (!data || !context || data->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM)
            return;
        auto *worker = static_cast<Worker *>(context);
        const DWORD code = data->NotificationCode;
        QString ssid;
        bool ok = false;
        if ((code == wlan_notification_acm_connection_complete || code == wlan_notification_acm_connection_attempt_fail)
            && data->pData && data->dwDataSize >= sizeof(WLAN_CONNECTION_NOTIFICATION_DATA)) {
            const auto *c = static_cast<const WLAN_CONNECTION_NOTIFICATION_DATA *>(data->pData);
            ssid = ssidText(c->dot11Ssid);
            ok = code == wlan_notification_acm_connection_complete && c->wlanReasonCode == WLAN_REASON_CODE_SUCCESS;
        }
        QMetaObject::invokeMethod(worker, [worker, code, ssid, ok] { worker->onNotified(code, ssid, ok); }, Qt::QueuedConnection);
    }

    void onNotified(DWORD code, const QString &ssid, bool ok)
    {
        switch (code) {
        case wlan_notification_acm_scan_complete:
        case wlan_notification_acm_scan_fail:
            m_scanning = false;
            readList();
            break;
        case wlan_notification_acm_network_available:
        case wlan_notification_acm_network_not_available:
        case wlan_notification_acm_disconnected:
            readList();
            break;
        case wlan_notification_acm_connection_complete:
        case wlan_notification_acm_connection_attempt_fail:
            if (!m_joining.isEmpty() && (ssid.isEmpty() || ssid == m_joining)) {
                emit connectFinished(m_joining, ok ? QStringLiteral("connected") : QStringLiteral("failed"));
                m_joining.clear();
            }
            readList();
            break;
        case wlan_notification_acm_interface_arrival:
        case wlan_notification_acm_interface_removal:
            readList();
            break;
        default:
            return;
        }
        later();
    }

    // From WinRT's own threads: one refresh on the worker, however many events.
    void later()
    {
        if (!m_pending.exchange(true))
            QMetaObject::invokeMethod(this, &Worker::refresh, Qt::QueuedConnection);
    }

    HANDLE m_wlan = nullptr;
    bool m_hermetic = false;
    bool m_watching = false;
    bool m_scanning = false;
    bool m_namesHidden = false;
    QTimer *m_rescan = nullptr;
    QVariantList m_list;
    QHash<QString, Seen> m_seen;
    QString m_joining;
    NetworkInformation::NetworkStatusChanged_revoker m_statusChanged;
    std::vector<Radio> m_radios;
    std::vector<Radio::StateChanged_revoker> m_radioRevokers;
    std::atomic_bool m_pending = false;
};

class Network : public NetworkV1_0SimpleSource
{
    Q_OBJECT

public:
    Network()
    {
        m_expiry.setSingleShot(true);
        m_expiry.setInterval(5 * 60 * 1000);
        connect(&m_expiry, &QTimer::timeout, this, [this] {
            m_watchers = 0;
            tellWatching();
        });
        m_worker->moveToThread(m_thread);
        connect(m_worker, &Worker::snapshot, this, &Network::publish, Qt::QueuedConnection);
        connect(m_worker, &Worker::connectFinished, this, &Network::connectFinished, Qt::QueuedConnection);
        connect(m_thread, &QThread::finished, m_worker, &Worker::finish, Qt::DirectConnection);
        m_thread->start();
        Worker *worker = m_worker; // not `this`: the call runs on the worker's thread
        const bool hermetic = Hermetic::on();
        QMetaObject::invokeMethod(m_worker, [worker, hermetic] { worker->start(hermetic); }, Qt::QueuedConnection);
    }
    ~Network() override
    {
        // A driver that does not answer can hold the worker: then the thread
        // and its worker are left to the process exit (a running QThread
        // destroyed aborts the process).
        if (UShellNT::stopWorker(m_thread, 3000)) {
            delete m_worker;
            delete m_thread;
        }
    }

    void watchNetworks(bool on) override
    {
        m_watchers = std::max(0, m_watchers + (on ? 1 : -1));
        if (on)
            m_expiry.start();
        else if (m_watchers == 0)
            m_expiry.stop();
        tellWatching();
    }
    void connectWifi(QString ssid) override
    {
        if (Hermetic::on()) { // a test run joins nothing
            qCInfo(lcNetwork) << "hermetic: not joining a network";
            return;
        }
        Worker *worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker, ssid] { worker->connectTo(ssid); }, Qt::QueuedConnection);
    }
    void disconnectWifi() override
    {
        if (Hermetic::on())
            return;
        Worker *worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker] { worker->disconnectNow(); }, Qt::QueuedConnection);
    }
    void setRadio(QString radio, bool on) override
    {
        if (Hermetic::on()) // a test run switches no radio
            return;
        if (radio != QLatin1String("wifi") && radio != QLatin1String("bluetooth"))
            return;
        Worker *worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker, radio, on] { worker->setRadio(radio, on); }, Qt::QueuedConnection);
    }

private:
    void tellWatching()
    {
        const bool watching = m_watchers > 0;
        Worker *worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker, watching] { worker->setWatching(watching); }, Qt::QueuedConnection);
    }
    void publish(const QVariantMap &snap)
    {
        setKind(snap.value(QStringLiteral("kind"), 0).toInt());
        setConnectivity(snap.value(QStringLiteral("connectivity"), 0).toInt());
        setName(snap.value(QStringLiteral("name")).toString());
        setSignalBars(snap.value(QStringLiteral("signalBars"), -1).toInt());
        setMetered(snap.value(QStringLiteral("metered")).toBool());
        setHasWifi(snap.value(QStringLiteral("hasWifi")).toBool());
        setWifiRadio(snap.value(QStringLiteral("wifiRadio"), -1).toInt());
        setBluetoothRadio(snap.value(QStringLiteral("bluetoothRadio"), -1).toInt());
        const QVariantList networks = snap.value(QStringLiteral("networks")).toList();
        if (networks != wifiNetworks())
            setWifiNetworks(networks);
        setScanning(snap.value(QStringLiteral("scanning")).toBool());
        setNamesHidden(snap.value(QStringLiteral("namesHidden")).toBool());
    }

    QThread *m_thread = new QThread;
    Worker *m_worker = new Worker;
    QTimer m_expiry;
    int m_watchers = 0;
};

} // namespace

class NetworkPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_network = new Network;
        return host->enableRemoting<NetworkV1_0SourceAPI>(m_network);
    }
    ~NetworkPlugin() override { delete m_network; }

private:
    Network *m_network = nullptr;
};

#include "network.moc"
