// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Sign-out and shutdown (core/common/sessionend.h): the session-end steps
// in order, once, bounded in time; the records cleared so the next start
// gives nothing back twice; the guard never starting the shell again while
// the session ends. The steps are fakes; the leftovers run dry
// (USHELLNT_LEFTOVERS_DRYRUN) in a temporary state folder - nothing on the
// screen, the taskbar or the power plan is touched.

#include "leftovers.h"
#include "sessionend.h"
#include "shellstate.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

class TestSessionEnd : public QObject
{
    Q_OBJECT

    QTemporaryDir m_state;

    QString path(const char *name) const { return QDir(m_state.path()).absoluteFilePath(QLatin1String(name)); }

    void write(const char *name, const QByteArray &bytes)
    {
        QFile f(path(name));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_state.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
        qunsetenv("USHELLNT_SESSION_ENDING");
        QCOMPARE(QDir(ShellState::dir()).absolutePath(), QDir(m_state.path()).absolutePath());
    }

    void init()
    {
        SessionEnd::resetForTest();
        qunsetenv("USHELLNT_SESSION_ENDING");
        qunsetenv("USHELLNT_LEFTOVERS_DRYRUN_POWER");
        for (const QString &name : QDir(m_state.path()).entryList(QDir::Files))
            QFile::remove(QDir(m_state.path()).absoluteFilePath(name));
    }

    void notEndingByDefault()
    {
        QVERIFY(!SessionEnd::ending());
        QVERIFY(SessionEnd::guardMayRestart());
        QVERIFY(!SessionEnd::done());
    }

    void queryFlushesAndSaysYes()
    {
        int flushed = 0;
        int givenBack = 0;
        SessionEnd::Steps steps;
        steps.flushLayout = [&] { ++flushed; };
        steps.giveBack = [&] {
            ++givenBack;
            return QStringList();
        };
        QVERIFY(SessionEnd::query(steps));
        QCOMPARE(flushed, 1);
        QCOMPARE(givenBack, 0); // only at WM_ENDSESSION: the end may still be cancelled
        QVERIFY(SessionEnd::ending());
        QVERIFY(!SessionEnd::guardMayRestart());
        QVERIFY(!SessionEnd::done());
    }

    void endRunsEveryStepInOrderOnce()
    {
        QStringList order;
        SessionEnd::Steps steps;
        steps.flushLayout = [&] { order << QStringLiteral("flush"); };
        steps.stopRehiding = [&] { order << QStringLiteral("stop"); };
        steps.giveBack = [&] {
            order << QStringLiteral("give back");
            return QStringList{QStringLiteral("taskbar"), QStringLiteral("power plan")};
        };
        QCOMPARE(SessionEnd::end(steps),
                 (QStringList{QStringLiteral("layout"), QStringLiteral("taskbar"), QStringLiteral("power plan")}));
        QCOMPARE(order, (QStringList{QStringLiteral("flush"), QStringLiteral("stop"), QStringLiteral("give back")}));
        QVERIFY(SessionEnd::done());
        QVERIFY(SessionEnd::ending());
        // Each of the bars hears WM_ENDSESSION: the rest do nothing.
        QVERIFY(SessionEnd::end(steps).isEmpty());
        QCOMPARE(order.size(), 3);
    }

    void emptyStepsAreSkipped()
    {
        SessionEnd::Steps steps;
        steps.giveBack = [] { return QStringList(); };
        QVERIFY(SessionEnd::end(steps).isEmpty());
        QVERIFY(SessionEnd::done());
    }

    void slowGiveBackIsNotWaitedFor()
    {
        // Explorer busy ending itself: the steps after the budget are left
        // to the process exit, the end returns in time.
        auto finished = std::make_shared<std::atomic<bool>>(false);
        SessionEnd::Steps steps;
        steps.giveBack = [finished] {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            finished->store(true);
            return QStringList{QStringLiteral("taskbar")};
        };
        QElapsedTimer timer;
        timer.start();
        const QStringList done = SessionEnd::end(steps, 50);
        QVERIFY(timer.elapsed() < 350);
        QCOMPARE(done, QStringList{QStringLiteral("(gave up waiting)")});
        QVERIFY(!finished->load());
        QTRY_VERIFY_WITH_TIMEOUT(finished->load(), 5000); // the thread ends on its own
    }

    void cancelledGoesOn()
    {
        SessionEnd::Steps steps;
        QVERIFY(SessionEnd::query(steps));
        QVERIFY(SessionEnd::ending());
        SessionEnd::cancelled();
        QVERIFY(!SessionEnd::ending());
        QVERIFY(SessionEnd::guardMayRestart());
        QVERIFY(!SessionEnd::done());
    }

    void environmentSaysEnding()
    {
        qputenv("USHELLNT_SESSION_ENDING", "1");
        QVERIFY(SessionEnd::ending());
        QVERIFY(!SessionEnd::guardMayRestart());
        qunsetenv("USHELLNT_SESSION_ENDING");
        QVERIFY(SessionEnd::guardMayRestart());
    }

    void recordsGoneSoNothingTwice()
    {
        // The real leftovers (dry run): the taskbar's record and a mode's.
        write("taskbar.txt", "3");
        write("mode.json", "{\"mode\": \"focus\", \"powerBefore\": \"381b4222-f694-41f0-9685-ff5bb260df2e\","
                           " \"powerDuring\": \"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c\"}");
        qputenv("USHELLNT_LEFTOVERS_DRYRUN_POWER", "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c");
        int flushed = 0;
        SessionEnd::Steps steps;
        steps.flushLayout = [&] { ++flushed; };
        QCOMPARE(SessionEnd::end(steps),
                 (QStringList{QStringLiteral("layout"), QStringLiteral("taskbar"), QStringLiteral("power plan")}));
        QCOMPARE(flushed, 1);
        QVERIFY(!QFile::exists(path("taskbar.txt")));
        QVERIFY(!QFile::exists(path("mode.json")));
        // The next start - the guard's or the host's - finds nothing left.
        QVERIFY(Leftovers::giveBack().isEmpty());
    }

    void guardAfterTheHostGaveBackFindsNothing()
    {
        // The host gave everything back at WM_ENDSESSION; the guard, seeing
        // the shell end while the session ends, gives back what is left -
        // nothing - and does not start it again.
        write("taskbar.txt", "3");
        SessionEnd::Steps host;
        QCOMPARE(SessionEnd::end(host), QStringList{QStringLiteral("taskbar")});
        SessionEnd::resetForTest(); // the guard is another process
        SessionEnd::setEnding();
        QVERIFY(!SessionEnd::guardMayRestart());
        QVERIFY(SessionEnd::end({}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestSessionEnd)
#include "tst_sessionend.moc"
