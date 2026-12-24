// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A domain password's expiry worked out from what the directory says
// (plugins/ushellnt.keyboard/passwordexpiry.{h,cpp}, compiled in here): the
// computed expiry time wins - it counts fine-grained password policies -
// then the user's resulting policy (PSO), then the domain's maximum age;
// "never" in its several spellings, a smart card account, a password to
// change now; and away from the domain the last answer, kept with dates
// only, comes back with when it was read. No Windows and no directory:
// the answers are made up, the kept file is in a temporary folder.

#include "passwordexpiry.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <limits>

using namespace PasswordExpiry;

class TestKeyboard2 : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    const QDateTime m_now = QDateTime(QDate(2026, 12, 16), QTime(12, 0), QTimeZone::utc());

    static qint64 days(int n) { return -qint64(n) * 86400LL * 10000000LL; } // a maximum age, as the directory writes it
    qint64 at(int dayOffset) const { return toFileTime(m_now.addDays(dayOffset)); }
    DirectoryAnswer reached() const
    {
        DirectoryAnswer a;
        a.onDomain = true;
        a.reached = true;
        a.domain = "corp.example";
        return a;
    }
    QString cache() const { return m_dir.filePath("keyboard/password.json"); }

private slots:
    void fileTimes()
    {
        QCOMPARE(fromFileTime(toFileTime(m_now)), m_now);
        // 1970-01-01 is 11644473600 seconds after 1601-01-01.
        QCOMPARE(toFileTime(QDateTime::fromMSecsSinceEpoch(0, QTimeZone::utc())), 116444736000000000LL);
    }

    void computedWins()
    {
        DirectoryAnswer a = reached();
        a.hasComputed = true;
        a.computed = at(10);
        a.pwdLastSet = at(-1);
        a.hasPso = true;
        a.psoMaxAge = days(1);
        a.hasDomainMaxAge = true;
        a.domainMaxAge = days(5);
        const Expiry e = fromAnswer(a);
        QCOMPARE(e.state, Expiry::Expires);
        QCOMPARE(e.source, QString("computed"));
        QCOMPARE(e.expires, m_now.addDays(10));
        QCOMPARE(daysLeft(e, m_now), 10);
        QCOMPARE(e.domain, QString("corp.example"));
        QVERIFY(!e.asOf.isValid());
    }

    void psoWhenComputedMissing()
    {
        DirectoryAnswer a = reached();
        a.pwdLastSet = at(-20);
        a.hasPso = true;
        a.psoMaxAge = days(30);
        a.hasDomainMaxAge = true;
        a.domainMaxAge = days(90);
        const Expiry e = fromAnswer(a);
        QCOMPARE(e.source, QString("pso"));
        QCOMPARE(e.expires, m_now.addDays(10));
        QCOMPARE(daysLeft(e, m_now), 10);
        // The age written positive (not as the directory does) counts the same.
        a.psoMaxAge = -days(30);
        QCOMPARE(fromAnswer(a).expires, m_now.addDays(10));
    }

    void domainLast()
    {
        DirectoryAnswer a = reached();
        a.pwdLastSet = at(-40);
        a.hasDomainMaxAge = true;
        a.domainMaxAge = days(42);
        const Expiry e = fromAnswer(a);
        QCOMPARE(e.source, QString("domain"));
        QCOMPARE(daysLeft(e, m_now), 2);
        // Run out: 0, never below.
        QCOMPARE(daysLeft(e, m_now.addDays(5)), 0);
        // Nothing to count with: unknown.
        DirectoryAnswer none = reached();
        none.pwdLastSet = at(-40);
        QCOMPARE(fromAnswer(none).state, Expiry::Unknown);
        QCOMPARE(daysLeft(fromAnswer(none), m_now), -1);
    }

    void neverExpires()
    {
        // The directory's computed "never".
        DirectoryAnswer computed = reached();
        computed.hasComputed = true;
        computed.computed = kNever;
        QCOMPARE(fromAnswer(computed).state, Expiry::Never);
        QCOMPARE(daysLeft(fromAnswer(computed), m_now), -1);

        // The account's flag, whatever else is there.
        DirectoryAnswer flag = reached();
        flag.userAccountControl = kDontExpire | 0x200; // and a normal account
        flag.hasComputed = true;
        flag.computed = at(3);
        QCOMPARE(fromAnswer(flag).state, Expiry::Never);
        QCOMPARE(fromAnswer(flag).source, QString("account"));

        // A maximum age of 0, or of the smallest 64-bit value, is no maximum.
        for (const qint64 none : {qint64(0), std::numeric_limits<qint64>::min()}) {
            DirectoryAnswer domain = reached();
            domain.pwdLastSet = at(-400);
            domain.hasDomainMaxAge = true;
            domain.domainMaxAge = none;
            QCOMPARE(fromAnswer(domain).state, Expiry::Never);
            DirectoryAnswer pso = domain;
            pso.hasPso = true;
            pso.psoMaxAge = none;
            pso.domainMaxAge = days(1);
            QCOMPARE(fromAnswer(pso).state, Expiry::Never);
            QCOMPARE(fromAnswer(pso).source, QString("pso"));
        }
    }

    void smartCard()
    {
        DirectoryAnswer a = reached();
        a.userAccountControl = kSmartCardRequired;
        a.pwdLastSet = at(-400);
        a.hasDomainMaxAge = true;
        a.domainMaxAge = days(42);
        const Expiry e = fromAnswer(a);
        QCOMPARE(e.state, Expiry::SmartCard);
        QCOMPARE(daysLeft(e, m_now), -1);
    }

    void changeNow()
    {
        DirectoryAnswer lastSet = reached();
        lastSet.pwdLastSet = 0;
        lastSet.hasDomainMaxAge = true;
        lastSet.domainMaxAge = days(42);
        QCOMPARE(fromAnswer(lastSet).source, QString("changeNow"));
        QCOMPARE(daysLeft(fromAnswer(lastSet), m_now), 0);
        DirectoryAnswer computed = reached();
        computed.hasComputed = true;
        computed.computed = 0;
        QCOMPARE(daysLeft(fromAnswer(computed), m_now), 0);
    }

    void offlineKeepsTheLastAnswer()
    {
        QFile::remove(cache());
        DirectoryAnswer a = reached();
        a.hasComputed = true;
        a.computed = at(9);
        const Expiry fresh = resolve(a, cache(), m_now);
        QCOMPARE(daysLeft(fresh, m_now), 9);
        QVERIFY(!fresh.asOf.isValid());
        QVERIFY(QFile::exists(cache()));

        // Two days later, no domain controller: the same date, said as of
        // the day it was read.
        DirectoryAnswer away;
        away.onDomain = true;
        away.domain = "corp.example";
        const QDateTime later = m_now.addDays(2);
        const Expiry kept = resolve(away, cache(), later);
        QCOMPARE(kept.state, Expiry::Expires);
        QCOMPARE(kept.expires, m_now.addDays(9));
        QCOMPARE(kept.asOf, m_now);
        QCOMPARE(daysLeft(kept, later), 7);
        QCOMPARE(kept.domain, QString("corp.example"));

        // Another domain's kept answer is not this one's.
        away.domain = "other.example";
        QCOMPARE(resolve(away, cache(), later).state, Expiry::Unknown);

        // Nothing kept: unknown.
        DirectoryAnswer nowhere = away;
        nowhere.domain = "corp.example";
        QCOMPARE(resolve(nowhere, m_dir.filePath("none/password.json"), later).state, Expiry::Unknown);

        // Off the domain: unknown, and the kept file goes.
        DirectoryAnswer off;
        QCOMPARE(resolve(off, cache(), later).state, Expiry::Unknown);
        QVERIFY(!QFile::exists(cache()));
    }

    void keptFileHasDatesOnly()
    {
        QFile::remove(cache());
        DirectoryAnswer a = reached();
        a.pwdLastSet = at(-20);
        a.hasPso = true;
        a.psoMaxAge = days(30);
        resolve(a, cache(), m_now);
        QFile f(cache());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        QStringList keys = o.keys();
        keys.sort();
        QCOMPARE(keys, QStringList({"domain", "expires", "readAt", "source", "state"}));
        QCOMPARE(o.value("source").toString(), QString("pso"));
        // Read back, it is the same answer, as of when it was written.
        Expiry back = fromJson(o);
        QCOMPARE(back.expires, m_now.addDays(10));
        QCOMPARE(back.asOf, m_now);
    }

    void madeUpDirectory()
    {
        // 64-bit values as decimal text: a JSON number would lose digits.
        const QJsonObject o{{"reached", true},
                            {"domain", "corp.example"},
                            {"computed", QString::number(at(4))},
                            {"pwdLastSet", QString::number(at(-1))},
                            {"userAccountControl", 512},
                            {"psoMaxAge", QString::number(days(30))}};
        const DirectoryAnswer a = answerFromJson(o);
        QVERIFY(a.onDomain);
        QVERIFY(a.reached);
        QVERIFY(a.hasComputed);
        QCOMPARE(a.computed, at(4));
        QCOMPARE(a.pwdLastSet, at(-1));
        QCOMPARE(a.userAccountControl, quint32(512));
        QVERIFY(a.hasPso);
        QVERIFY(!a.hasDomainMaxAge);
        QCOMPARE(daysLeft(fromAnswer(a), m_now), 4);
        QCOMPARE(answerFromJson(QJsonObject{{"onDomain", false}}).onDomain, false);
    }
};

QTEST_GUILESS_MAIN(TestKeyboard2)
#include "tst_keyboard2.moc"
