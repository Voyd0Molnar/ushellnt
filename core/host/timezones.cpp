// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "timezones.h"

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QStringList>
#include <QTime>
#include <QTimeZone>

namespace {

QMutex g_lock;
QHash<QString, QString> g_ids;      // TZID as written -> IANA id ("" unknown)
QHash<QString, QTimeZone> g_zones;  // IANA id -> zone
constexpr int MaxCached = 256;      // a calendar names a handful; a hostile one cannot fill memory

bool available(const QString &id)
{
    return !id.isEmpty() && QTimeZone::isTimeZoneIdAvailable(id.toUtf8());
}

QString resolve(const QString &written)
{
    QString id = written.trimmed();
    if (id.size() >= 2 && id.startsWith(QLatin1Char('"')) && id.endsWith(QLatin1Char('"')))
        id = id.mid(1, id.size() - 2).trimmed();
    if (id.isEmpty() || id.size() > 200)
        return {};
    if (available(id))
        return id;
    // UTC by the names calendars give it: Outlook.com's "tzone://Microsoft/Utc",
    // "GMT", "Z", "Coordinated Universal Time".
    {
        static const QStringList utc{QStringLiteral("utc"), QStringLiteral("gmt"), QStringLiteral("z"),
                                     QStringLiteral("etc/utc"), QStringLiteral("etc/gmt"),
                                     QStringLiteral("tzone://microsoft/utc"), QStringLiteral("coordinated universal time")};
        if (utc.contains(id.toLower()) && available(QStringLiteral("UTC")))
            return QStringLiteral("UTC");
    }
    // Windows' names, as Outlook and Exchange write them.
    const QByteArray windows = QTimeZone::windowsIdToDefaultIanaId(id.toUtf8());
    if (!windows.isEmpty() && available(QString::fromUtf8(windows)))
        return QString::fromUtf8(windows);
    // A vendor prefix: the IANA id is the end of the path ("America/New_York",
    // "America/Argentina/Buenos_Aires").
    if (id.contains(QLatin1Char('/'))) {
        const QStringList parts = id.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (int take = qMin(3, int(parts.size())); take >= 1; --take) {
            const QString tail = parts.mid(parts.size() - take).join(QLatin1Char('/'));
            if (available(tail))
                return tail;
        }
    }
    return {};
}

} // namespace

QString TimeZones::ianaId(const QString &tzid)
{
    QMutexLocker locker(&g_lock);
    const auto known = g_ids.constFind(tzid);
    if (known != g_ids.constEnd())
        return *known;
    const QString id = resolve(tzid);
    if (g_ids.size() >= MaxCached)
        g_ids.clear();
    g_ids.insert(tzid, id);
    return id;
}

QVariant TimeZones::offset(const QString &tzid, const QString &isoLocal)
{
    const QString id = ianaId(tzid);
    if (id.isEmpty())
        return {};
    // "yyyy-MM-ddThh:mm:ss" (seconds optional), read as a wall-clock time.
    const QString text = isoLocal.trimmed();
    if (text.size() < 16 || text.at(10) != QLatin1Char('T'))
        return {};
    const QDate date = QDate::fromString(text.left(10), Qt::ISODate);
    const QString clock = text.mid(11);
    QTime time = QTime::fromString(clock.left(8), QStringLiteral("hh:mm:ss"));
    if (!time.isValid())
        time = QTime::fromString(clock.left(5), QStringLiteral("hh:mm"));
    if (!date.isValid() || !time.isValid())
        return {};
    QTimeZone zone;
    {
        QMutexLocker locker(&g_lock);
        auto it = g_zones.find(id);
        if (it == g_zones.end()) {
            if (g_zones.size() >= MaxCached)
                g_zones.clear();
            it = g_zones.insert(id, QTimeZone(id.toUtf8()));
        }
        zone = *it;
    }
    if (!zone.isValid())
        return {};
    // A time skipped by a spring-forward switch is read with the offset
    // before it, so it lands after the switch (02:30 on the night the clocks
    // go to 03:00 is 03:30); a time that happens twice is the first one -
    // as RFC 5545 3.3.5 reads both. The answer is what to take off the wall
    // time to get UTC, which for such a time is not the offset it lands in.
    const QDateTime at(date, time, zone, QDateTime::TransitionResolution::RelativeToBefore);
    if (!at.isValid())
        return {};
    const QDateTime wall(date, time, QTimeZone::UTC);
    return int(at.secsTo(wall));
}
