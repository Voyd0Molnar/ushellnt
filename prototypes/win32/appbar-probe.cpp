// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: one AppBar per monitor.
//
// Registers a bar on the top (or bottom) edge of every monitor, keeps it
// there through DPI changes, display changes, Explorer restarts, sleep and
// fullscreen apps, and can hide the Windows taskbar while it runs.
//
//   appbar-probe [--bottom] [--hide-taskbar] [--autohide] [--crash-after <s>]
//   appbar-probe --restore
//
//   --restore        only show the taskbar again and undo --autohide, then quit
//   --hide-taskbar   hide Shell_TrayWnd / Shell_SecondaryTrayWnd while running
//   --autohide       also switch the taskbar to auto-hide, so it gives back
//                    its work area (the original state is restored on exit)
//   --crash-after    crash on purpose after <s> seconds (run under guard.exe)
//
// Ctrl+C in the console quits cleanly (exit code 0).

#include "common.h"

using namespace proto;

namespace {

const UINT WM_APPBAR_NOTIFY = WM_APP + 1;
const UINT_PTR TIMER_TASKBAR_WATCH = 1;
const UINT_PTR TIMER_REBUILD = 2;
const UINT_PTR TIMER_CRASH = 3;
const UINT_PTR TIMER_AFTER_RESUME = 4;

UINT g_msgTaskbarCreated = 0;
UINT g_edge = ABE_TOP;
bool g_hideTaskbar = false;
bool g_autohide = false;
HWND g_control = nullptr;

struct Bar {
    HWND hwnd = nullptr;
    HMONITOR monitor = nullptr;
    RECT monitorRect{};
    UINT dpi = 96;
    bool hiddenForFullscreen = false;
};

Bar g_bars[16];
int g_barCount = 0;

Bar *barOf(HWND h)
{
    for (int i = 0; i < g_barCount; ++i)
        if (g_bars[i].hwnd == h)
            return &g_bars[i];
    return nullptr;
}

int thickness(UINT dpi) { return MulDiv(40, (int)dpi, 96); }

void place(Bar &b)
{
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = b.hwnd;
    a.uEdge = g_edge;
    a.rc = b.monitorRect;
    const int t = thickness(b.dpi);
    if (g_edge == ABE_TOP)
        a.rc.bottom = a.rc.top + t;
    else
        a.rc.top = a.rc.bottom - t;
    SHAppBarMessage(ABM_QUERYPOS, &a);
    // QUERYPOS may move the rectangle away from other bars; keep our thickness.
    if (g_edge == ABE_TOP)
        a.rc.bottom = a.rc.top + t;
    else
        a.rc.top = a.rc.bottom - t;
    SHAppBarMessage(ABM_SETPOS, &a);
    SetWindowPos(b.hwnd, HWND_TOPMOST, a.rc.left, a.rc.top, a.rc.right - a.rc.left,
                 a.rc.bottom - a.rc.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    log(L"bar %p placed at (%ld,%ld)-(%ld,%ld), dpi %u, %d px thick", b.hwnd, a.rc.left, a.rc.top,
        a.rc.right, a.rc.bottom, b.dpi, t);
}

BOOL CALLBACK addBarForMonitor(HMONITOR m, HDC, LPRECT rc, LPARAM)
{
    if (g_barCount >= 16)
        return FALSE;
    Bar &b = g_bars[g_barCount++];
    b = Bar{};
    b.monitor = m;
    b.monitorRect = *rc;
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy);
    b.dpi = dx;
    b.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                             L"uShellNT.AppBarProbe", L"uShellNT AppBar probe", WS_POPUP, rc->left,
                             rc->top, rc->right - rc->left, thickness(b.dpi), nullptr, nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = b.hwnd;
    a.uCallbackMessage = WM_APPBAR_NOTIFY;
    const UINT_PTR ok = SHAppBarMessage(ABM_NEW, &a);
    log(L"ABM_NEW for the monitor at (%ld,%ld): %ls", rc->left, rc->top, ok ? L"ok" : L"FAILED");
    place(b);
    return TRUE;
}

void buildBars() { EnumDisplayMonitors(nullptr, nullptr, addBarForMonitor, 0); }

void removeBars()
{
    for (int i = 0; i < g_barCount; ++i) {
        APPBARDATA a{};
        a.cbSize = sizeof a;
        a.hWnd = g_bars[i].hwnd;
        SHAppBarMessage(ABM_REMOVE, &a);
        DestroyWindow(g_bars[i].hwnd);
    }
    g_barCount = 0;
}

void hideTaskbar()
{
    if (g_autohide) {
        const LPARAM state = taskbarGetState();
        if (!(state & ABS_AUTOHIDE)) {
            taskbarSaveState(state);
            taskbarSetState(state | ABS_AUTOHIDE);
            log(L"taskbar switched to auto-hide (state was %ld)", (long)state);
        }
    }
    taskbarShow(false);
    log(L"taskbar hidden");
}

void paintBar(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(22, 24, 30));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    const UINT dpi = GetDpiForWindow(h);
    HFONT font = CreateFontW(-MulDiv(10, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(235, 235, 240));

    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    wchar_t text[256];
    _snwprintf(text, 255,
               L"  uShellNT AppBar probe  |  %ls  |  dpi %u (%u%%)  |  %ld x %ld px  |  Ctrl+C in "
               L"the console quits",
               mi.szDevice, dpi, dpi * 100 / 96, rc.right, rc.bottom);
    text[255] = 0;
    DrawTextW(dc, text, -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);

    SelectObject(dc, old);
    DeleteObject(font);
    EndPaint(h, &ps);
}

LRESULT CALLBACK barProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    Bar *b = barOf(h);
    switch (m) {
    case WM_APPBAR_NOTIFY:
        if (!b)
            return 0;
        switch (w) {
        case ABN_POSCHANGED:
            log(L"ABN_POSCHANGED on bar %p", h);
            if (!b->hiddenForFullscreen)
                place(*b);
            return 0;
        case ABN_FULLSCREENAPP: {
            HWND fg = GetForegroundWindow();
            HMONITOR fgMonitor = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) : nullptr;
            log(L"ABN_FULLSCREENAPP %ls on bar %p; the foreground window is %ls monitor", l ? L"opened" : L"closed",
                h, fgMonitor == b->monitor ? L"on this" : L"on another");
            if (l && fgMonitor == b->monitor) {
                b->hiddenForFullscreen = true;
                ShowWindow(h, SW_HIDE);
            } else if (!l && b->hiddenForFullscreen) {
                b->hiddenForFullscreen = false;
                place(*b);
            }
            return 0;
        }
        case ABN_STATECHANGE:
            log(L"ABN_STATECHANGE (taskbar state is now %ld)", (long)taskbarGetState());
            return 0;
        case ABN_WINDOWARRANGE:
            log(L"ABN_WINDOWARRANGE %ls", l ? L"begins" : L"ends");
            return 0;
        }
        return 0;
    case WM_ACTIVATE: {
        APPBARDATA a{};
        a.cbSize = sizeof a;
        a.hWnd = h;
        SHAppBarMessage(ABM_ACTIVATE, &a);
        break;
    }
    case WM_WINDOWPOSCHANGED: {
        APPBARDATA a{};
        a.cbSize = sizeof a;
        a.hWnd = h;
        SHAppBarMessage(ABM_WINDOWPOSCHANGED, &a);
        break;
    }
    case WM_DPICHANGED:
        if (b) {
            log(L"WM_DPICHANGED on bar %p: %u -> %u", h, b->dpi, (UINT)HIWORD(w));
            b->dpi = HIWORD(w);
            place(*b);
        }
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_PAINT:
        paintBar(h);
        return 0;
    case WM_CLOSE:
        // taskkill (without /f) sends WM_CLOSE. Destroying the bar without
        // ABM_REMOVE left its space reserved until the next AppBar message
        // (seen 2026-11-28), so quit the normal way, which removes the bars.
        log(L"WM_CLOSE on bar %p: quitting", h);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// A hidden top-level window for the broadcasts the bars should not handle
// once per bar: TaskbarCreated, display changes, power, timers.
LRESULT CALLBACK controlProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == g_msgTaskbarCreated && g_msgTaskbarCreated) {
        log(L"TaskbarCreated: Explorer (re)started its taskbar, registering the bars again");
        removeBars();
        buildBars();
        if (g_hideTaskbar)
            hideTaskbar();
        logMonitors(L"after TaskbarCreated");
        return 0;
    }
    switch (m) {
    case WM_DISPLAYCHANGE:
        log(L"WM_DISPLAYCHANGE: %u x %u", (UINT)LOWORD(l), (UINT)HIWORD(l));
        SetTimer(h, TIMER_REBUILD, 500, nullptr); // several arrive in a row
        return 0;
    case WM_SETTINGCHANGE:
        if (w == SPI_SETWORKAREA)
            log(L"WM_SETTINGCHANGE: work area changed");
        return 0;
    case WM_POWERBROADCAST:
        if (w == PBT_APMSUSPEND)
            log(L"going to sleep");
        else if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) {
            log(L"resumed from sleep (event %u)", (UINT)w);
            SetTimer(h, TIMER_AFTER_RESUME, 2000, nullptr);
        }
        return TRUE;
    case WM_TIMER:
        switch (w) {
        case TIMER_TASKBAR_WATCH:
            if (HWND t = FindWindowW(L"Shell_TrayWnd", nullptr)) {
                if (IsWindowVisible(t)) {
                    log(L"the taskbar became visible again on its own - hiding it");
                    taskbarShow(false);
                }
            }
            return 0;
        case TIMER_REBUILD:
            KillTimer(h, TIMER_REBUILD);
            removeBars();
            buildBars();
            logMonitors(L"after the display change");
            return 0;
        case TIMER_CRASH:
            log(L"--crash-after: crashing on purpose now");
            *(volatile int *)nullptr = 1;
            return 0;
        case TIMER_AFTER_RESUME:
            KillTimer(h, TIMER_AFTER_RESUME);
            logMonitors(L"2 s after resume");
            for (int i = 0; i < g_barCount; ++i) {
                RECT r;
                GetWindowRect(g_bars[i].hwnd, &r);
                log(L"  bar %p at (%ld,%ld)-(%ld,%ld), visible %d", g_bars[i].hwnd, r.left, r.top,
                    r.right, r.bottom, IsWindowVisible(g_bars[i].hwnd));
            }
            return 0;
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

extern "C" int wmain(int, wchar_t **)
{
    noCrashDialogs();
    dpiAware();
    logOpen(L"appbar-probe");
    quitOnCtrlC();

    Args args;
    if (args.has(L"--restore")) { // the way back if anything went wrong
        taskbarRestore();
        log(L"taskbar shown and its saved state restored");
        return 0;
    }
    g_edge = args.has(L"--bottom") ? ABE_BOTTOM : ABE_TOP;
    g_hideTaskbar = args.has(L"--hide-taskbar");
    g_autohide = args.has(L"--autohide");
    const int crashAfter = args.number(L"--crash-after", 0);
    log(L"appbar-probe: edge %ls, hide taskbar %ls, auto-hide trick %ls, crash after %d s",
        g_edge == ABE_TOP ? L"top" : L"bottom", g_hideTaskbar ? L"yes" : L"no",
        g_autohide ? L"yes" : L"no", crashAfter);
    logMonitors(L"at start");

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW bar{};
    bar.lpfnWndProc = barProc;
    bar.hInstance = inst;
    bar.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bar.lpszClassName = L"uShellNT.AppBarProbe";
    RegisterClassW(&bar);
    WNDCLASSW ctl{};
    ctl.lpfnWndProc = controlProc;
    ctl.hInstance = inst;
    ctl.lpszClassName = L"uShellNT.AppBarProbeControl";
    RegisterClassW(&ctl);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_control = CreateWindowExW(WS_EX_TOOLWINDOW, ctl.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0,
                                nullptr, nullptr, inst, nullptr);
    // Explorer may run elevated relative to us in odd setups: let its broadcast in.
    ChangeWindowMessageFilterEx(g_control, g_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);

    buildBars();
    if (g_hideTaskbar) {
        hideTaskbar();
        SetTimer(g_control, TIMER_TASKBAR_WATCH, 1000, nullptr);
    }
    logMonitors(L"with the bars registered");
    if (crashAfter > 0)
        SetTimer(g_control, TIMER_CRASH, (UINT)crashAfter * 1000, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    log(L"quitting: removing the bars");
    removeBars();
    if (g_hideTaskbar)
        taskbarRestore();
    Sleep(500);
    logMonitors(L"after quitting");
    return 0;
}
