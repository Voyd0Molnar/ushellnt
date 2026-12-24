// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Shared helpers for the throw-away Win32 prototypes (roadmap stage 0.0).
// Plain Win32, no C++ standard library, so it builds with MSVC or MinGW.
#pragma once

#ifndef UNICODE
#  define UNICODE
#endif
#ifndef _UNICODE
#  define _UNICODE
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace proto {

// ---------------------------------------------------------------- logging
// Every line goes to the console and to <exe folder>\<name>.log (UTF-8).

inline HANDLE g_log = INVALID_HANDLE_VALUE;

inline void exeFolder(wchar_t *out, DWORD cap)
{
    DWORD n = GetModuleFileNameW(nullptr, out, cap);
    while (n > 0 && out[n - 1] != L'\\')
        --n;
    out[n] = 0;
}

inline void logOpen(const wchar_t *name)
{
    wchar_t path[MAX_PATH];
    exeFolder(path, MAX_PATH);
    lstrcatW(path, name);
    lstrcatW(path, L".log");
    g_log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
}

inline void log(const wchar_t *fmt, ...)
{
    wchar_t msg[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(msg, 2047, fmt, ap);
    va_end(ap);
    msg[2047] = 0;

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t line[2200];
    _snwprintf(line, 2199, L"%02u:%02u:%02u.%03u %ls\r\n", t.wHour, t.wMinute, t.wSecond,
               t.wMilliseconds, msg);
    line[2199] = 0;
    const int n = lstrlenW(line);

    DWORD written = 0;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE)
        WriteConsoleW(out, line, (DWORD)n, &written, nullptr);
    if (g_log != INVALID_HANDLE_VALUE) {
        char utf8[6800];
        const int b = WideCharToMultiByte(CP_UTF8, 0, line, n, utf8, sizeof utf8, nullptr, nullptr);
        WriteFile(g_log, utf8, (DWORD)b, &written, nullptr);
    }
}

// ------------------------------------------------------------- arguments

struct Args {
    int argc = 0;
    wchar_t **argv = nullptr;
    Args() { argv = CommandLineToArgvW(GetCommandLineW(), &argc); }
    ~Args() { LocalFree(argv); }
    bool has(const wchar_t *name) const
    {
        for (int i = 1; i < argc; ++i)
            if (lstrcmpiW(argv[i], name) == 0)
                return true;
        return false;
    }
    const wchar_t *value(const wchar_t *name) const
    {
        for (int i = 1; i + 1 < argc; ++i)
            if (lstrcmpiW(argv[i], name) == 0)
                return argv[i + 1];
        return nullptr;
    }
    int number(const wchar_t *name, int fallback) const
    {
        const wchar_t *v = value(name);
        return v ? _wtoi(v) : fallback;
    }
};

// ---------------------------------------------------- process behaviour

inline void dpiAware()
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

// No "program stopped working" dialog: a crash must end the process at once
// so the guard sees it.
inline void noCrashDialogs()
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
}

inline DWORD g_mainThread = 0;

inline BOOL WINAPI quitHandler(DWORD type)
{
    PostThreadMessageW(g_mainThread, WM_QUIT, 0, 0);
    if (type == CTRL_CLOSE_EVENT)
        Sleep(3000); // closing the console kills us after the handler returns
    return TRUE;
}

// Ctrl+C or closing the console ends the message loop, so cleanup runs.
inline void quitOnCtrlC()
{
    g_mainThread = GetCurrentThreadId();
    SetConsoleCtrlHandler(quitHandler, TRUE);
}

inline void exeOfPid(DWORD pid, wchar_t *out, DWORD cap)
{
    out[0] = 0;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return;
    DWORD n = cap;
    if (!QueryFullProcessImageNameW(p, 0, out, &n))
        out[0] = 0;
    CloseHandle(p);
}

inline const wchar_t *baseName(const wchar_t *path)
{
    const wchar_t *s = wcsrchr(path, L'\\');
    return s ? s + 1 : path;
}

// --------------------------------------------------------------- monitors

inline BOOL CALLBACK logMonitorCb(HMONITOR m, HDC, LPRECT, LPARAM)
{
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(m, &mi);
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy);
    log(L"  %ls dpi %u (%u%%) monitor (%ld,%ld)-(%ld,%ld) work area (%ld,%ld)-(%ld,%ld)%ls",
        mi.szDevice, dx, dx * 100 / 96, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right,
        mi.rcMonitor.bottom, mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom,
        (mi.dwFlags & MONITORINFOF_PRIMARY) ? L" primary" : L"");
    return TRUE;
}

inline void logMonitors(const wchar_t *when)
{
    log(L"monitors (%ls):", when);
    EnumDisplayMonitors(nullptr, nullptr, logMonitorCb, 0);
}

// ----------------------------------------------------- the Windows taskbar
// The state the prototypes change is written to %TEMP% first, so the guard
// can undo it even after a crash.

inline void taskbarStateFile(wchar_t *out)
{
    GetTempPathW(MAX_PATH, out);
    lstrcatW(out, L"ushellnt-proto-taskbar.txt");
}

inline void taskbarShow(bool show)
{
    const int cmd = show ? SW_SHOWNA : SW_HIDE;
    if (HWND t = FindWindowW(L"Shell_TrayWnd", nullptr))
        ShowWindowAsync(t, cmd);
    HWND s = nullptr;
    while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)))
        ShowWindowAsync(s, cmd);
}

inline LPARAM taskbarGetState()
{
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    return (LPARAM)SHAppBarMessage(ABM_GETSTATE, &a);
}

inline void taskbarSetState(LPARAM state)
{
    APPBARDATA a{};
    a.cbSize = sizeof a;
    a.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    a.lParam = state;
    SHAppBarMessage(ABM_SETSTATE, &a);
}

// Saves the original state once; later calls keep the first one.
inline void taskbarSaveState(LPARAM state)
{
    wchar_t path[MAX_PATH];
    taskbarStateFile(path);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return;
    char text[32];
    const int n = _snprintf(text, sizeof text, "%ld", (long)state);
    DWORD written = 0;
    WriteFile(f, text, (DWORD)n, &written, nullptr);
    CloseHandle(f);
}

// Shows every taskbar again and puts back the saved auto-hide state.
inline void taskbarRestore()
{
    wchar_t path[MAX_PATH];
    taskbarStateFile(path);
    HANDLE f = CreateFileW(path, GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        char text[32] = {};
        DWORD read = 0;
        ReadFile(f, text, sizeof text - 1, &read, nullptr);
        CloseHandle(f);
        const LPARAM state = (LPARAM)atol(text);
        taskbarSetState(state);
        DeleteFileW(path);
        log(L"taskbar auto-hide state restored to %ld", (long)state);
    }
    taskbarShow(true);
}

// ------------------------------------------------------- app windows list
// The windows a taskbar would show: visible, unowned, not tool windows,
// with a title, not cloaked (other virtual desktops, suspended UWP apps).

struct AppWindow {
    HWND hwnd;
    DWORD pid;
    wchar_t title[160];
    wchar_t exe[MAX_PATH];
};

struct AppWindowList {
    AppWindow *items;
    int cap;
    int count;
};

inline BOOL CALLBACK appWindowCb(HWND h, LPARAM l)
{
    auto *list = reinterpret_cast<AppWindowList *>(l);
    if (list->count >= list->cap)
        return FALSE;
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER))
        return TRUE;
    if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return TRUE;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked)
        return TRUE;
    AppWindow &w = list->items[list->count];
    if (GetWindowTextW(h, w.title, 160) <= 0)
        return TRUE;
    w.hwnd = h;
    GetWindowThreadProcessId(h, &w.pid);
    exeOfPid(w.pid, w.exe, MAX_PATH);
    ++list->count;
    return TRUE;
}

inline int listAppWindows(AppWindow *out, int cap)
{
    AppWindowList list{out, cap, 0};
    EnumWindows(appWindowCb, reinterpret_cast<LPARAM>(&list));
    return list.count;
}

} // namespace proto
