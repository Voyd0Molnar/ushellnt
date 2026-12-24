// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of timeuse/1.0: where my day went - seconds per app, from the
// app in front while someone is at the computer.
//
// Off until the user turns it on (<state>/timeuse/enabled). Every 5 s, the
// foreground window's app (its appId as windows/1 gives it) gets 5 s more -
// not while no key or mouse moved for 2 minutes (GetLastInputInfo), not the
// shell's own windows, not the lock screen. Kept as one JSON file per day in
// <state>/timeuse/ ({ appId: { name, seconds } }), written every minute and
// on the way out; days older than 30 are deleted. Never sent anywhere.
//
// Linux: no desktop-independent way to know the window in front (Wayland),
// so "supported" is false and nothing is kept.
//
// USHELLNT_TIMEUSE_FAKE names a file with the app in front for tests: one
// line "<appId>\t<name>[\t<idle seconds>]", empty for none; then the step is
// USHELLNT_TIMEUSE_TICK_MS (counted as 5 s each) and every step is written.

#include <ushellnt/lrucache.h>
#include <ushellnt/provider.h>

#include "rep_timeuse_1_0_source.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRemoteObjectHostBase>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include "winshell.h"
#endif

namespace {

constexpr int kStepSeconds = 5;
constexpr int kIdleSeconds = 120;
constexpr int kKeepDays = 30;

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_TIMEUSE_FAKE");
}

// The shell's state folder (as ShellState::dir()), then timeuse/.
QString dataDir()
{
    QString path = qEnvironmentVariable("USHELLNT_STATE_DIR");
    if (path.isEmpty())
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).absoluteFilePath(QStringLiteral("uShellNT"));
    path = QDir(path).absoluteFilePath(QStringLiteral("timeuse"));
    QDir().mkpath(path);
    return path;
}

struct Front
{
    QString appId, name;
    bool idle = false;
};

#ifdef Q_OS_WIN
// The appId of a window, as windows/1 gives it: its AUMID (the window's
// own, else its package's), else the exe's path in lowercase.
QString appIdOf(HWND h)
{
    QString id = WinShell::windowAumid(h);
    if (id.isEmpty())
        id = WinShell::processAumid(h);
    if (id.isEmpty())
        id = WinShell::exePath(h).toLower();
    return id;
}

Front readSystem(UShellNT::LruCache<QString, QString> &names)
{
    Front f;
    LASTINPUTINFO info{sizeof info, 0};
    if (GetLastInputInfo(&info) && GetTickCount64() - info.dwTime > quint64(kIdleSeconds) * 1000) {
        f.idle = true;
        return f;
    }
    HWND h = GetForegroundWindow();
    if (!h)
        return f;
    f.appId = appIdOf(h);
    // Not the shell itself (its bars, panels), not the lock screen.
    if (f.appId.endsWith(QLatin1String("\\ushellnt.exe")) || f.appId.endsWith(QLatin1String("\\lockapp.exe"))) {
        f.appId.clear();
        return f;
    }
    if (!names.contains(f.appId))
        names.insert(f.appId, WinShell::displayName(f.appId));
    f.name = names.value(f.appId);
    return f;
}
#endif

Front readFake()
{
    Front f;
    QFile file(fakeFile());
    if (!file.open(QIODevice::ReadOnly))
        return f;
    const QStringList parts = QString::fromUtf8(file.readAll()).trimmed().split(QLatin1Char('\t'));
    f.appId = parts.value(0);
    f.name = parts.value(1, f.appId);
    f.idle = parts.value(2).toInt() > kIdleSeconds;
    if (f.idle)
        f.appId.clear();
    return f;
}

class TimeUse : public TimeUseV1_0SimpleSource
{
public:
    TimeUse()
    {
#ifdef Q_OS_WIN
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        setSupported(true);
#else
        setSupported(!fakeFile().isEmpty());
#endif
        setEnabled(QFile::exists(QDir(dataDir()).absoluteFilePath(QStringLiteral("enabled"))));
        const int tick = qEnvironmentVariableIntValue("USHELLNT_TIMEUSE_TICK_MS");
        m_step.setInterval(!fakeFile().isEmpty() && tick > 0 ? tick : kStepSeconds * 1000);
        QObject::connect(&m_step, &QTimer::timeout, this, [this] { step(); });
        m_flush.setInterval(60000);
        QObject::connect(&m_flush, &QTimer::timeout, this, [this] { write(); });
        load(QDate::currentDate());
        prune();
        publish();
        syncTimers();
    }
    ~TimeUse() override { write(); }

    void enable(bool on) override
    {
        const QString flag = QDir(dataDir()).absoluteFilePath(QStringLiteral("enabled"));
        if (on) {
            QFile f(flag);
            if (f.open(QIODevice::WriteOnly))
                f.write("on\n");
        } else {
            write();
            QFile::remove(flag);
        }
        setEnabled(on);
        syncTimers();
    }

    void forget() override
    {
        for (const QFileInfo &fi : QDir(dataDir()).entryInfoList({QStringLiteral("*.json")}, QDir::Files))
            QFile::remove(fi.absoluteFilePath());
        m_today = QJsonObject();
        m_dirty = false;
        publish();
    }

private:
    // The look every 5 s and the minute's write run only while it records:
    // off (the default) or unsupported, nothing wakes this provider
    // (docs/power.md). Turned on, the first look is at once.
    void syncTimers()
    {
        const bool on = enabled() && supported();
        if (on && !m_step.isActive()) {
            m_step.start();
            m_flush.start();
            step();
        } else if (!on) {
            m_step.stop();
            m_flush.stop();
        }
    }

    QString fileOf(const QDate &d) const
    {
        return QDir(dataDir()).absoluteFilePath(d.toString(Qt::ISODate) + QStringLiteral(".json"));
    }
    static QJsonObject read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    void load(const QDate &d)
    {
        m_date = d;
        m_today = read(fileOf(d));
    }
    void write()
    {
        if (!m_dirty)
            return;
        QSaveFile f(fileOf(m_date));
        if (f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(m_today).toJson(QJsonDocument::Compact)) > 0 && f.commit())
            m_dirty = false;
    }
    void prune()
    {
        const QDate oldest = QDate::currentDate().addDays(-kKeepDays);
        for (const QFileInfo &fi : QDir(dataDir()).entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
            const QDate d = QDate::fromString(fi.completeBaseName(), Qt::ISODate);
            if (d.isValid() && d < oldest)
                QFile::remove(fi.absoluteFilePath());
        }
    }

    void step()
    {
        const QDate now = QDate::currentDate();
        if (now != m_date) { // a new day
            write();
            load(now);
            prune();
            publish();
        }
        if (!enabled() || !supported())
            return;
#ifdef Q_OS_WIN
        // Locked (or a UAC prompt): locked time is nobody's app time, and
        // nothing is read until the user is back.
        if (fakeFile().isEmpty() && !WinShell::inputDesktopIsUsers())
            return;
        const Front f = fakeFile().isEmpty() ? readSystem(m_names) : readFake();
#else
        const Front f = readFake();
#endif
        if (f.appId.isEmpty())
            return;
        QJsonObject app = m_today.value(f.appId).toObject();
        app.insert(QStringLiteral("name"), f.name.isEmpty() ? f.appId : f.name);
        app.insert(QStringLiteral("seconds"), app.value(QStringLiteral("seconds")).toInt() + kStepSeconds);
        m_today.insert(f.appId, app);
        m_dirty = true;
        if (!fakeFile().isEmpty())
            write();
        publish();
    }

    void publish()
    {
        QVariantList rows;
        for (auto it = m_today.begin(); it != m_today.end(); ++it) {
            const QJsonObject app = it.value().toObject();
            QString icon;
#ifdef Q_OS_WIN
            if (fakeFile().isEmpty())
                icon = iconOf(it.key());
#endif
            rows.append(QVariantMap{{QStringLiteral("appId"), it.key()},
                                    {QStringLiteral("appName"), app.value(QStringLiteral("name")).toString(it.key())},
                                    {QStringLiteral("iconUrl"), icon},
                                    {QStringLiteral("seconds"), app.value(QStringLiteral("seconds")).toInt()}});
        }
        std::sort(rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
            const int sa = a.toMap().value(QStringLiteral("seconds")).toInt(), sb = b.toMap().value(QStringLiteral("seconds")).toInt();
            return sa != sb ? sa > sb : a.toMap().value(QStringLiteral("appName")).toString() < b.toMap().value(QStringLiteral("appName")).toString();
        });
        if (rows != today())
            setToday(rows);
        if (day() != m_date.toString(Qt::ISODate))
            setDay(m_date.toString(Qt::ISODate));

        QVariantList week;
        for (int i = 6; i >= 0; --i) {
            const QDate d = m_date.addDays(-i);
            const QJsonObject apps = i == 0 ? m_today : read(fileOf(d));
            int seconds = 0;
            for (auto it = apps.begin(); it != apps.end(); ++it)
                seconds += it.value().toObject().value(QStringLiteral("seconds")).toInt();
            week.append(QVariantMap{{QStringLiteral("day"), d.toString(Qt::ISODate)}, {QStringLiteral("seconds"), seconds}});
        }
        if (week != this->week())
            setWeek(week);
    }

#ifdef Q_OS_WIN
    QString iconOf(const QString &appId)
    {
        if (!m_icons.contains(appId))
            m_icons.insert(appId, WinShell::iconFor(appId).toString());
        return m_icons.value(appId);
    }
    UShellNT::LruCache<QString, QString> m_icons{256}; // by app, capped
#endif

    QTimer m_step, m_flush;
    QDate m_date;
    QJsonObject m_today;
    UShellNT::LruCache<QString, QString> m_names{256}; // by app, capped
    bool m_dirty = false;
};

} // namespace

class TimeUsePlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<TimeUseV1_0SourceAPI>(&m_timeUse);
    }

private:
    TimeUse m_timeUse;
};

#include "timeuse.moc"
