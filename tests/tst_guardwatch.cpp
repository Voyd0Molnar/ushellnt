// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The host keeps an eye on its guard (core/common/guardwatch.h): a process
// id believed only of the real parent, a guard's end while the session
// ends or the shell quits is no reason for a new one, a few new guards at
// most, and a guard in adopt mode watches the shell it is given and starts
// none of its own.

#include "guardwatch.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace GuardWatch;

class TestGuardWatch : public QObject
{
    Q_OBJECT

private slots:
    void parentIsBelievedOnlyWhenItIsTheParent();
    void notMyParent();
    void guardEndsWhileTheSessionEndsOrTheShellQuits();
    void relaunchesAreLimited();
    void crashCodes();
    void argumentsForANewGuard();
    void adoptModeStartsNoShell();
};

void TestGuardWatch::parentIsBelievedOnlyWhenItIsTheParent()
{
    QVERIFY(parentMatches(1200, 1200, 1000, 2000));
    QVERIFY(parentMatches(1200, 1200, 2000, 2000)); // the same millisecond
    // Not the parent: another process named its id.
    QVERIFY(!parentMatches(1300, 1200, 1000, 2000));
    // The parent's id, but that process started after this one: the real
    // parent is gone and its id was given to another process.
    QVERIFY(!parentMatches(1200, 1200, 3000, 2000));
    // Start times not known: not believed.
    QVERIFY(!parentMatches(1200, 1200, 0, 2000));
    QVERIFY(!parentMatches(1200, 1200, 1000, 0));
    // Nothing claimed.
    QVERIFY(!parentMatches(0, 0, 1000, 2000));
}

void TestGuardWatch::notMyParent()
{
    // This process is not its own parent; nothing claimed is nothing.
    QCOMPARE(verifiedParent(quint32(QCoreApplication::applicationPid())), 0u);
    QCOMPARE(verifiedParent(0), 0u);

    qputenv(kGuardPidVar, QByteArray::number(QCoreApplication::applicationPid()));
    HostLink link({}, false);
    QVERIFY(!link.start()); // names a process that did not start this one
    QVERIFY(!guarded());
    qunsetenv(kGuardPidVar);

    qputenv(kGuardPidVar, "not a number");
    QCOMPARE(claimedFromEnvironment(kGuardPidVar), 0u);
    QVERIFY(!link.start());
    qunsetenv(kGuardPidVar);
}

void TestGuardWatch::guardEndsWhileTheSessionEndsOrTheShellQuits()
{
    QVERIFY(whenGuardEnds(true, false, 0) == GuardGone::Expected);
    QVERIFY(whenGuardEnds(false, true, 0) == GuardGone::Expected);
    QVERIFY(whenGuardEnds(true, true, 5) == GuardGone::Expected);
    QVERIFY(whenGuardEnds(false, false, 0) == GuardGone::Relaunch);

    const HostLink link({}, false);
    QVERIFY(link.decision(true) == GuardGone::Expected);
    QVERIFY(link.decision(false) == GuardGone::Relaunch);
}

void TestGuardWatch::relaunchesAreLimited()
{
    QVERIFY(whenGuardEnds(false, false, kMaxRelaunches - 1) == GuardGone::Relaunch);
    QVERIFY(whenGuardEnds(false, false, kMaxRelaunches) == GuardGone::GiveUp);
}

void TestGuardWatch::crashCodes()
{
    QVERIFY(looksLikeCrash(0xC0000005u)); // access violation
    QVERIFY(looksLikeCrash(0xC0000409u)); // stack buffer overrun / fail fast
    QVERIFY(looksLikeCrash(0x80000003u)); // breakpoint
    QVERIFY(!looksLikeCrash(0));
    QVERIFY(!looksLikeCrash(73));
    QVERIFY(!looksLikeCrash(75));
    QVERIFY(!looksLikeCrash(76));
    QVERIFY(!looksLikeCrash(78));
    QVERIFY(!looksLikeCrash(0xF291u)); // QProcess::kill
}

void TestGuardWatch::argumentsForANewGuard()
{
    const QStringList given = {QStringLiteral("--layout"), QStringLiteral("C:\\a\\layout.json"), QStringLiteral("--safe-mode"),
                               QStringLiteral("--blame"), QStringLiteral("acme.clock"), QStringLiteral("--theme"),
                               QStringLiteral("dark"), QStringLiteral("--blame=acme.weather")};
    const QStringList expected = {QStringLiteral("--layout"), QStringLiteral("C:\\a\\layout.json"), QStringLiteral("--theme"),
                                  QStringLiteral("dark")};
    QCOMPARE(adoptArguments(given), expected);
    QCOMPARE(adoptArguments({}), QStringList());
}

// The guard binary in adopt mode, this test its "shell": it says it
// watches this process and starts no shell. Killed, it is seen to end.
void TestGuardWatch::adoptModeStartsNoShell()
{
    QTemporaryDir state;
    QVERIFY(state.isValid());

    QProcess guard;
    guard.setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("USHELLNT_INSTANCE"), QStringLiteral("tst-guardwatch-adopt"));
    env.insert(QStringLiteral("USHELLNT_STATE_DIR"), state.path());
    env.insert(QStringLiteral("USHELLNT_LEFTOVERS_DRYRUN"), QStringLiteral("1"));
    env.insert(QLatin1String(kAdoptVar), QString::number(QCoreApplication::applicationPid()));
    env.remove(QLatin1String(kGuardPidVar));
    guard.setProcessEnvironment(env);
    guard.start(QStringLiteral(USHELLNT_GUARD_EXE), {QStringLiteral("--layout"), QStringLiteral("no-such-layout.json")});
    QVERIFY2(guard.waitForStarted(10000), qPrintable(guard.errorString()));

    QByteArray output;
    QElapsedTimer clock;
    clock.start();
    while (!output.contains("watching the shell") && clock.elapsed() < 15000 && guard.state() == QProcess::Running) {
        guard.waitForReadyRead(200);
        output += guard.readAll();
    }
    QVERIFY2(output.contains("watching the shell"), output.constData());
    QVERIFY2(output.contains(QByteArray::number(QCoreApplication::applicationPid())), output.constData());

    // A while longer: still no shell started.
    clock.restart();
    while (clock.elapsed() < 2000) {
        guard.waitForReadyRead(200);
        output += guard.readAll();
    }
    QVERIFY2(!output.contains("started the shell"), output.constData());
    QVERIFY2(!output.contains("did not start this guard"), output.constData());
    QCOMPARE(guard.state(), QProcess::Running);

    // Seen to end, as the host sees its guard end.
    bool ended = false;
    ProcessWatch watch;
    watch.ended = [&ended](quint32, bool) { ended = true; };
    QVERIFY(watch.watch(quint32(guard.processId())));
    guard.kill();
    QTRY_VERIFY_WITH_TIMEOUT(ended, 5000);
    QCOMPARE(watch.pid(), 0u);
    guard.waitForFinished(5000);
}

QTEST_GUILESS_MAIN(TestGuardWatch)
#include "tst_guardwatch.moc"
