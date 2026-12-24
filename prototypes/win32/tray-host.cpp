// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: hosting the tray next to Explorer.
//
// Shell_NotifyIcon() sends WM_COPYDATA to the first top-level window of the
// class "Shell_TrayWnd" it finds. This probe creates its own topmost window
// of that class, so apps talk to it first; it records every icon (icon,
// tooltip, callback, version, owner) and forwards every message to
// Explorer's real taskbar, so Explorer keeps working - AppBar messages too.
// Then it broadcasts "TaskbarCreated" so running apps add their icons again.
// This is the approach ManagedShell (Cairo Desktop) uses next to Explorer.
//
// The window lists the icons: left click = a left click on the icon, right
// click = its menu. Watch for: icons that never arrive, elevated apps,
// blinking, tooltips, menus that open in the wrong place or not at all.
//
//   tray-host [--no-broadcast]

#include "common.h"

using namespace proto;

namespace {

// The 32-bit layout shell32 sends in WM_COPYDATA, also on 64-bit Windows:
// handles are truncated to 32 bits (window and icon handles fit).
struct NotifyIconData32 {
    DWORD cbSize;
    DWORD hWnd;
    UINT uID;
    UINT uFlags;
    UINT uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState;
    DWORD dwStateMask;
    WCHAR szInfo[256];
    UINT uVersion; // union with uTimeout
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID guidItem;
    DWORD hBalloonIcon;
};
static_assert(sizeof(NotifyIconData32) == 956, "NOTIFYICONDATA 32-bit layout");

struct ShellTrayData {
    DWORD signature; // 0x34753423
    DWORD message;   // NIM_ADD, NIM_MODIFY, ...
    NotifyIconData32 nid;
};

const DWORD kTraySignature = 0x34753423;

struct Icon {
    bool used;
    DWORD hwnd;
    UINT uid;
    bool hasGuid;
    GUID guid;
    UINT callbackMessage;
    HICON icon;
    WCHAR tip[128];
    UINT version;
    DWORD pid;
    WCHAR exe[MAX_PATH];
    bool hidden;
    ULONGLONG iconChanges[6];
    int iconChangeCount;
    bool blinking;
};

Icon g_icons[128];
HWND g_fake = nullptr;     // our Shell_TrayWnd
HWND g_explorer = nullptr; // Explorer's Shell_TrayWnd
HWND g_view = nullptr;     // the list window
UINT g_msgTaskbarCreated = 0;
unsigned g_copyDataCount[8] = {};
bool g_appsSeeUs = false;
bool g_forwardedOther[0x8000 - WM_USER] = {};

HWND findExplorerTray()
{
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr)))
        if (h != g_fake)
            return h;
    return nullptr;
}

LRESULT forwardToExplorer(UINT m, WPARAM w, LPARAM l)
{
    if (!g_explorer || !IsWindow(g_explorer))
        g_explorer = findExplorerTray();
    if (!g_explorer)
        return 0;
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(g_explorer, m, w, l, SMTO_ABORTIFHUNG, 3000, &result)) {
        log(L"forwarding message 0x%04X to Explorer failed: error %lu", m, GetLastError());
        return 0;
    }
    return (LRESULT)result;
}

const wchar_t *nimName(DWORD m)
{
    switch (m) {
    case NIM_ADD: return L"ADD";
    case NIM_MODIFY: return L"MODIFY";
    case NIM_DELETE: return L"DELETE";
    case NIM_SETFOCUS: return L"SETFOCUS";
    case NIM_SETVERSION: return L"SETVERSION";
    }
    return L"?";
}

Icon *findIcon(const NotifyIconData32 &n)
{
    const bool byGuid = (n.uFlags & NIF_GUID) != 0;
    for (Icon &ic : g_icons) {
        if (!ic.used)
            continue;
        if (byGuid ? (ic.hasGuid && IsEqualGUID(ic.guid, n.guidItem))
                   : (!ic.hasGuid && ic.hwnd == n.hWnd && ic.uid == n.uID))
            return &ic;
    }
    return nullptr;
}

void apply(Icon &ic, const NotifyIconData32 &n)
{
    if (n.uFlags & NIF_MESSAGE)
        ic.callbackMessage = n.uCallbackMessage;
    if (n.uFlags & NIF_ICON) {
        if (ic.icon)
            DestroyIcon(ic.icon);
        HICON source = (HICON)(ULONG_PTR)n.hIcon;
        ic.icon = source ? CopyIcon(source) : nullptr;
        ic.iconChanges[ic.iconChangeCount++ % 6] = GetTickCount64();
        // 4 icon changes within 3 s = the app is blinking for attention
        if (ic.iconChangeCount >= 4) {
            const ULONGLONG fourthLast = ic.iconChanges[(ic.iconChangeCount - 4) % 6];
            if (GetTickCount64() - fourthLast < 3000 && !ic.blinking) {
                ic.blinking = true;
                log(L"  %ls is BLINKING", baseName(ic.exe));
            }
        }
    }
    if (n.uFlags & NIF_TIP)
        lstrcpynW(ic.tip, n.szTip, 128);
    if ((n.uFlags & NIF_STATE) && (n.dwStateMask & NIS_HIDDEN))
        ic.hidden = (n.dwState & NIS_HIDDEN) != 0;
    if (n.uFlags & NIF_INFO)
        log(L"  balloon from %ls: \"%ls\" - \"%ls\"", baseName(ic.exe), n.szInfoTitle, n.szInfo);
}

void onTrayMessage(DWORD message, const NotifyIconData32 &n)
{
    Icon *ic = findIcon(n);
    DWORD pid = 0;
    GetWindowThreadProcessId((HWND)(ULONG_PTR)n.hWnd, &pid);
    WCHAR exe[MAX_PATH];
    exeOfPid(pid, exe, MAX_PATH);

    // Some apps (Windows Security) answer TaskbarCreated with NIM_MODIFY for an
    // icon this host has never seen: treat that as NIM_ADD (seen 2026-11-27).
    if (message == NIM_MODIFY && !ic && (n.uFlags & NIF_ICON))
        message = NIM_ADD;

    switch (message) {
    case NIM_ADD:
        if (!ic) {
            for (Icon &slot : g_icons)
                if (!slot.used) {
                    ic = &slot;
                    break;
                }
            if (!ic) {
                log(L"no room for more icons");
                return;
            }
            *ic = Icon{};
            ic->used = true;
            ic->hwnd = n.hWnd;
            ic->uid = n.uID;
            ic->hasGuid = (n.uFlags & NIF_GUID) != 0;
            ic->guid = n.guidItem;
            ic->pid = pid;
            lstrcpynW(ic->exe, exe, MAX_PATH);
        }
        apply(*ic, n);
        break;
    case NIM_MODIFY:
        if (ic)
            apply(*ic, n);
        break;
    case NIM_DELETE:
        if (ic) {
            if (ic->icon)
                DestroyIcon(ic->icon);
            *ic = Icon{};
        }
        break;
    case NIM_SETVERSION:
        if (ic)
            ic->version = n.uVersion;
        break;
    }
    log(L"NIM_%ls from %ls (pid %lu) uid %u%ls flags 0x%02X tip \"%ls\"%ls", nimName(message),
        exe[0] ? baseName(exe) : L"?", pid, n.uID, (n.uFlags & NIF_GUID) ? L" +guid" : L"",
        n.uFlags, (n.uFlags & NIF_TIP) ? n.szTip : L"", ic ? L"" : L" (unknown icon)");
    if (g_view)
        InvalidateRect(g_view, nullptr, TRUE);
}

LRESULT CALLBACK fakeTrayProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COPYDATA) {
        auto *cds = reinterpret_cast<COPYDATASTRUCT *>(l);
        ++g_copyDataCount[cds->dwData < 7 ? cds->dwData : 7];
        if (cds->dwData == 1 && cds->lpData && cds->cbData >= 8) {
            ShellTrayData data{};
            memcpy(&data, cds->lpData, cds->cbData < sizeof data ? cds->cbData : sizeof data);
            if (data.signature == kTraySignature)
                onTrayMessage(data.message, data.nid);
        }
        // dwData 0 = SHAppBarMessage, 1 = Shell_NotifyIcon, 3 = icon rectangle
        // queries: Explorer answers all of them.
        const LRESULT r = forwardToExplorer(m, w, l);
        return (cds->dwData == 1 && !r) ? TRUE : r;
    }
    if (m >= WM_USER && m < 0x8000) {
        if (!g_forwardedOther[m - WM_USER]) {
            g_forwardedOther[m - WM_USER] = true;
            log(L"forwarding message WM_USER+%u to Explorer (first time)", m - WM_USER);
        }
        return forwardToExplorer(m, w, l);
    }
    return DefWindowProcW(h, m, w, l);
}

int rowHeight(UINT dpi) { return MulDiv(30, (int)dpi, 96); }

Icon *iconAtRow(int row)
{
    int i = 0;
    for (Icon &ic : g_icons)
        if (ic.used && i++ == row)
            return &ic;
    return nullptr;
}

void click(Icon &ic, bool right)
{
    HWND target = (HWND)(ULONG_PTR)ic.hwnd;
    // We just got the click, so we may hand the foreground right to the app
    // (its menu or window must come to the front).
    AllowSetForegroundWindow(ic.pid);
    POINT pt;
    GetCursorPos(&pt);
    if (ic.version >= 4) {
        const WPARAM anchor = MAKEWPARAM(pt.x, pt.y);
        auto post = [&](UINT event) {
            PostMessageW(target, ic.callbackMessage, anchor, MAKELPARAM(event, ic.uid));
        };
        if (right) {
            post(WM_RBUTTONDOWN);
            post(WM_RBUTTONUP);
            post(WM_CONTEXTMENU);
        } else {
            post(WM_LBUTTONDOWN);
            post(WM_LBUTTONUP);
            post(NIN_SELECT);
        }
    } else {
        PostMessageW(target, ic.callbackMessage, ic.uid, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN);
        PostMessageW(target, ic.callbackMessage, ic.uid, right ? WM_RBUTTONUP : WM_LBUTTONUP);
    }
    log(L"sent a %ls click to %ls (version %u)", right ? L"right" : L"left", baseName(ic.exe),
        ic.version);
}

void paintView(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    const UINT dpi = GetDpiForWindow(h);
    const int rh = rowHeight(dpi);
    const int iconSize = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    HFONT font = CreateFontW(-MulDiv(9, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);

    RECT client;
    GetClientRect(h, &client);
    int count = 0;
    for (Icon &ic : g_icons)
        count += ic.used;
    wchar_t text[512];
    _snwprintf(text, 511,
               L"Apps find %ls window first  |  %d icons  |  messages: tray %u, appbar %u, other %u"
               L"  |  left click = click, right click = menu",
               g_appsSeeUs ? L"OUR" : L"EXPLORER'S", count, g_copyDataCount[1], g_copyDataCount[0],
               g_copyDataCount[2] + g_copyDataCount[3] + g_copyDataCount[4] + g_copyDataCount[5] +
                   g_copyDataCount[6] + g_copyDataCount[7]);
    text[511] = 0;
    RECT header{MulDiv(8, (int)dpi, 96), 0, client.right, rh};
    DrawTextW(dc, text, -1, &header, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    int y = rh;
    for (Icon &ic : g_icons) {
        if (!ic.used)
            continue;
        const int x = MulDiv(8, (int)dpi, 96);
        if (ic.icon)
            DrawIconEx(dc, x, y + (rh - iconSize) / 2, ic.icon, iconSize, iconSize, 0, nullptr,
                       DI_NORMAL);
        _snwprintf(text, 511, L"%ls   -   %ls   [v%u%ls%ls]", ic.tip[0] ? ic.tip : L"(no tooltip)",
                   ic.exe[0] ? baseName(ic.exe) : L"?", ic.version, ic.hidden ? L", hidden" : L"",
                   ic.blinking ? L", BLINKING" : L"");
        text[511] = 0;
        RECT r{x + iconSize + MulDiv(10, (int)dpi, 96), y, client.right, y + rh};
        DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        y += rh;
    }
    SelectObject(dc, old);
    DeleteObject(font);
    EndPaint(h, &ps);
}

LRESULT CALLBACK viewProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        const int y = (short)HIWORD(l);
        const int rh = rowHeight(GetDpiForWindow(h));
        if (y >= rh)
            if (Icon *ic = iconAtRow((y - rh) / rh))
                click(*ic, m == WM_RBUTTONUP);
        return 0;
    }
    case WM_TIMER: {
        // Stay first in z-order among Shell_TrayWnd windows, and report it.
        SetWindowPos(g_fake, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        const bool seesUs = FindWindowW(L"Shell_TrayWnd", nullptr) == g_fake;
        if (seesUs != g_appsSeeUs) {
            g_appsSeeUs = seesUs;
            log(L"FindWindow(\"Shell_TrayWnd\") now returns %ls window", seesUs ? L"OUR" : L"EXPLORER'S");
        }
        const ULONGLONG now = GetTickCount64();
        for (Icon &ic : g_icons)
            if (ic.used && ic.blinking && ic.iconChangeCount > 0 &&
                now - ic.iconChanges[(ic.iconChangeCount - 1) % 6] > 3000) {
                ic.blinking = false;
                log(L"  %ls stopped blinking", baseName(ic.exe));
            }
        InvalidateRect(h, nullptr, TRUE);
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT *r = reinterpret_cast<const RECT *>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT:
        paintView(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    if (m == g_msgTaskbarCreated && g_msgTaskbarCreated) {
        g_explorer = findExplorerTray();
        log(L"TaskbarCreated: Explorer's taskbar is now %p", g_explorer);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

extern "C" int wmain(int, wchar_t **)
{
    dpiAware();
    logOpen(L"tray-host");
    quitOnCtrlC();
    Args args;

    g_explorer = FindWindowW(L"Shell_TrayWnd", nullptr);
    log(L"Explorer's Shell_TrayWnd: %p", g_explorer);
    if (!g_explorer)
        log(L"Explorer's taskbar was not found - icons will only be recorded, not forwarded");

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW tray{};
    tray.lpfnWndProc = fakeTrayProc;
    tray.hInstance = inst;
    tray.lpszClassName = L"Shell_TrayWnd";
    if (!RegisterClassW(&tray)) {
        log(L"RegisterClass(Shell_TrayWnd) failed: %lu", GetLastError());
        return 1;
    }
    g_fake = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"Shell_TrayWnd",
                             L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    // Elevated apps may send to us too.
    ChangeWindowMessageFilterEx(g_fake, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    SetWindowPos(g_fake, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    g_appsSeeUs = FindWindowW(L"Shell_TrayWnd", nullptr) == g_fake;
    log(L"our Shell_TrayWnd: %p; FindWindow returns %ls window", g_fake,
        g_appsSeeUs ? L"OUR" : L"EXPLORER'S");

    WNDCLASSW view{};
    view.lpfnWndProc = viewProc;
    view.hInstance = inst;
    view.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    view.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    view.lpszClassName = L"uShellNT.TrayHostView";
    RegisterClassW(&view);
    g_view = CreateWindowExW(0, view.lpszClassName, L"uShellNT tray host probe",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 900, 700,
                             nullptr, nullptr, inst, nullptr);
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SetTimer(g_view, 1, 500, nullptr);

    if (!args.has(L"--no-broadcast")) {
        SendNotifyMessageW(HWND_BROADCAST, g_msgTaskbarCreated, 0, 0);
        log(L"broadcast TaskbarCreated: running apps should add their icons again");
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DestroyWindow(g_fake); // apps find Explorer's taskbar again
    int count = 0;
    for (Icon &ic : g_icons)
        count += ic.used;
    log(L"done: %d icons; WM_COPYDATA received: appbar %u, tray %u, type 2: %u, type 3: %u", count,
        g_copyDataCount[0], g_copyDataCount[1], g_copyDataCount[2], g_copyDataCount[3]);
    return 0;
}
