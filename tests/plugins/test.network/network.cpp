// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// network/1 for tests, without any hardware: connected to the Wi-Fi network
// "Home" (four bars of five, metered), the Wi-Fi radio on and Bluetooth off.
// The list is there only while watched. Every request is written to
// USHELLNT_MOCK_LOG ("watchNetworks on", "connectWifi Cafe", "setRadio
// bluetooth on") and done as a provider would: a radio switched shows in
// its property, a network joined becomes the connected one.

#include <ushellnt/provider.h>

#include "rep_network_1_0_source.h"

#include <QFile>
#include <QRemoteObjectHostBase>
#include <QTimer>

namespace {

void writeLog(const QString &line)
{
    const QString log = qEnvironmentVariable("USHELLNT_MOCK_LOG");
    if (log.isEmpty())
        return;
    QFile f(log);
    if (f.open(QIODevice::Append))
        f.write((line + QLatin1Char('\n')).toUtf8());
}

class MockNetwork : public NetworkV1_0SimpleSource
{
    Q_OBJECT

public:
    MockNetwork()
    {
        setKind(2);
        setConnectivity(3);
        setName(QStringLiteral("Home"));
        setSignalBars(4);
        setMetered(true);
        setHasWifi(true);
        setWifiRadio(1);
        setBluetoothRadio(0);
    }

    void watchNetworks(bool on) override
    {
        writeLog(QStringLiteral("watchNetworks %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
        if (!on) {
            setWifiNetworks({});
            setScanning(false);
            return;
        }
        setScanning(true);
        publishList();
        setScanning(false);
    }
    void connectWifi(QString ssid) override
    {
        writeLog(QStringLiteral("connectWifi %1").arg(ssid));
        m_connected = ssid;
        setName(ssid);
        publishList();
        QTimer::singleShot(0, this, [this, ssid] { emit connectFinished(ssid, QStringLiteral("connected")); });
    }
    void disconnectWifi() override
    {
        writeLog(QStringLiteral("disconnectWifi"));
        m_connected.clear();
        setKind(0);
        setConnectivity(0);
        setName(QString());
        setSignalBars(-1);
        publishList();
    }
    void setRadio(QString radio, bool on) override
    {
        writeLog(QStringLiteral("setRadio %1 %2").arg(radio, on ? QStringLiteral("on") : QStringLiteral("off")));
        if (radio == QLatin1String("wifi"))
            setWifiRadio(on ? 1 : 0);
        else if (radio == QLatin1String("bluetooth"))
            setBluetoothRadio(on ? 1 : 0);
    }

private:
    void publishList()
    {
        auto net = [this](const char *ssid, int strength, bool secured, bool known) {
            const QString name = QString::fromLatin1(ssid);
            return QVariantMap{{QStringLiteral("ssid"), name},
                               {QStringLiteral("strength"), strength},
                               {QStringLiteral("secured"), secured},
                               {QStringLiteral("known"), known || name == m_connected},
                               {QStringLiteral("connected"), name == m_connected}};
        };
        setWifiNetworks({net("Home", 90, true, true), net("Cafe", 70, false, false), net("Office", 50, true, true),
                         net("Neighbour", 30, true, false)});
    }

    QString m_connected = QStringLiteral("Home");
};

} // namespace

class MockNetworkPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<NetworkV1_0SourceAPI>(&m_network);
    }

private:
    MockNetwork m_network;
};

#include "network.moc"
