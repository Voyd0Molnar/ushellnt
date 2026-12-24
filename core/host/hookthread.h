// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QtGlobal>

#include <atomic>
#include <thread>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

// A low-level keyboard hook (WH_KEYBOARD_LL) on a thread of its own, with
// the message loop Windows calls the hook from.
//
// Not on the interface's thread: every key press in the system waits for
// the hook to answer, and Windows skips a hook that answers later than
// LowLevelHooksTimeout - and after a few late answers removes it without
// telling anyone (the Win keys went back to Explorer, a kiosk's Windows key
// worked again). A thread that only runs the hook answers at once even
// while the bars load, a plugin's script runs long or the watchdog waits.
//
// The hook procedure runs on that thread: it reads only atomics and the
// key, and hands anything else to the interface's thread with a queued
// call. CallNextHookEx's first argument is ignored by Windows: pass nullptr.
//
// rehook() takes the hook off and sets it again on its thread. A removed
// hook cannot be noticed (nothing says so), so the host does it at the
// moments one is most often lost: back from sleep, unlocked, a session
// connected again (systemevents).
class HookThread
{
public:
#ifdef Q_OS_WIN
    using Proc = LRESULT(CALLBACK *)(int, WPARAM, LPARAM);
#else
    using Proc = void *;
#endif

    // `proc` may be null (tests): the thread and its loop run, no hook is set.
    explicit HookThread(Proc proc, const char *what);
    ~HookThread(); // stop()
    HookThread(const HookThread &) = delete;
    HookThread &operator=(const HookThread &) = delete;

    // Starts the thread and waits (up to 5 s) until the hook is set. False
    // when it could not be set (the thread has ended then). Again while it
    // runs: true, nothing changes.
    bool start();
    // Takes the hook off, ends the thread and waits for it. The loop always
    // gets the request: the thread made its queue before start() returned.
    void stop();
    // Off and on again, on the hook's thread; nothing when it does not run.
    void rehook();

    bool running() const; // the thread runs its loop
    bool hooked() const { return m_hooked.load(); }
    int hooks() const { return m_hooks.load(); } // times set (tests: rehook)

private:
    void run(void *ready);

    Proc m_proc;
    const char *m_what;
    std::thread m_thread;
    std::atomic<unsigned long> m_threadId{0};
    std::atomic<bool> m_hooked{false};
    std::atomic<bool> m_looping{false};
    std::atomic<int> m_hooks{0};
};
