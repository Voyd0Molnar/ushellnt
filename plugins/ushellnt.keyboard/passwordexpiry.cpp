// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "passwordexpiry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTimeZone>

#include <limits>

namespace PasswordExpiry {

namespace {

// 1601-01-01 to 1970-01-01, in milliseconds.
constexpr qint64 kEpochOffsetMs = 11644473600000LL;

// A maximum age that means "never": 0 or the smallest 64-bit value (the
// directory's "-0" for an age with no limit).
bool ageNeverEnds(qint64 maxAge)
{
    return maxAge == 0 || maxAge == std::numeric_limits<qint64>::min();
}

Expiry expiresAfter(qint64 pwdLastSet, qint64 maxAge, const QString &source)
{
    Expiry e;
    e.source = source;
    if (ageNeverEnds(maxAge)) {
        e.state = Expiry::Never;
        return e;
    }
    // The age is stored negative (an interval back in time); either sign is taken.
    const qint64 age = maxAge < 0 ? -maxAge : maxAge;
    e.state = Expiry::Expires;
    e.expires = fromFileTime(pwdLastSet).addMSecs(age / 10000);
    return e;
}

qint64 number(const QJsonValue &v, qint64 fallback)
{
    if (v.isString()) {
        bool ok = false;
        const qint64 n = v.toString().toLongLong(&ok);
        return ok ? n : fallback;
    }
    return v.isDouble() ? qint64(v.toDouble()) : fallback;
}

QString stateName(Expiry::State s)
{
    switch (s) {
    case Expiry::Expires: return QStringLiteral("expires");
    case Expiry::Never: return QStringLiteral("never");
    case Expiry::SmartCard: return QStringLiteral("smartCard");
    case Expiry::Unknown: break;
    }
    return QStringLiteral("unknown");
}

Expiry::State stateFrom(const QString &name)
{
    if (name == QLatin1String("expires"))
        return Expiry::Expires;
    if (name == QLatin1String("never"))
        return Expiry::Never;
    if (name == QLatin1String("smartCard"))
        return Expiry::SmartCard;
    return Expiry::Unknown;
}

} // namespace

QDateTime fromFileTime(qint64 fileTime)
{
    return QDateTime::fromMSecsSinceEpoch(fileTime / 10000 - kEpochOffsetMs, QTimeZone::utc());
}

qint64 toFileTime(const QDateTime &utc)
{
    return (utc.toMSecsSinceEpoch() + kEpochOffsetMs) * 10000;
}

Expiry fromAnswer(const DirectoryAnswer &a)
{
    Expiry e;
    e.domain = a.domain;
    if (!a.onDomain || !a.reached)
        return e;
    if (a.userAccountControl & kSmartCardRequired) {
        e.state = Expiry::SmartCard;
        e.source = QStringLiteral("account");
        return e;
    }
    if (a.userAccountControl & kDontExpire) {
        e.state = Expiry::Never;
        e.source = QStringLiteral("account");
        return e;
    }
    if (a.hasComputed && a.computed >= 0) {
        e.source = QStringLiteral("computed");
        if (a.computed == kNever) {
            e.state = Expiry::Never;
        } else {
            e.state = Expiry::Expires;
            // 0: the directory says it must be changed now.
            e.expires = a.computed == 0 ? QDateTime::fromMSecsSinceEpoch(0, QTimeZone::utc()) : fromFileTime(a.computed);
        }
        return e;
    }
    if (a.pwdLastSet == 0) {
        e.state = Expiry::Expires;
        e.source = QStringLiteral("changeNow");
        e.expires = QDateTime::fromMSecsSinceEpoch(0, QTimeZone::utc());
        return e;
    }
    if (a.pwdLastSet < 0)
        return e; // when it was set is not known: nothing to count from
    if (a.hasPso) {
        Expiry p = expiresAfter(a.pwdLastSet, a.psoMaxAge, QStringLiteral("pso"));
        p.domain = a.domain;
        return p;
    }
    if (a.hasDomainMaxAge) {
        Expiry d = expiresAfter(a.pwdLastSet, a.domainMaxAge, QStringLiteral("domain"));
        d.domain = a.domain;
        return d;
    }
    return e;
}

int daysLeft(const Expiry &e, const QDateTime &now)
{
    if (e.state != Expiry::Expires || !e.expires.isValid())
        return -1;
    const qint64 seconds = now.secsTo(e.expires);
    return seconds <= 0 ? 0 : int(seconds / 86400);
}

QJsonObject toJson(const Expiry &e, const QDateTime &readAt)
{
    QJsonObject o{{QStringLiteral("state"), stateName(e.state)},
                  {QStringLiteral("source"), e.source},
                  {QStringLiteral("domain"), e.domain},
                  {QStringLiteral("readAt"), readAt.toUTC().toString(Qt::ISODate)}};
    if (e.expires.isValid())
        o.insert(QStringLiteral("expires"), e.expires.toUTC().toString(Qt::ISODateWithMs));
    return o;
}

Expiry fromJson(const QJsonObject &o)
{
    Expiry e;
    e.state = stateFrom(o.value(QStringLiteral("state")).toString());
    e.source = o.value(QStringLiteral("source")).toString();
    e.domain = o.value(QStringLiteral("domain")).toString();
    e.expires = QDateTime::fromString(o.value(QStringLiteral("expires")).toString(), Qt::ISODateWithMs);
    if (e.expires.isValid())
        e.expires = e.expires.toUTC();
    e.asOf = QDateTime::fromString(o.value(QStringLiteral("readAt")).toString(), Qt::ISODate).toUTC();
    if (e.state == Expiry::Expires && !e.expires.isValid())
        e.state = Expiry::Unknown;
    if (!e.asOf.isValid())
        return Expiry(); // a kept answer with no date it was read is no answer
    return e;
}

Expiry resolve(const DirectoryAnswer &answer, const QString &cacheFile, const QDateTime &now)
{
    if (!answer.onDomain) {
        if (!cacheFile.isEmpty())
            QFile::remove(cacheFile);
        return Expiry();
    }
    if (answer.reached) {
        const Expiry fresh = fromAnswer(answer);
        if (!cacheFile.isEmpty() && fresh.state != Expiry::Unknown) {
            QDir().mkpath(QFileInfo(cacheFile).absolutePath());
            QSaveFile f(cacheFile);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(QJsonDocument(toJson(fresh, now)).toJson(QJsonDocument::Compact));
                f.commit();
            }
        }
        return fresh;
    }
    // No domain controller: the last answer, said with when it was read -
    // only for the same domain.
    if (cacheFile.isEmpty())
        return Expiry();
    QFile f(cacheFile);
    if (!f.open(QIODevice::ReadOnly))
        return Expiry();
    Expiry kept = fromJson(QJsonDocument::fromJson(f.readAll()).object());
    if (kept.state == Expiry::Unknown || (!answer.domain.isEmpty() && kept.domain.compare(answer.domain, Qt::CaseInsensitive) != 0))
        return Expiry();
    return kept;
}

DirectoryAnswer answerFromJson(const QJsonObject &o)
{
    DirectoryAnswer a;
    a.onDomain = o.value(QStringLiteral("onDomain")).toBool(true);
    a.reached = o.value(QStringLiteral("reached")).toBool();
    a.domain = o.value(QStringLiteral("domain")).toString();
    if (o.contains(QStringLiteral("computed"))) {
        a.hasComputed = true;
        a.computed = number(o.value(QStringLiteral("computed")), -1);
    }
    a.pwdLastSet = number(o.value(QStringLiteral("pwdLastSet")), -1);
    a.userAccountControl = quint32(number(o.value(QStringLiteral("userAccountControl")), 0));
    if (o.contains(QStringLiteral("psoMaxAge"))) {
        a.hasPso = true;
        a.psoMaxAge = number(o.value(QStringLiteral("psoMaxAge")), 0);
    }
    if (o.contains(QStringLiteral("domainMaxAge"))) {
        a.hasDomainMaxAge = true;
        a.domainMaxAge = number(o.value(QStringLiteral("domainMaxAge")), 0);
    }
    return a;
}

} // namespace PasswordExpiry
