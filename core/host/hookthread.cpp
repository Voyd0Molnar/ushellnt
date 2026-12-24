// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "hookthread.h"

#include <QLoggingCategory>

#include <memory>

Q_LOGGING_CATEGORY(lcHookThread, "ushellnt.hookthread")

#ifdef Q_OS_WIN

namespace {
constexpr UINT kRehook = WM_APP + 0x31;
}

HookThread::HookThread(Proc proc, const char *what) : m_proc(proc), m_what(what) {}

HookThread::~HookThread()
{
    stop();
}

bool HookThread::running() const
{
    return m_thread.joinable() && m_looping.load();
}

bool HookThread::start()
{
    if (running())
        return true;
    if (m_thread.joinable()) // an earlier start whose hook could not be set: that thread has ended
        m_thread.join();
    // Shared: whichever of the two lets go last closes it (the thread may
    // still set it after the wait below ran out).
    const std::shared_ptr<void> ready(CreateEventW(nullptr, TRUE, FALSE, nullptr), [](void *h) {
        if (h)
            CloseHandle(h);
    });
    if (!ready.get())
        return false;
    m_hooked = false;
    m_looping = false;
    m_thread = std::thread([this, ready] { run(ready.get()); });
    // The thread's id now, not from the thread: stop() must reach it even
    // when the wait below runs out.
    m_threadId = GetThreadId(static_cast<HANDLE>(m_thread.native_handle()));
    const bool inTime = WaitForSingleObject(ready.get(), 5000) == WAIT_OBJECT_0;
    if (!inTime)
        qCWarning(lcHookThread, "%s: the hook's thread did not start in 5 s", m_what);
    return m_proc ? m_hooked.load() : m_looping.load();
}

void HookThread::run(void *readyEvent)
{
    HANDLE ready = static_cast<HANDLE>(readyEvent);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // makes the queue: posts reach it from now on
    HHOOK hook = nullptr;
    const auto set = [&] {
        if (!m_proc)
            return true;
        hook = SetWindowsHookExW(WH_KEYBOARD_LL, m_proc, GetModuleHandleW(nullptr), 0);
        m_hooked = hook != nullptr;
        if (hook)
            ++m_hooks;
        return hook != nullptr;
    };
    const auto unset = [&] {
        if (hook)
            UnhookWindowsHookEx(hook);
        hook = nullptr;
        m_hooked = false;
    };
    if (!m_proc)
        ++m_hooks; // tests: the loop counts as set
    if (!set()) {
        const DWORD error = GetLastError();
        SetEvent(ready);
        qCWarning(lcHookThread, "%s: SetWindowsHookEx failed (%lu)", m_what, error);
        return;
    }
    m_looping = true;
    SetEvent(ready);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kRehook && msg.hwnd == nullptr) {
            unset();
            if (!m_proc)
                ++m_hooks;
            else if (!set())
                qCWarning(lcHookThread, "%s: the hook could not be set again (%lu)", m_what, GetLastError());
            else
                qCInfo(lcHookThread, "%s: hook set again", m_what);
        }
    }
    unset();
    m_looping = false;
}

void HookThread::stop()
{
    if (!m_thread.joinable())
        return;
    const HANDLE handle = static_cast<HANDLE>(m_thread.native_handle());
    // The thread made its queue before it said it was ready; if start()'s
    // wait ran out it may not have yet: try for a while, as long as it runs.
    for (int i = 0; i < 200; ++i) {
        if (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0)
            break; // ended already (the hook could not be set)
        if (PostThreadMessageW(m_threadId.load(), WM_QUIT, 0, 0))
            break;
        Sleep(10);
    }
    m_thread.join();
    m_hooked = false;
    m_looping = false;
}

void HookThread::rehook()
{
    if (running())
        PostThreadMessageW(m_threadId.load(), kRehook, 0, 0);
}

#else

HookThread::HookThread(Proc proc, const char *what) : m_proc(proc), m_what(what) {}
HookThread::~HookThread() = default;
bool HookThread::running() const { return false; }
bool HookThread::start() { return false; }
void HookThread::run(void *) {}
void HookThread::stop() {}
void HookThread::rehook() {}

#endif
