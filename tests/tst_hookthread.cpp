// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Ending threads: the host's keyboard-hook thread (core/host/hookthread.h)
// and the providers' worker threads (sdk/include/ushellnt/workerthread.h).
// No hook is ever set here - HookThread runs with no procedure, only its
// thread and message loop, so the user's keys are never touched.

#include "hookthread.h"

#include <ushellnt/workerthread.h>

#include <QAtomicInt>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QTest>
#include <QThread>

class TestHookThread : public QObject
{
    Q_OBJECT

private slots:
    void startStopJoins();
    void stopWithoutStart();
    void startTwice();
    void restartAfterStop();
    void rehookRunsOnTheThread();
    void destructorJoins();

    void workerStopsAnEventLoop();
    void workerStopsAnInterruptibleLoop();
    void workerLeftWhenBusy();
    void workerNeverStarted();
    void workerNull();
};

#ifdef Q_OS_WIN

void TestHookThread::startStopJoins()
{
    HookThread hook(nullptr, "test");
    QVERIFY(hook.start());
    QVERIFY(hook.running());
    QVERIFY(!hook.hooked()); // no procedure: nothing set
    QElapsedTimer t;
    t.start();
    hook.stop();
    QVERIFY(!hook.running());
    QVERIFY2(t.elapsed() < 2000, "stop() must reach a thread waiting in GetMessage at once");
}

void TestHookThread::stopWithoutStart()
{
    HookThread hook(nullptr, "test");
    hook.stop(); // nothing to end: returns
    hook.rehook();
    QVERIFY(!hook.running());
}

void TestHookThread::startTwice()
{
    HookThread hook(nullptr, "test");
    QVERIFY(hook.start());
    QVERIFY(hook.start()); // still the one thread
    QCOMPARE(hook.hooks(), 1);
    hook.stop();
}

void TestHookThread::restartAfterStop()
{
    HookThread hook(nullptr, "test");
    QVERIFY(hook.start());
    hook.stop();
    QVERIFY(hook.start());
    QVERIFY(hook.running());
    hook.stop();
    QVERIFY(!hook.running());
}

void TestHookThread::rehookRunsOnTheThread()
{
    HookThread hook(nullptr, "test");
    QVERIFY(hook.start());
    QCOMPARE(hook.hooks(), 1);
    hook.rehook();
    QTRY_COMPARE_WITH_TIMEOUT(hook.hooks(), 2, 2000);
    hook.rehook();
    QTRY_COMPARE_WITH_TIMEOUT(hook.hooks(), 3, 2000);
    hook.stop();
    hook.rehook(); // ended: nothing
    QCOMPARE(hook.hooks(), 3);
}

void TestHookThread::destructorJoins()
{
    QElapsedTimer t;
    t.start();
    {
        HookThread hook(nullptr, "test");
        QVERIFY(hook.start());
    } // a running std::thread destroyed unjoined would end the process
    QVERIFY(t.elapsed() < 3000);
}

#else

void TestHookThread::startStopJoins() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }
void TestHookThread::stopWithoutStart() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }
void TestHookThread::startTwice() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }
void TestHookThread::restartAfterStop() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }
void TestHookThread::rehookRunsOnTheThread() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }
void TestHookThread::destructorJoins() { QSKIP("Windows only (WH_KEYBOARD_LL)"); }

#endif

void TestHookThread::workerStopsAnEventLoop()
{
    auto *thread = new QThread;
    thread->start();
    QVERIFY(UShellNT::stopWorker(thread, 2000));
    QVERIFY(thread->isFinished());
    delete thread;
}

void TestHookThread::workerStopsAnInterruptibleLoop()
{
    QThread *thread = QThread::create([] {
        while (!QThread::currentThread()->isInterruptionRequested())
            QThread::msleep(5);
    });
    thread->start();
    QVERIFY(UShellNT::stopWorker(thread, 2000));
    delete thread;
}

void TestHookThread::workerLeftWhenBusy()
{
    // A call that does not answer (a driver, a domain controller): the
    // wait runs out, the thread is still running and must not be deleted.
    QSemaphore release;
    QThread *thread = QThread::create([&release] { release.acquire(); });
    thread->start();
    QVERIFY(!UShellNT::stopWorker(thread, 100));
    QVERIFY(thread->isRunning());
    release.release();
    QVERIFY(thread->wait(2000));
    delete thread;
}

void TestHookThread::workerNeverStarted()
{
    auto *thread = new QThread;
    QVERIFY(UShellNT::stopWorker(thread, 100));
    delete thread;
}

void TestHookThread::workerNull()
{
    QVERIFY(UShellNT::stopWorker(nullptr, 100));
}

QTEST_GUILESS_MAIN(TestHookThread)
#include "tst_hookthread.moc"
