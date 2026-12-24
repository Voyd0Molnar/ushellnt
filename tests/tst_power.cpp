// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The machine's pace for the providers' polling (sdk/include/ushellnt/pace.h,
// docs/power.md): intervals doubled on battery, the work skipped while
// nobody sees the session; list rows and properties sent only when they
// change; and the debug counter of what wakes a process up.

#include "testtime.h"
#include "wakeups.h"

#include <ushellnt/modelrows.h>
#include <ushellnt/pace.h>

#include "rep_sysstats_1_0_source.h"

#include <QCoreApplication>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTest>
#include <QTimer>

class TestPower : public QObject
{
    Q_OBJECT

    // The switches below are honoured in hermetic runs only, which ctest's
    // suite-wide environment makes every test (cmake/UShellNTTests.cmake).
    static bool hermetic() { return qEnvironmentVariableIntValue("USHELLNT_HERMETIC") == 1; }

    static void setEnv(const char *saving, const char *away)
    {
        if (saving)
            qputenv("USHELLNT_TEST_POWER_SAVING", saving);
        else
            qunsetenv("USHELLNT_TEST_POWER_SAVING");
        if (away)
            qputenv("USHELLNT_TEST_AWAY", away);
        else
            qunsetenv("USHELLNT_TEST_AWAY");
    }

private slots:
    void cleanup()
    {
        setEnv("0", "0");
    }

    void intervals()
    {
        using UShellNT::Pace;
        QCOMPARE(Pace::interval(1000, false), 1000);
        QCOMPARE(Pace::interval(1000, true), 2000);
        QCOMPARE(Pace::interval(15000, true), 30000);
        // Away: four times the base, at most 5 s; a longer base stays.
        QCOMPARE(Pace::interval(300, false, true), 1200);
        QCOMPARE(Pace::interval(2000, false, true), 5000);
        QCOMPARE(Pace::interval(2000, true, true), 5000);
        QCOMPARE(Pace::interval(10000, false, true), 10000);
        QCOMPARE(Pace::interval(5 * 60 * 1000, true, true), 5 * 60 * 1000);
    }

    // Hermetic: what the switches say, never the machine (a laptop on
    // battery changes nothing the tests see).
    void testSwitches()
    {
        if (!hermetic())
            QSKIP("run through ctest (USHELLNT_HERMETIC=1)");
        setEnv(nullptr, nullptr);
        QVERIFY(!UShellNT::Pace::saving());
        QVERIFY(!UShellNT::Pace::away());
        setEnv("1", "1");
        QVERIFY(UShellNT::Pace::saving());
        QVERIFY(UShellNT::Pace::away());
        setEnv("0", "0");
        QVERIFY(!UShellNT::Pace::saving());
        QVERIFY(!UShellNT::Pace::away());
    }

    // Power saving doubles the interval from the start and keeps it.
    void savingDoublesTheTimer()
    {
        if (!hermetic())
            QSKIP("run through ctest (USHELLNT_HERMETIC=1)");
        setEnv("1", "0");
        QTimer timer;
        int runs = 0;
        UShellNT::pace(timer, 40, [&runs] { ++runs; });
        QCOMPARE(timer.interval(), 80);
        timer.start();
        QTRY_VERIFY_WITH_TIMEOUT(runs >= 2, TestTime::ms(5000));
        QCOMPARE(timer.interval(), 80);

        // Back on mains: the base again from the next tick.
        setEnv("0", "0");
        const int before = runs;
        QTRY_VERIFY_WITH_TIMEOUT(runs > before, TestTime::ms(5000));
        QCOMPARE(timer.interval(), 40);
    }

    // Away: the work is skipped and the timer looks less often; the first
    // look after does the work again at the base.
    void awaySkipsTheWork()
    {
        if (!hermetic())
            QSKIP("run through ctest (USHELLNT_HERMETIC=1)");
        setEnv("0", "1");
        QTimer timer;
        int runs = 0;
        UShellNT::pace(timer, 20, [&runs] { ++runs; });
        timer.start();
        QTRY_COMPARE_WITH_TIMEOUT(timer.interval(), 80, TestTime::ms(5000));
        QTest::qWait(200);
        QCOMPARE(runs, 0);

        setEnv("0", "0");
        QTRY_VERIFY_WITH_TIMEOUT(runs > 0, TestTime::ms(5000));
        QCOMPARE(timer.interval(), 20);
    }

    // PaceFlag::Always: the work goes on while away (it records or guards).
    void alwaysRunsAway()
    {
        if (!hermetic())
            QSKIP("run through ctest (USHELLNT_HERMETIC=1)");
        setEnv("0", "1");
        QTimer timer;
        int runs = 0;
        UShellNT::pace(timer, 20, [&runs] { ++runs; }, UShellNT::PaceFlag::Always);
        timer.start();
        QTRY_VERIFY_WITH_TIMEOUT(runs >= 2, TestTime::ms(5000));
        QCOMPARE(timer.interval(), 20);
    }

    // A property set to the value it has sends nothing: the generated
    // SimpleSource setters compare (what reaches the core over Qt Remote
    // Objects is what is emitted here).
    void samePropertyOneChange()
    {
        // READONLY properties: their setters are protected, and setInterest
        // is pure - a source of the test's own.
        struct Source : SysStatsV1_0SimpleSource
        {
            using SysStatsV1_0SimpleSource::setCpuLoad;
            void setInterest(QString, QStringList) override {}
        } source;
        QSignalSpy spy(&source, &SysStatsV1_0SimpleSource::cpuLoadChanged);
        source.setCpuLoad(0.25);
        source.setCpuLoad(0.25);
        QCOMPARE(spy.count(), 1);
        source.setCpuLoad(0.5);
        QCOMPARE(spy.count(), 2);
    }

    // A list written again with the same rows sends no change.
    void sameRowsNoChange()
    {
        QStandardItemModel model;
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        auto write = [&](const QStringList &paths, quint64 used) {
            UShellNT::ModelRows::resize(model, int(paths.size()));
            bool any = false;
            for (int i = 0; i < paths.size(); ++i)
                any |= UShellNT::ModelRows::set(model, i, {{Qt::UserRole + 1, paths[i]}, {Qt::UserRole + 3, used}});
            return any;
        };
        QVERIFY(write({QStringLiteral("C:\\"), QStringLiteral("D:\\")}, 10));
        QCOMPARE(model.rowCount(), 2);
        const int afterFirst = int(changed.count());
        QVERIFY(!write({QStringLiteral("C:\\"), QStringLiteral("D:\\")}, 10));
        QCOMPARE(changed.count(), afterFirst);
        QCOMPARE(inserted.count(), 1);

        // One value changed: one row told.
        QVERIFY(write({QStringLiteral("C:\\"), QStringLiteral("D:\\")}, 11));
        QVERIFY(changed.count() > afterFirst);
        QCOMPARE(model.item(1)->data(Qt::UserRole + 3).toULongLong(), quint64(11));

        // A row gone: removed at the end, the first kept.
        QStandardItem *first = model.item(0);
        QVERIFY(write({QStringLiteral("C:\\")}, 11) == false);
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(model.item(0), first);
    }

    // The debug counter: off without USHELLNT_DEBUG; on, a QTimer counts
    // under its owner and interval.
    void wakeupsCounted()
    {
        qunsetenv("USHELLNT_DEBUG");
        QVERIFY(!Wakeups::install(QStringLiteral("test")));

        Wakeups *w = Wakeups::install(QStringLiteral("test"), true);
        QVERIFY(w);
        QObject owner;
        owner.setObjectName(QStringLiteral("owner"));
        auto *timer = new QTimer(&owner);
        timer->setInterval(10);
        QCOMPARE(Wakeups::sourceOf(timer), QStringLiteral("QObject(owner)/QTimer 10ms"));
        timer->start();
        QTest::qWait(200);
        timer->stop();
        const QHash<QString, int> counts = w->counts();
        QVERIFY2(counts.value(QStringLiteral("QObject(owner)/QTimer 10ms")) >= 3,
                 qPrintable(QStringList(counts.keys()).join(QStringLiteral(", "))));
        w->report();
        QVERIFY(w->counts().isEmpty());
        delete w;
    }
};

QTEST_GUILESS_MAIN(TestPower)
#include "tst_power.moc"
