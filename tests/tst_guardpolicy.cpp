// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The guard's decisions (core/common/guardpolicy.h) and one shell per
// sign-in (core/common/singleinstance.h): what each exit code means, that
// quitting leaves nothing for Windows to start again after an update, the
// restart command line as Windows reads it back, crashes that decay, and a
// second guard or host told apart from the first. Pure logic and a named
// mutex (a lock file off Windows) of the test's own name - nothing is
// started, nothing on the screen or the taskbar is touched.

#include "guardpolicy.h"
#include "hermetic.h"
#include "shellstate.h"
#include "singleinstance.h"

#include <QTest>

#include <memory>

using GuardPolicy::CrashCounter;
using GuardPolicy::Outcome;

class TestGuardPolicy : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // A name of the test's own: never the user's shell's.
        qputenv("USHELLNT_INSTANCE", "tst-guardpolicy");
    }

    void exitCodes()
    {
        QVERIFY(GuardPolicy::outcome(ShellState::kExitQuit, false) == Outcome::Quit);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitRestart, false) == Outcome::Restart);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitHung, false) == Outcome::Hung);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitConfig, false) == Outcome::Config);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitRunning, false) == Outcome::AlreadyRunning);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitSafeMode, false) == Outcome::SafeMode);
        QCOMPARE(ShellState::kExitSafeMode, 77);
        QVERIFY(GuardPolicy::outcome(1, false) == Outcome::Crash);
        QVERIFY(GuardPolicy::outcome(int(0xC0000005), false) == Outcome::Crash);
        // A crash exit is a crash whatever the code says.
        QVERIFY(GuardPolicy::outcome(ShellState::kExitQuit, true) == Outcome::Crash);
        QVERIFY(GuardPolicy::outcome(ShellState::kExitRestart, true) == Outcome::Crash);
        // The codes stay apart.
        const QList<int> codes{ShellState::kExitQuit, ShellState::kExitRunning, ShellState::kExitRestart,
                               ShellState::kExitHung, ShellState::kExitConfig, ShellState::kExitSafeMode,
                               ShellState::kExitUpdate};
        for (int i = 0; i < codes.size(); ++i)
            for (int j = i + 1; j < codes.size(); ++j)
                QVERIFY(codes.at(i) != codes.at(j));
    }

    void quitSuppressesTheUpdateRestart()
    {
        // The user quit: an update must not bring the shell back.
        QVERIFY(!GuardPolicy::keepUpdateRestart(Outcome::Quit));
        QVERIFY(!GuardPolicy::keepUpdateRestart(Outcome::Config));
        QVERIFY(!GuardPolicy::keepUpdateRestart(Outcome::AlreadyRunning));
        // The guard goes on: it stays registered.
        QVERIFY(GuardPolicy::keepUpdateRestart(Outcome::Restart));
        QVERIFY(GuardPolicy::keepUpdateRestart(Outcome::Crash));
        QVERIFY(GuardPolicy::keepUpdateRestart(Outcome::Hung));
        QVERIFY(GuardPolicy::keepUpdateRestart(Outcome::SafeMode));
    }

    // Safe mode asked for: no crash counted, nothing given back by the
    // guard (the host's way out did, as on a restart).
    void safeModeAskedForIsNoCrash()
    {
        QVERIFY(!GuardPolicy::countsAsCrash(Outcome::SafeMode));
        QVERIFY(!GuardPolicy::restoresTaskbar(Outcome::SafeMode));
    }

    // A crash loop: Windows' taskbar back after each crash, safe mode after
    // the third quick one.
    void crashLoopMeansSafeModeAndTheTaskbar()
    {
        QVERIFY(GuardPolicy::restoresTaskbar(Outcome::Crash));
        QVERIFY(GuardPolicy::restoresTaskbar(Outcome::Hung));
        QVERIFY(GuardPolicy::countsAsCrash(Outcome::Crash));
        CrashCounter c;
        qint64 now = 1'000'000;
        bool safe = false;
        for (int i = 0; i < CrashCounter::kQuickForSafeMode; ++i)
            safe = c.crashed(2000, now += 5000);
        QVERIFY(safe);
    }

    // How the guard was asked to start: --safe-mode (and the guard's own
    // --blame) never stay in the host's arguments.
    void startRequest()
    {
        auto r = GuardPolicy::startRequest({"--layout", "a.json", "--safe-mode"});
        QVERIFY(r.safeMode);
        QCOMPARE(r.hostArgs, QStringList({"--layout", "a.json"}));
        r = GuardPolicy::startRequest({"--blame", "x.widget", "--theme", "t", "--blame=y"});
        QVERIFY(!r.safeMode);
        QCOMPARE(r.hostArgs, QStringList({"--theme", "t"}));
        r = GuardPolicy::startRequest({});
        QVERIFY(!r.safeMode);
        QVERIFY(r.hostArgs.isEmpty());
        // What Windows' restart after an update gets: never --safe-mode.
        QVERIFY(!GuardPolicy::restartCommandLine(GuardPolicy::startRequest({"--safe-mode", "--x"}).hostArgs).contains("safe"));
        QCOMPARE(QString(GuardPolicy::kSafeModeKey), QString("Ctrl+Alt+Shift+F11"));
    }

    // The guard ending with no shell tells the user the way back.
    void strandedNoteSaysTheWayBack()
    {
        const QString note = GuardPolicy::strandedNote(QStringLiteral("uShellNT stopped."), QStringLiteral("C:\\state"));
        QVERIFY(note.startsWith(QStringLiteral("uShellNT stopped.")));
        QVERIFY2(note.contains(QStringLiteral("taskbar is back")), qPrintable(note));
        QVERIFY2(note.contains(QStringLiteral("Start menu")), qPrintable(note));
        QVERIFY2(note.contains(QStringLiteral("Win+R")), qPrintable(note));
        QVERIFY2(note.contains(QStringLiteral("ushellnt restore-taskbar")), qPrintable(note));
        QVERIFY2(note.contains(QStringLiteral("guard.log in C:\\state")), qPrintable(note));
    }

    // Never a message box in a test run: nobody would click it away.
    void noMessageBoxInTests()
    {
        const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
        qputenv("USHELLNT_GUARD_QUIET", "1");
        QVERIFY(!GuardPolicy::mayShowMessage());
        qunsetenv("USHELLNT_GUARD_QUIET");
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QVERIFY(!GuardPolicy::mayShowMessage());
        // Hermetic (ctest sets it suite-wide): off whatever the platform.
        if (Hermetic::on()) {
            qputenv("QT_QPA_PLATFORM", "windows");
            QVERIFY(!GuardPolicy::mayShowMessage());
        }
        if (platform.isNull())
            qunsetenv("QT_QPA_PLATFORM");
        else
            qputenv("QT_QPA_PLATFORM", platform);
    }

    void restartCommandLine()
    {
        QCOMPARE(GuardPolicy::restartCommandLine({}), QString());
        QCOMPARE(GuardPolicy::restartCommandLine({QStringLiteral("--theme"), QStringLiteral("x")}),
                 QStringLiteral("\"--theme\" \"x\""));
        QCOMPARE(GuardPolicy::restartCommandLine({QStringLiteral("C:\\My Plugins\\")}),
                 QStringLiteral("\"C:\\My Plugins\\\\\""));
        QCOMPARE(GuardPolicy::restartCommandLine({QStringLiteral("a\"b")}), QStringLiteral("\"a\\\"b\""));
        QCOMPARE(GuardPolicy::restartCommandLine({QStringLiteral("a\\\"b")}), QStringLiteral("\"a\\\\\\\"b\""));
        QCOMPARE(GuardPolicy::restartCommandLine({QStringLiteral("a\\b")}), QStringLiteral("\"a\\b\""));
        QCOMPARE(GuardPolicy::restartCommandLine({QString()}), QStringLiteral("\"\""));
    }

    void threeQuickCrashesMeanSafeMode()
    {
        CrashCounter c;
        qint64 now = 1000000;
        QVERIFY(!c.crashed(1000, now += 2000));
        QVERIFY(!c.crashed(1000, now += 2000));
        QVERIFY(c.crashed(1000, now += 2000));
        QCOMPARE(c.quick(), 3);
        c.reset();
        QCOMPARE(c.quick(), 0);
        QCOMPARE(c.recent(now), 0);
    }

    void aLongRunEndsTheStreak()
    {
        CrashCounter c;
        qint64 now = 1000000;
        QVERIFY(!c.crashed(1000, now += 2000));
        QVERIFY(!c.crashed(1000, now += 2000));
        // A crash after a long run starts the streak again.
        QVERIFY(!c.crashed(CrashCounter::kQuickMs + 1, now += CrashCounter::kQuickMs));
        QCOMPARE(c.quick(), 1);
        // So does a restart asked for after a long, healthy run.
        QVERIFY(!c.crashed(1000, now += 2000));
        QCOMPARE(c.quick(), 2);
        // The healthy run lasted ten minutes: the clock moves on with it (a
        // crash 2 s after the last one would be the fifth in ten minutes,
        // which is safe mode by the other rule - crashesInTheWindowDecay).
        c.ranCleanly(CrashCounter::kWindowMs);
        QCOMPARE(c.quick(), 0);
        now += CrashCounter::kWindowMs;
        QCOMPARE(c.recent(now + 2000), 0);
        QVERIFY(!c.crashed(1000, now += 2000));
        QCOMPARE(c.quick(), 1);
        // A quick restart does not.
        c.ranCleanly(1000);
        QCOMPARE(c.quick(), 1);
    }

    void crashesInTheWindowDecay()
    {
        CrashCounter c;
        qint64 now = 1000000;
        const qint64 longRun = 2 * 60 * 1000;
        // Four long runs ending in a crash within ten minutes: not yet.
        for (int i = 0; i < 4; ++i)
            QVERIFY(!c.crashed(longRun, now += longRun));
        QCOMPARE(c.recent(now), 4);
        // An hour later they no longer count.
        now += 60 * 60 * 1000;
        QCOMPARE(c.recent(now), 0);
        QVERIFY(!c.crashed(longRun, now));
        QCOMPARE(c.recent(now), 1);
        // Five within ten minutes: safe mode.
        for (int i = 0; i < 3; ++i)
            QVERIFY(!c.crashed(longRun, now += longRun));
        QVERIFY(c.crashed(longRun, now += longRun));
    }

    // A sleep between crashes: the wall clock went on, so crashes before a
    // three-hour sleep are out of the window after it (the uptime that ran
    // through the sleep is long, so no streak either).
    void aSleepEndsTheWindow()
    {
        CrashCounter c;
        qint64 now = 1000000;
        const qint64 longRun = 2 * 60 * 1000;
        for (int i = 0; i < 4; ++i)
            QVERIFY(!c.crashed(longRun, now += longRun));
        now += 3 * 60 * 60 * 1000; // asleep
        QCOMPARE(c.recent(now), 0);
        QVERIFY(!c.crashed(longRun + 3 * 60 * 60 * 1000, now));
        QCOMPARE(c.recent(now), 1);
        QCOMPARE(c.quick(), 1);
    }

    // The clock set back an hour: crashes recorded "later" than now no
    // longer count - neither towards the window nor kept in it.
    void aClockSetBackDropsLaterCrashes()
    {
        CrashCounter c;
        qint64 now = 10000000;
        const qint64 longRun = 2 * 60 * 1000;
        for (int i = 0; i < 4; ++i)
            QVERIFY(!c.crashed(longRun, now += longRun));
        QCOMPARE(c.recent(now), 4);
        now -= 60 * 60 * 1000; // set back
        QCOMPARE(c.recent(now), 0);
        // A fifth crash now is the first that counts, not the fifth.
        QVERIFY(!c.crashed(longRun, now));
        QCOMPARE(c.recent(now), 1);
        // The dropped ones stay gone when the clock catches up with them.
        now += 60 * 60 * 1000;
        QCOMPARE(c.recent(now), 0);
    }

    void instanceNames()
    {
        QCOMPARE(SingleInstance::nameFor(QStringLiteral("guard"), 2, QString()), QStringLiteral("uShellNT-guard-2"));
        QCOMPARE(SingleInstance::nameFor(QStringLiteral("host"), 2, QString()), QStringLiteral("uShellNT-host-2"));
        // Another session, another name; guard and host never share one.
        QVERIFY(SingleInstance::nameFor(QStringLiteral("guard"), 1, QString())
                != SingleInstance::nameFor(QStringLiteral("guard"), 2, QString()));
        // A key: no backslash (a namespace) or other odd character gets through.
        QCOMPARE(SingleInstance::nameFor(QStringLiteral("host"), 1, QStringLiteral("a\\b c/d.e_f-g")),
                 QStringLiteral("uShellNT-host-1-a_b_c_d.e_f-g"));
        QCOMPARE(SingleInstance::nameFor(QStringLiteral("host"), 1, QString(300, QLatin1Char('x'))).size(),
                 QStringLiteral("uShellNT-host-1-").size() + 120);
    }

    void keyFromTheEnvironment()
    {
        QCOMPARE(SingleInstance::keyFromEnvironment(), QStringLiteral("tst-guardpolicy"));
        qunsetenv("USHELLNT_INSTANCE");
        qputenv("USHELLNT_CONTROL", "pipe-of-a-test");
        QCOMPARE(SingleInstance::keyFromEnvironment(), QStringLiteral("pipe-of-a-test"));
        qunsetenv("USHELLNT_CONTROL");
        QCOMPARE(SingleInstance::keyFromEnvironment(), QString());
        qputenv("USHELLNT_INSTANCE", "tst-guardpolicy");
    }

    void oneShotRunsNeedNoInstance()
    {
        QVERIFY(SingleInstance::needed({}));
        QVERIFY(SingleInstance::needed({QStringLiteral("--theme"), QStringLiteral("x")}));
        QVERIFY(SingleInstance::needed({QStringLiteral("--safe-mode")}));
        QVERIFY(!SingleInstance::needed({QStringLiteral("--grab"), QStringLiteral("out")}));
        QVERIFY(!SingleInstance::needed({QStringLiteral("--grab=out")}));
        QVERIFY(!SingleInstance::needed({QStringLiteral("--list-plugins")}));
        QVERIFY(!SingleInstance::needed({QStringLiteral("--help")}));
        QVERIFY(!SingleInstance::needed({QStringLiteral("--version")}));
    }

    void aSecondInstanceIsToldApart()
    {
        auto first = std::make_unique<SingleInstance>(QStringLiteral("guard"));
        QVERIFY(first->isFirst());
        QVERIFY(first->name().endsWith(QLatin1String("-tst-guardpolicy")));
        {
            SingleInstance second(QStringLiteral("guard"));
            QVERIFY(!second.isFirst());
            QCOMPARE(second.name(), first->name());
            // The host's name is another: the guard's own host still starts.
            SingleInstance host(QStringLiteral("host"));
            QVERIFY(host.isFirst());
        }
        // The second one gave nothing up: the first still holds it.
        {
            SingleInstance third(QStringLiteral("guard"));
            QVERIFY(!third.isFirst());
        }
        // Once the first ends, the next start is the first again.
        first.reset();
        SingleInstance next(QStringLiteral("guard"));
        QVERIFY(next.isFirst());
    }
};

QTEST_GUILESS_MAIN(TestGuardPolicy)
#include "tst_guardpolicy.moc"
