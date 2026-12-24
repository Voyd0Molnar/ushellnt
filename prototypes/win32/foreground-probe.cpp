// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: bringing a window to the front from another process.
//
// In µShellNT the click lands in the host (the bar), but the windows/1
// provider that activates windows runs in its own process. Windows only lets
// the process that got the last input set the foreground window. This probe
// starts itself a second time as the "agent" (the provider) and lets you
// compare:
//
//   left click on a row    the agent activates the window, no permission
//   right click on a row   the host calls AllowSetForegroundWindow(agent) first
//   middle click on a row  the host activates the window itself (baseline)
//
// 3 s after start the agent also tries once with no click at all.
// The host window does not take focus (WS_EX_NOACTIVATE), like the real bar;
// --normal-host makes it an ordinary window for comparison.
//
//   foreground-probe [--normal-host]

#include "common.h"

using namespace proto;

namespace {

const wchar_t kAgentClass[] = L"uShellNT.ForegroundAgent";

struct Request {
    unsigned long long hwnd;
};

// ------------------------------------------------------------------ agent

LRESULT CALLBACK agentProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COPYDATA) {
        auto *cds = reinterpret_cast<COPYDATASTRUCT *>(l);
        if (cds->cbData != sizeof(Request))
            return 0;
        Request r;
        memcpy(&r, cds->lpData, sizeof r);
        HWND target = (HWND)(ULONG_PTR)r.hwnd;
        if (IsIconic(target))
            ShowWindow(target, SW_RESTORE);
        const BOOL ok = SetForegroundWindow(target);
        Sleep(150);
        const bool front = GetForegroundWindow() == target;
        return (ok ? 1 : 0) | (front ? 2 : 0);
    }
    if (m == WM_CLOSE) {
        DestroyWindow(h);
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int agentMain()
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = agentProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kAgentClass;
    RegisterClassW(&wc);
    CreateWindowExW(0, kAgentClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        DispatchMessageW(&msg);
    return 0;
}

// ------------------------------------------------------------------- host

HWND g_agent = nullptr;
DWORD g_agentPid = 0;
HANDLE g_agentProcess = nullptr;
AppWindow g_rows[40];
int g_rowCount = 0;
HWND g_host = nullptr;

int rowHeight(UINT dpi) { return MulDiv(26, (int)dpi, 96); }

void refreshRows()
{
    AppWindow all[64];
    const int n = listAppWindows(all, 64);
    g_rowCount = 0;
    for (int i = 0; i < n && g_rowCount < 40; ++i)
        if (all[i].hwnd != g_host)
            g_rows[g_rowCount++] = all[i];
}

LRESULT askAgent(HWND target)
{
    Request r{(unsigned long long)(ULONG_PTR)target};
    COPYDATASTRUCT cds{};
    cds.dwData = 1;
    cds.cbData = sizeof r;
    cds.lpData = &r;
    DWORD_PTR result = 0;
    SendMessageTimeoutW(g_agent, WM_COPYDATA, (WPARAM)g_host, (LPARAM)&cds, SMTO_ABORTIFHUNG, 3000, &result);
    return (LRESULT)result;
}

void report(const wchar_t *how, const AppWindow &row, LRESULT result)
{
    log(L"%ls -> \"%ls\" (%ls): SetForegroundWindow %ls, in front: %ls", how, row.title,
        baseName(row.exe), (result & 1) ? L"TRUE" : L"FALSE", (result & 2) ? L"YES" : L"no");
}

void paintHost(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    const UINT dpi = GetDpiForWindow(h);
    const int rh = rowHeight(dpi);
    HFONT font = CreateFontW(-MulDiv(9, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    RECT client;
    GetClientRect(h, &client);
    RECT header{MulDiv(8, (int)dpi, 96), 0, client.right, rh};
    DrawTextW(dc,
              L"Left: agent, no permission  |  Right: AllowSetForegroundWindow(agent) first  |  "
              L"Middle: host itself",
              -1, &header, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    for (int i = 0; i < g_rowCount; ++i) {
        wchar_t text[400];
        _snwprintf(text, 399, L"%ls   -   %ls%ls", g_rows[i].title, baseName(g_rows[i].exe),
                   IsIconic(g_rows[i].hwnd) ? L"   (minimised)" : L"");
        text[399] = 0;
        RECT r{MulDiv(8, (int)dpi, 96), rh * (i + 1), client.right, rh * (i + 2)};
        DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    SelectObject(dc, old);
    DeleteObject(font);
    EndPaint(h, &ps);
}

LRESULT CALLBACK hostProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        const int rh = rowHeight(GetDpiForWindow(h));
        const int row = (short)HIWORD(l) / rh - 1;
        if (row < 0 || row >= g_rowCount)
            return 0;
        const AppWindow &target = g_rows[row];
        if (m == WM_LBUTTONUP) {
            report(L"agent, no permission", target, askAgent(target.hwnd));
        } else if (m == WM_RBUTTONUP) {
            const BOOL allowed = AllowSetForegroundWindow(g_agentPid);
            log(L"AllowSetForegroundWindow(agent pid %lu): %ls", g_agentPid, allowed ? L"TRUE" : L"FALSE");
            report(L"agent, with permission", target, askAgent(target.hwnd));
        } else {
            if (IsIconic(target.hwnd))
                ShowWindow(target.hwnd, SW_RESTORE);
            const BOOL ok = SetForegroundWindow(target.hwnd);
            Sleep(150);
            report(L"host itself", target, (ok ? 1 : 0) | (GetForegroundWindow() == target.hwnd ? 2 : 0));
        }
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_NOACTIVATE) ? MA_NOACTIVATE : MA_ACTIVATE;
    case WM_TIMER:
        if (w == 1) {
            refreshRows();
            InvalidateRect(h, nullptr, TRUE);
        } else if (w == 2) {
            KillTimer(h, 2);
            if (g_rowCount > 0) {
                report(L"agent, no click at all", g_rows[0], askAgent(g_rows[0].hwnd));
                AllowSetForegroundWindow(g_agentPid);
                report(L"agent, no click, with permission", g_rows[0], askAgent(g_rows[0].hwnd));
            }
        }
        return 0;
    case WM_PAINT:
        paintHost(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int hostMain(const Args &args)
{
    logOpen(L"foreground-probe");
    quitOnCtrlC();

    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    wchar_t command[MAX_PATH + 32];
    _snwprintf(command, MAX_PATH + 31, L"\"%ls\" --agent", self);
    command[MAX_PATH + 31] = 0;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        log(L"cannot start the agent: %lu", GetLastError());
        return 1;
    }
    CloseHandle(pi.hThread);
    g_agentProcess = pi.hProcess;
    g_agentPid = pi.dwProcessId;
    for (int i = 0; i < 50 && !g_agent; ++i) {
        Sleep(100);
        g_agent = FindWindowExW(HWND_MESSAGE, nullptr, kAgentClass, nullptr);
    }
    if (!g_agent) {
        log(L"the agent did not come up");
        TerminateProcess(g_agentProcess, 1);
        return 1;
    }
    log(L"agent pid %lu is up", g_agentPid);

    const bool normal = args.has(L"--normal-host");
    WNDCLASSW wc{};
    wc.lpfnWndProc = hostProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"uShellNT.ForegroundHost";
    RegisterClassW(&wc);
    g_host = CreateWindowExW(normal ? 0 : (WS_EX_NOACTIVATE | WS_EX_TOPMOST), wc.lpszClassName,
                             L"uShellNT foreground probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             CW_USEDEFAULT, CW_USEDEFAULT, 900, 600, nullptr, nullptr, wc.hInstance,
                             nullptr);
    log(L"host window is %ls", normal ? L"an ordinary window" : L"non-activating, like the bar");
    refreshRows();
    SetTimer(g_host, 1, 2000, nullptr);
    SetTimer(g_host, 2, 3000, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    PostMessageW(g_agent, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(g_agentProcess, 2000) != WAIT_OBJECT_0)
        TerminateProcess(g_agentProcess, 0);
    CloseHandle(g_agentProcess);
    return 0;
}

} // namespace

extern "C" int wmain(int, wchar_t **)
{
    dpiAware();
    Args args;
    return args.has(L"--agent") ? agentMain() : hostMain(args);
}
