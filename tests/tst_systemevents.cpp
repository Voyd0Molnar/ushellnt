// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Session and system events without Windows: Windows' own message numbers
// fed to SystemEvents (sleep, lock, RDP, the displays dark and lit, the
// clock set), what "unseen" means, the watchdog's grace after waking, and
// what a scene graph that cannot start does (core/host/graphicsrecovery.h).
// The part that needs a whole shell (bars placed again, Shell.unseen in QML)
// is in tst_matrix; real sleep and RDP are docs/test-matrix.md's manual list.

#include "graphicsrecovery.h"
#include "shellstate.h"
#include "systemevents.h"
#include "testtime.h"
#include "watchdog.h"

#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {
// Windows' numbers (winuser.h, pbt.h, wtsapi32.h).
constexpr quint32 kTimeChange = 0x001E;
constexpr quint32 kDisplayChange = 0x007E;
constexpr quint32 kPowerBroadcast = 0x0218;
constexpr quint32 kSessionChange = 0x02B1;
constexpr quintptr kSuspend = 0x0004, kResumeSuspend = 0x0007, kResumeAutomatic = 0x0012,
                   kPowerStatus = 0x000A, kPowerSetting = 0x8013;
constexpr quintptr kConsoleConnect = 0x1, kConsoleDisconnect = 0x2, kRemoteConnect = 0x3,
                   kRemoteDisconnect = 0x4, kLock = 0x7, kUnlock = 0x8;
} // namespace

class TestSystemEvents : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    // A SystemEvents as a fresh shell has it: on Windows its window may
    // have heard the displays' state at the start already (lit, normally).
    static void settleStart(SystemEvents &events)
    {
        QTest::qWait(100);
        if (events.displayOff())
            events.simulate(SystemEvents::DisplayOn);
        QTest::qWait(events.settle() + 100);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("USHELLNT_STATE_DIR", m_dir.filePath("state").toLocal8Bit());
        qputenv("USHELLNT_RESYNC_SETTLE_MS", "50");
    }

    // Every message the hidden window hears means one event; anything else
    // means none.
    void nativeMessagesMap_data()
    {
        QTest::addColumn<quint32>("message");
        QTest::addColumn<quintptr>("wParam");
        QTest::addColumn<int>("displayState");
        QTest::addColumn<int>("event");
        QTest::newRow("suspend") << kPowerBroadcast << kSuspend << -1 << int(SystemEvents::Suspending);
        QTest::newRow("resume by the user") << kPowerBroadcast << kResumeSuspend << -1 << int(SystemEvents::Resumed);
        QTest::newRow("resume by a timer") << kPowerBroadcast << kResumeAutomatic << -1 << int(SystemEvents::Resumed);
        QTest::newRow("mains or battery") << kPowerBroadcast << kPowerStatus << -1 << int(SystemEvents::PowerChanged);
        QTest::newRow("displays off") << kPowerBroadcast << kPowerSetting << 0 << int(SystemEvents::DisplayOff);
        QTest::newRow("displays on") << kPowerBroadcast << kPowerSetting << 1 << int(SystemEvents::DisplayOn);
        QTest::newRow("displays dimmed") << kPowerBroadcast << kPowerSetting << 2 << int(SystemEvents::DisplayOn);
        QTest::newRow("another power setting") << kPowerBroadcast << kPowerSetting << -1 << -1;
        QTest::newRow("unknown power event") << kPowerBroadcast << quintptr(0x0099) << -1 << -1;
        QTest::newRow("lock") << kSessionChange << kLock << -1 << int(SystemEvents::Locked);
        QTest::newRow("unlock") << kSessionChange << kUnlock << -1 << int(SystemEvents::Unlocked);
        QTest::newRow("console connect") << kSessionChange << kConsoleConnect << -1 << int(SystemEvents::Connected);
        QTest::newRow("remote connect") << kSessionChange << kRemoteConnect << -1 << int(SystemEvents::Connected);
        QTest::newRow("console disconnect") << kSessionChange << kConsoleDisconnect << -1 << int(SystemEvents::Disconnected);
        QTest::newRow("remote disconnect") << kSessionChange << kRemoteDisconnect << -1 << int(SystemEvents::Disconnected);
        QTest::newRow("session logon") << kSessionChange << quintptr(0x5) << -1 << -1;
        QTest::newRow("display change") << kDisplayChange << quintptr(32) << -1 << int(SystemEvents::DisplayChanged);
        QTest::newRow("time change") << kTimeChange << quintptr(0) << -1 << int(SystemEvents::TimeChanged);
        QTest::newRow("WM_PAINT") << quint32(0x000F) << quintptr(0) << -1 << -1;
    }
    void nativeMessagesMap()
    {
        QFETCH(quint32, message);
        QFETCH(quintptr, wParam);
        QFETCH(int, displayState);
        QFETCH(int, event);
        QCOMPARE(SystemEvents::fromNative(message, wParam, displayState), event);
    }

    // The displays dark: unseen, no resync; told again (Windows repeats the
    // state) nothing happens; lit again: one resync named "display on". The
    // state Windows sends at the start (lit) is no news.
    void displaysDarkAndLit()
    {
        SystemEvents events;
        settleStart(events);
        QSignalSpy happened(&events, &SystemEvents::happened);
        QSignalSpy resync(&events, &SystemEvents::resync);
        QSignalSpy unseen(&events, &SystemEvents::unseenChanged);

        QVERIFY(events.simulateNative(kPowerBroadcast, kPowerSetting, 1)); // lit, as at the start
        QCOMPARE(happened.count(), 0);
        QVERIFY(!events.unseen());

        QVERIFY(events.simulateNative(kPowerBroadcast, kPowerSetting, 0));
        QVERIFY(events.displayOff());
        QVERIFY(events.unseen());
        QCOMPARE(unseen.count(), 1);
        QCOMPARE(unseen.at(0).at(0).toBool(), true);
        QVERIFY(events.simulateNative(kPowerBroadcast, kPowerSetting, 0)); // said again
        QCOMPARE(happened.count(), 1);
        QTest::qWait(events.settle() + 100);
        QCOMPARE(resync.count(), 0);

        QVERIFY(events.simulateNative(kPowerBroadcast, kPowerSetting, 2)); // dimmed: lit
        QVERIFY(!events.displayOff());
        QVERIFY(!events.unseen());
        QCOMPARE(unseen.count(), 2);
        QCOMPARE(unseen.at(1).at(0).toBool(), false);
        QTRY_COMPARE(resync.count(), 1);
        QCOMPARE(resync.at(0).at(0).toString(), QString("display on"));
    }

    // Unseen is any of: locked, disconnected, the displays dark; told only
    // when the whole changes. Back from sleep the displays are lit.
    void unseenIsAnyOfThem()
    {
        SystemEvents events;
        settleStart(events);
        QSignalSpy unseen(&events, &SystemEvents::unseenChanged);
        events.simulateNative(kSessionChange, kLock);
        QVERIFY(events.unseen());
        events.simulateNative(kPowerBroadcast, kPowerSetting, 0);
        events.simulateNative(kSessionChange, kRemoteDisconnect);
        QCOMPARE(unseen.count(), 1); // already unseen
        events.simulateNative(kSessionChange, kUnlock);
        events.simulateNative(kSessionChange, kRemoteConnect);
        QVERIFY(events.unseen()); // the displays are still dark
        QCOMPARE(unseen.count(), 1);
        events.simulateNative(kPowerBroadcast, kSuspend);
        events.simulateNative(kPowerBroadcast, kResumeAutomatic);
        QVERIFY(!events.displayOff());
        QVERIFY(!events.unseen());
        QCOMPARE(unseen.count(), 2);
    }

    // One wake, one timeJumped: two resumes and the displays lit after them
    // tell the clocks once; the burst gives one resync.
    void resumeTellsTheClocksOnce()
    {
        SystemEvents events;
        settleStart(events);
        QSignalSpy jumped(&events, &SystemEvents::timeJumped);
        QSignalSpy resync(&events, &SystemEvents::resync);
        events.simulateNative(kPowerBroadcast, kPowerSetting, 0);
        events.simulateNative(kPowerBroadcast, kSuspend);
        events.simulateNative(kPowerBroadcast, kResumeAutomatic);
        events.simulateNative(kPowerBroadcast, kResumeSuspend);
        events.simulateNative(kPowerBroadcast, kPowerSetting, 1); // lit by the resume already: no news
        QCOMPARE(jumped.count(), 1);
        QCOMPARE(jumped.at(0).at(0).toString(), QString("resumed"));
        QTRY_COMPARE(resync.count(), 1);
        QCOMPARE(resync.at(0).at(0).toString(), QString("resumed"));
        QTest::qWait(events.settle() + 100);
        QCOMPARE(jumped.count(), 1);
        QCOMPARE(resync.count(), 1);
        // The clock set: told every time, no resync.
        events.simulateNative(kTimeChange, 0);
        QCOMPARE(jumped.count(), 2);
        QCOMPARE(jumped.at(1).at(0).toString(), QString("time changed"));
        QTest::qWait(events.settle() + 100);
        QCOMPARE(resync.count(), 1);
    }

    // After waking the watchdog lets a slow shell be for a while; the grace
    // ends by itself and is never shortened by a shorter one.
    void watchdogGraceAfterWaking()
    {
        QJSEngine engine;
        Watchdog dog(&engine, 200);
        QVERIFY(!dog.inGrace());
        dog.graceFor(600);
        QVERIFY(dog.inGrace());
        dog.graceFor(10); // shorter: the longer one stays
        QTest::qWait(100);
        QVERIFY(dog.inGrace());
        QTRY_VERIFY_WITH_TIMEOUT(!dog.inGrace(), TestTime::ms(3000));
        // A busy GUI thread during the grace is not stopped: nothing to
        // interrupt, no interruption counted.
        QTest::qWait(50); // the watchdog's thread runs (armed after the event loop)
        dog.graceFor(1500);
        const QDeadlineTimer busy(700);
        while (!busy.hasExpired()) {
        } // the GUI thread does not answer for 700 ms, over the 200 ms limit
        QCOMPARE(dog.interruptions(), 0);
    }

    // Whether the next start draws in software: a failure under ten
    // minutes old, or one "later" than now (the clock set back).
    void softwareDue()
    {
        const qint64 now = 1000000000;
        QVERIFY(!GraphicsRecovery::softwareDue({}, now));
        QVERIFY(GraphicsRecovery::softwareDue({now - 1000}, now));
        QVERIFY(GraphicsRecovery::softwareDue({now - GraphicsRecovery::kWindowMs}, now));
        QVERIFY(!GraphicsRecovery::softwareDue({now - GraphicsRecovery::kWindowMs - 1}, now));
        QVERIFY(GraphicsRecovery::softwareDue({now - 3600000, now + 5000}, now));
    }

    // Failures are kept in the state folder (at most ten), forgotten after
    // a first frame on the GPU; a kept one makes the next start draw in
    // software. What a failure ends with: a restart on the GPU, a crash in
    // software (the guard's crash rules, no loop of restarts).
    void failuresAreKept()
    {
        GraphicsRecovery::forget();
        QVERIFY(GraphicsRecovery::failures().isEmpty());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < 12; ++i)
            GraphicsRecovery::recordFailure(now - (12 - i) * 1000);
        const QList<qint64> kept = GraphicsRecovery::failures();
        QCOMPARE(kept.size(), 10);
        QCOMPARE(kept.last(), now - 1000);
        QVERIFY(QFile::exists(QDir(ShellState::dir()).absoluteFilePath("graphics-failures.json")));

        // What the shell chose, not what Qt reports: Qt 6.8's graphicsApi()
        // names the GPU backend underneath even in software (VM run 15).
        auto onTheGpu = [] {
            GraphicsRecovery::setSoftware(false);
            QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
        };
        onTheGpu();
        QVERIFY(!GraphicsRecovery::inSoftware());
        QCOMPARE(GraphicsRecovery::failed("no device", false), ShellState::kExitRestart);
        QVERIFY(GraphicsRecovery::chooseBackend());
        QVERIFY(GraphicsRecovery::inSoftware());
        QVERIFY(!GraphicsRecovery::chooseBackend()); // chosen already
        QCOMPARE(GraphicsRecovery::failed("no device", false), 1);
        // A first frame in software forgets nothing; on the GPU it does.
        GraphicsRecovery::firstFrameDrawn();
        QCOMPARE(GraphicsRecovery::failures().size(), 10);
        onTheGpu();
        GraphicsRecovery::firstFrameDrawn();
        QVERIFY(GraphicsRecovery::failures().isEmpty());
        QVERIFY(!GraphicsRecovery::chooseBackend());
        QVERIFY(!GraphicsRecovery::inSoftware());
        GraphicsRecovery::setSoftware(true); // the rest of the test offscreen in software
    }

    // Every Qt Quick window is listened to as its native window is made,
    // one made after watch() too - so Qt shows no message box of its own.
    void everyWindowIsListenedTo()
    {
        GraphicsRecovery::watch(qGuiApp);
        QQuickWindow later;
        QVERIFY(!later.property("_ushellnt_graphicsWatched").toBool());
        later.create();
        QVERIFY(later.property("_ushellnt_graphicsWatched").toBool());
        // Asked twice: listened to once.
        GraphicsRecovery::watch(&later);
        GraphicsRecovery::watch(qGuiApp);
        QVERIFY(later.property("_ushellnt_graphicsWatched").toBool());
    }
};

QTEST_MAIN(TestSystemEvents)
#include "tst_systemevents.moc"
