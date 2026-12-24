// SPDX-License-Identifier: @LICENSE@

// @NAME@: a provider of power/1.0 (sdk/interfaces/power_1_0.rep) - the
// battery the widgets show, here from another source (a UPS, a battery the
// system does not report). Made by `ushellnt new provider`: replace read()
// with the real source, or the service with the one you provide.
//
// The core loads this library in its own process (ushellnt-provider) and
// calls start() once; the widgets get the object through
// Services.get("power", 1). A provider never blocks: read in a timer or a
// thread, and set the properties when something changed.

#include <ushellnt/provider.h>

#include "rep_power_1_0_source.h"

#include <QRemoteObjectHostBase>
#include <QTimer>

namespace {

struct Reading
{
    bool hasBattery = false;
    int percent = -1;      // 0..100, -1 unknown
    bool charging = false;
    bool pluggedIn = true;
    int secondsLeft = -1;  // -1 unknown
    bool saver = false;
};

// TODO: the real source. Cheap and quick: it runs every 10 s.
Reading read()
{
    Reading r;
    r.hasBattery = true;
    r.percent = 80;
    r.pluggedIn = true;
    return r;
}

class @TYPE@ : public PowerV1_0SimpleSource
{
public:
    @TYPE@()
    {
        update();
        m_timer.setInterval(10000);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { update(); });
        m_timer.start();
    }

private:
    void update()
    {
        // A setter that gets the value the property has sends nothing.
        const Reading r = read();
        setHasBattery(r.hasBattery);
        setBatteryPercent(r.percent);
        setCharging(r.charging);
        setPluggedIn(r.pluggedIn);
        setSecondsLeft(r.secondsLeft);
        setBatterySaver(r.saver);
    }

    QTimer m_timer;
};

} // namespace

class @TYPE@Plugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    // One enableRemoting() per service and minor version the manifest's
    // "provides" names. False: this provider cannot work here (the core
    // reports it unavailable to the widgets).
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<PowerV1_0SourceAPI>(&m_source);
    }

private:
    @TYPE@ m_source;
};

#include "provider.moc"
