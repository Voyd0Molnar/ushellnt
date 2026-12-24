// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The tray's stand-in taskbar passes messages on the way they came
// (plugins/ushellnt.win.tray/passon.h): sent on when they were posted, they
// brought a starting Explorer down. Two windows of the test's own.

#include "testtime.h"

#include <QList>
#include <QTest>

#include <atomic>
#include <thread>

#include "passon.h" // <windows.h>, after Qt

namespace {

struct Heard
{
    UINT message;
    WPARAM w;
    LPARAM l;
    DWORD how;
};
QList<Heard> g_heard; // on the main thread, like the window that hears
std::atomic<HWND> g_target{nullptr};

LRESULT CALLBACK targetProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if ((m >= WM_USER && m < 0x8000) || m == WM_COPYDATA) {
        g_heard.append({m, w, l, InSendMessageEx(nullptr)});
        return 42;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK standInProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if ((m >= WM_USER && m < 0x8000) || m == WM_COPYDATA)
        return TrayPassOn::passOn(g_target, m, w, l);
    return DefWindowProcW(h, m, w, l);
}

HWND makeWindow(const wchar_t *name, WNDPROC proc)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = name;
    RegisterClassW(&wc);
    return CreateWindowExW(0, name, L"", WS_POPUP, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
}

} // namespace

class TestTrayPassOn : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        g_target = makeWindow(L"tst.passon.target", targetProc);
        QVERIFY(g_target);
        // The stand-in lives on a thread of its own, as in the provider's process.
        m_thread = std::thread([this] {
            m_standIn = makeWindow(L"tst.passon.standin", standInProc);
            m_threadId = GetCurrentThreadId();
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
                DispatchMessageW(&msg);
            DestroyWindow(m_standIn);
        });
        QTRY_VERIFY(m_standIn.load() && m_threadId.load());
    }
    void cleanupTestCase()
    {
        PostThreadMessageW(m_threadId, WM_QUIT, 0, 0);
        m_thread.join();
        DestroyWindow(g_target);
    }
    void init() { g_heard.clear(); }

    void postedStaysPosted()
    {
        QVERIFY(PostMessageW(m_standIn, WM_USER + 445, 7, 9));
        QTRY_COMPARE(g_heard.size(), 1);
        QCOMPARE(g_heard.first().message, UINT(WM_USER + 445));
        QCOMPARE(g_heard.first().w, WPARAM(7));
        QCOMPARE(g_heard.first().l, LPARAM(9));
        QCOMPARE(g_heard.first().how, DWORD(ISMEX_NOSEND)); // free to call others
    }

    void sentIsAnswered()
    {
        // The target answers on this thread while the call waits.
        std::atomic<LRESULT> answer{0};
        std::thread sender([&] { answer = SendMessageW(m_standIn, WM_USER + 3, 1, 2); });
        QTRY_COMPARE(answer.load(), LRESULT(42));
        sender.join();
        QCOMPARE(g_heard.size(), 1);
        QVERIFY(g_heard.first().how & ISMEX_SEND);
    }

    void notifiedStaysNotified()
    {
        QVERIFY(SendNotifyMessageW(m_standIn, WM_USER + 4, 5, 6));
        QTRY_COMPARE(g_heard.size(), 1);
        QCOMPARE(g_heard.first().l, LPARAM(6));
        QVERIFY(g_heard.first().how & ISMEX_NOTIFY);
    }

    void dataIsSentAndAnswered()
    {
        std::atomic<LRESULT> answer{0};
        std::thread sender([&] {
            char bytes[8] = {};
            COPYDATASTRUCT data{1, sizeof bytes, bytes};
            answer = SendMessageW(m_standIn, WM_COPYDATA, 0, LPARAM(&data));
        });
        QTRY_COMPARE(answer.load(), LRESULT(42));
        sender.join();
        QCOMPARE(g_heard.size(), 1);
        QCOMPARE(g_heard.first().message, UINT(WM_COPYDATA));
    }

private:
    std::thread m_thread;
    std::atomic<HWND> m_standIn{nullptr};
    std::atomic<DWORD> m_threadId{0};
};

QTEST_GUILESS_MAIN(TestTrayPassOn)
#include "tst_traypasson.moc"
