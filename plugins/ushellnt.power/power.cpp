// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of power/1.0. Windows: GetSystemPowerStatus. Linux: the
// batteries and mains adapters in /sys/class/power_supply. Read every 10 s:
// both are a few cheap reads, and a battery changes slowly.

#include <ushellnt/provider.h>
#include <ushellnt/pace.h>

#include "rep_power_1_0_source.h"

#include <QDir>
#include <QFile>
#include <QRemoteObjectHostBase>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace {

struct Reading
{
    bool hasBattery = false;
    int percent = -1;
    bool charging = false;
    bool pluggedIn = false;
    int secondsLeft = -1;
    bool saver = false;
};

#ifdef Q_OS_WIN
Reading read()
{
    Reading r;
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s))
        return r;
    r.hasBattery = s.BatteryFlag != 255 && !(s.BatteryFlag & 128);
    r.pluggedIn = s.ACLineStatus == 1;
    if (r.hasBattery) {
        r.percent = s.BatteryLifePercent <= 100 ? s.BatteryLifePercent : -1;
        r.charging = s.BatteryFlag & 8;
        r.secondsLeft = !r.pluggedIn && s.BatteryLifeTime != DWORD(-1) ? int(s.BatteryLifeTime) : -1;
    }
    r.saver = s.SystemStatusFlag == 1;
    return r;
}
#else
QByteArray value(const QDir &dir, const char *name)
{
    QFile f(dir.filePath(QString::fromLatin1(name)));
    return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed() : QByteArray();
}

// /sys/class/power_supply/<name>/{type,scope,status,capacity,online,...}.
// The root may be changed for tests (USHELLNT_POWER_SUPPLY).
Reading read()
{
    Reading r;
    const QString root = qEnvironmentVariableIsSet("USHELLNT_POWER_SUPPLY")
                             ? qEnvironmentVariable("USHELLNT_POWER_SUPPLY")
                             : QStringLiteral("/sys/class/power_supply");
    double now = 0, full = 0, rate = 0; // µWh and µW, or µAh and µA
    int batteries = 0, percentSum = 0;
    bool discharging = false;
    for (const QString &name : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        const QDir d(root + QLatin1Char('/') + name);
        const QByteArray type = value(d, "type");
        if (type == "Mains" || type == "USB") {
            if (value(d, "online") == "1")
                r.pluggedIn = true;
            continue;
        }
        if (type != "Battery" || value(d, "scope") == "Device" || value(d, "present") == "0")
            continue;
        ++batteries;
        percentSum += value(d, "capacity").toInt();
        const QByteArray status = value(d, "status");
        if (status == "Charging")
            r.charging = true;
        else if (status == "Discharging")
            discharging = true;
        const bool energy = !value(d, "energy_now").isEmpty();
        now += value(d, energy ? "energy_now" : "charge_now").toDouble();
        full += value(d, energy ? "energy_full" : "charge_full").toDouble();
        rate += qAbs(value(d, energy ? "power_now" : "current_now").toDouble());
    }
    if (batteries == 0)
        return r;
    r.hasBattery = true;
    r.percent = full > 0 ? qBound(0, qRound(100 * now / full), 100) : percentSum / batteries;
    if (rate > 0 && discharging)
        r.secondsLeft = int(now / rate * 3600);
    else if (rate > 0 && r.charging && full > now)
        r.secondsLeft = int((full - now) / rate * 3600);
    if (discharging)
        r.pluggedIn = false; // a USB-C port can say online while it only feeds a device
    // With made-up batteries (tests) the profile is theirs too: never this
    // machine's own power mode.
    QFile profile(qEnvironmentVariableIsSet("USHELLNT_POWER_SUPPLY")
                      ? root + QStringLiteral("/platform_profile")
                      : QStringLiteral("/sys/firmware/acpi/platform_profile"));
    if (profile.open(QIODevice::ReadOnly))
        r.saver = profile.readAll().trimmed() == "low-power";
    return r;
}
#endif

class Power : public PowerV1_0SimpleSource
{
public:
    Power()
    {
        update();
        // The battery widget's figures: for the eye (docs/power.md).
        UShellNT::pace(m_timer, 10000, [this] { update(); });
        m_timer.start();
    }

private:
    void update()
    {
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

class PowerPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<PowerV1_0SourceAPI>(&m_power);
    }

private:
    Power m_power;
};

#include "power.moc"
