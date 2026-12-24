// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: Win+1…Win+0 for the dock's pinned apps.
//
// Explorer's taskbar uses Win+1…0 itself. Questions:
//   1. Can another process register them (RegisterHotKey) while Explorer
//      runs? With the taskbar hidden?
//   2. If not, can a low-level keyboard hook take them, so Explorer never
//      sees the digit — and does the Start menu then open on the Win key's
//      release (Win down + Win up with nothing between)?
//   3. Does the process that got the hotkey (WM_HOTKEY or the hook) have the
//      right to bring another app's window to the front? (Then it can also
//      pass that right on to a provider with AllowSetForegroundWindow.)
//
// On every Win+digit the probe brings the bottom-most ordinary window to the
// front and logs whether that worked.
//
//   hotkey-probe [--hook-only | --no-hook] [--no-mask] [--trace]
//     --hook-only  do not try RegisterHotKey, use the hook for every digit
//     --no-hook    only RegisterHotKey
//     --no-mask    do not send the dummy key that keeps Start closed
//     --trace      log every key the hook sees

#include "common.h"

using namespace proto;

namespace {

constexpr UINT kHookMsg = WM_APP + 1; // wParam = digit 0…9
constexpr WORD kMaskKey = 0xE8;       // unassigned virtual key

HWND g_window = nullptr;
HHOOK g_hook = nullptr;
bool g_registered[10] = {};
bool g_useHook = true;
bool g_mask = true;
bool g_trace = false;
bool g_lwin = false, g_rwin = false;

int digitOf(DWORD vk)
{
    if (vk >= '0' && vk <= '9')
        return int(vk - '0');
    return -1;
}

// Tells Explorer that something happened between Win down and Win up, so
// the Start menu stays closed.
void sendMaskKey()
{
    INPUT in[2] = {};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = kMaskKey;
    in[1] = in[0];
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

LRESULT CALLBACK hookProc(int code, WPARAM w, LPARAM l)
{
    if (code == HC_ACTION) {
        const auto *k = reinterpret_cast<const KBDLLHOOKSTRUCT *>(l);
        const bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        if (g_trace)
            log(L"key vk=0x%02lx scan=0x%02lx %ls flags=0x%lx", k->vkCode, k->scanCode, down ? L"down" : L"up",
                k->flags);
        if (!(k->flags & LLKHF_INJECTED)) {
            if (k->vkCode == VK_LWIN)
                g_lwin = down;
            else if (k->vkCode == VK_RWIN)
                g_rwin = down;
            const int d = digitOf(k->vkCode);
            if (d >= 0 && (g_lwin || g_rwin) && !g_registered[d]) {
                if (down) {
                    if (g_mask)
                        sendMaskKey();
                    PostMessageW(g_window, kHookMsg, WPARAM(d), 0);
                }
                return 1; // Explorer never sees the digit
            }
        }
    }
    return CallNextHookEx(g_hook, code, w, l);
}

struct Pick {
    HWND found = nullptr;
};

BOOL CALLBACK pickWindow(HWND h, LPARAM l)
{
    if (h == g_window || !IsWindowVisible(h) || GetWindow(h, GW_OWNER))
        return TRUE;
    if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return TRUE;
    BOOL cloaked = FALSE;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked || GetWindowTextLengthW(h) == 0)
        return TRUE;
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    if (!lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"Shell_TrayWnd"))
        return TRUE;
    reinterpret_cast<Pick *>(l)->found = h; // keeps the last = bottom-most
    return TRUE;
}

void activate(int digit, const wchar_t *how)
{
    Pick p;
    EnumWindows(pickWindow, LPARAM(&p));
    if (!p.found) {
        log(L"Win+%d via %ls: no window to bring up", digit, how);
        return;
    }
    wchar_t title[120];
    GetWindowTextW(p.found, title, 120);
    if (IsIconic(p.found))
        ShowWindow(p.found, SW_RESTORE);
    const BOOL ok = SetForegroundWindow(p.found);
    Sleep(150);
    const bool front = GetForegroundWindow() == p.found;
    log(L"Win+%d via %ls: SetForegroundWindow=%d, in front=%ls  [%ls]", digit, how, ok,
        front ? L"YES" : L"no", title);
}

LRESULT CALLBACK windowProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_HOTKEY:
        activate(int(w), L"RegisterHotKey");
        return 0;
    case kHookMsg:
        activate(int(w), L"hook");
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

BOOL WINAPI onCtrlC(DWORD)
{
    PostMessageW(g_window, WM_CLOSE, 0, 0);
    return TRUE;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    bool tryRegister = true;
    for (int i = 1; i < argc; ++i) {
        if (!lstrcmpW(argv[i], L"--hook-only"))
            tryRegister = false;
        else if (!lstrcmpW(argv[i], L"--no-hook"))
            g_useHook = false;
        else if (!lstrcmpW(argv[i], L"--no-mask"))
            g_mask = false;
        else if (!lstrcmpW(argv[i], L"--trace"))
            g_trace = true;
    }
    logOpen(L"hotkey-probe");

    WNDCLASSW wc = {};
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"uShellNT.HotkeyProbe";
    RegisterClassW(&wc);
    // A hidden top-level window, like the real host's message window.
    g_window = CreateWindowExW(0, wc.lpszClassName, L"hotkey-probe", 0, 0, 0, 0, 0, nullptr, nullptr,
                               wc.hInstance, nullptr);

    if (tryRegister) {
        for (int d = 0; d < 10; ++d) {
            g_registered[d] = RegisterHotKey(g_window, d, MOD_WIN | MOD_NOREPEAT, UINT('0' + d));
            log(L"RegisterHotKey Win+%d: %ls (error %lu)", d, g_registered[d] ? L"ok" : L"FAILED",
                g_registered[d] ? 0ul : GetLastError());
        }
    }
    if (g_useHook) {
        g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, GetModuleHandleW(nullptr), 0);
        log(L"keyboard hook: %ls, dummy key against Start: %ls", g_hook ? L"installed" : L"FAILED",
            g_mask ? L"on" : L"off");
    }
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    log(L"taskbar %ls. Press Win+1 … Win+0; Ctrl+C quits.",
        tray && IsWindowVisible(tray) ? L"visible" : L"hidden or missing");
    SetConsoleCtrlHandler(onCtrlC, TRUE);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_hook)
        UnhookWindowsHookEx(g_hook);
    for (int d = 0; d < 10; ++d)
        if (g_registered[d])
            UnregisterHotKey(g_window, d);
    log(L"quit");
    return 0;
}
