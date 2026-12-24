// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-touch: a made-up finger for the development VM, which has no
// touch screen (tools/winvm/touch-tour.ps1, docs/touch.md). It injects
// touch input through Windows' own pointer injection - a synthetic touch
// device (Windows 10 1809 and later), else the older InjectTouchInput -
// so the shell sees WM_POINTER touch exactly as from a real screen.
//
//   ushellnt-touch [--screen N] [--legacy] <command> ...
//     tap X Y                       a tap
//     longpress X Y [MS]            a finger held MS ms (1200), not moved
//     swipe X1 Y1 X2 Y2 [MS]        from one point to another in MS ms (300)
//     twofinger-tap X Y [GAP]       two fingers GAP px apart (40), at once
//     pinch X Y FROM TO [MS]        two fingers FROM px apart going to TO
//     screens                       the monitors, as --screen numbers them
//
// Points are in physical pixels (the tool is per-monitor DPI aware): on the
// whole desktop, or with --screen N from monitor N's top-left corner (1 is
// the primary; then left to right, top to bottom). `ushellnt msg geometry`
// gives the shell's items in the same pixels ("physical").
//
// A developer's tool: built with -DUSHELLNT_BUILD_DEVTOOLS=ON only, never
// installed, never in a package. It needs no rights beyond the user's own
// and touches nothing but the input it is told to send. Exit code 0 when
// every frame was injected, 1 for bad arguments, 2 when Windows refused.

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00 // SetProcessDpiAwarenessContext and the pointer injection calls
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006 // NTDDI_WIN10_RS5: CreateSyntheticPointerDevice
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace {

// How often a held finger is told again where it is: Windows cancels an
// injected contact that goes quiet for long.
constexpr DWORD kFrameMs = 16;
constexpr DWORD kHoldUpdateMs = 50;

struct Finger {
    double x = 0;
    double y = 0;
};

struct Monitor {
    RECT rect{};
    bool primary = false;
};

BOOL CALLBACK addMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info))
        reinterpret_cast<std::vector<Monitor> *>(data)->push_back({info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
    return TRUE;
}

// The primary first, then left to right and top to bottom.
std::vector<Monitor> monitors()
{
    std::vector<Monitor> list;
    EnumDisplayMonitors(nullptr, nullptr, addMonitor, reinterpret_cast<LPARAM>(&list));
    std::stable_sort(list.begin(), list.end(), [](const Monitor &a, const Monitor &b) {
        if (a.primary != b.primary)
            return a.primary;
        if (a.rect.left != b.rect.left)
            return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });
    return list;
}

// One way of injecting: the synthetic device, or InjectTouchInput.
class Injector
{
public:
    explicit Injector(bool legacy)
    {
        // The shell needs Windows 10 2004 or later: the synthetic device is
        // always there; --legacy tries the older call all the same.
        if (!legacy)
            m_device = CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_DEFAULT);
        if (!m_device)
            m_legacyReady = InitializeTouchInjection(10, TOUCH_FEEDBACK_DEFAULT) != FALSE;
    }
    ~Injector()
    {
        if (m_device)
            DestroySyntheticPointerDevice(m_device);
    }
    bool ready() const { return m_device || m_legacyReady; }
    const char *kind() const { return m_device ? "synthetic pointer device" : "InjectTouchInput"; }

    // One frame: every finger at once, with the same flags.
    bool send(const std::vector<Finger> &fingers, POINTER_FLAGS flags)
    {
        std::vector<POINTER_TOUCH_INFO> touches(fingers.size());
        for (size_t i = 0; i < fingers.size(); ++i) {
            POINTER_TOUCH_INFO &t = touches[i];
            t = {};
            t.pointerInfo.pointerType = PT_TOUCH;
            t.pointerInfo.pointerId = UINT32(i);
            t.pointerInfo.ptPixelLocation.x = LONG(std::lround(fingers[i].x));
            t.pointerInfo.ptPixelLocation.y = LONG(std::lround(fingers[i].y));
            t.pointerInfo.pointerFlags = flags;
            t.touchFlags = TOUCH_FLAG_NONE;
            t.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
            t.rcContact = {t.pointerInfo.ptPixelLocation.x - 2, t.pointerInfo.ptPixelLocation.y - 2,
                           t.pointerInfo.ptPixelLocation.x + 2, t.pointerInfo.ptPixelLocation.y + 2};
            t.orientation = 90;
            t.pressure = 32000;
        }
        if (m_device) {
            std::vector<POINTER_TYPE_INFO> info(touches.size());
            for (size_t i = 0; i < touches.size(); ++i) {
                info[i].type = PT_TOUCH;
                info[i].touchInfo = touches[i];
            }
            return InjectSyntheticPointerInput(m_device, info.data(), UINT32(info.size())) != FALSE;
        }
        return InjectTouchInput(UINT32(touches.size()), touches.data()) != FALSE;
    }
    bool down(const std::vector<Finger> &f) { return send(f, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT); }
    bool move(const std::vector<Finger> &f) { return send(f, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT); }
    bool up(const std::vector<Finger> &f) { return send(f, POINTER_FLAG_UP); }

private:
    HSYNTHETICPOINTERDEVICE m_device = nullptr;
    bool m_legacyReady = false;
};

bool number(const wchar_t *text, double *out)
{
    if (!text)
        return false;
    wchar_t *end = nullptr;
    *out = std::wcstod(text, &end);
    return end && end != text && *end == L'\0';
}

int usage()
{
    std::fputs("usage: ushellnt-touch [--screen N] [--legacy] tap X Y | longpress X Y [MS] |\n"
               "       swipe X1 Y1 X2 Y2 [MS] | twofinger-tap X Y [GAP] | pinch X Y FROM TO [MS] | screens\n",
               stderr);
    return 1;
}

// Fingers moved from `from` to `to` over `ms`, a frame every kFrameMs.
bool glide(Injector &in, const std::vector<Finger> &from, const std::vector<Finger> &to, DWORD ms)
{
    const int frames = std::max(1, int(ms / kFrameMs));
    std::vector<Finger> now = from;
    for (int f = 1; f <= frames; ++f) {
        const double t = double(f) / frames;
        for (size_t i = 0; i < now.size(); ++i) {
            now[i].x = from[i].x + (to[i].x - from[i].x) * t;
            now[i].y = from[i].y + (to[i].y - from[i].y) * t;
        }
        Sleep(kFrameMs);
        if (!in.move(now))
            return false;
    }
    return true;
}

// Held still for `ms`, told again every kHoldUpdateMs.
bool still(Injector &in, const std::vector<Finger> &at, DWORD ms)
{
    for (DWORD waited = 0; waited < ms; waited += kHoldUpdateMs) {
        Sleep(std::min(kHoldUpdateMs, ms - waited));
        if (!in.move(at))
            return false;
    }
    return true;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    // Physical pixels on every monitor, whatever its scale.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    int screen = 0;
    bool legacy = false;
    std::vector<std::wstring> args;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--screen" && i + 1 < argc) {
            screen = _wtoi(argv[++i]);
            if (screen < 1)
                return usage();
        } else if (a == L"--legacy") {
            legacy = true;
        } else {
            args.push_back(a);
        }
    }
    if (args.empty())
        return usage();
    const std::wstring command = args[0];
    const std::vector<Monitor> screens = monitors();

    if (command == L"screens") {
        for (size_t i = 0; i < screens.size(); ++i) {
            const RECT &r = screens[i].rect;
            std::printf("%zu %ld %ld %ld %ld%s\n", i + 1, r.left, r.top, r.right - r.left, r.bottom - r.top,
                        screens[i].primary ? " primary" : "");
        }
        return 0;
    }

    std::vector<double> n;
    for (size_t i = 1; i < args.size(); ++i) {
        double v = 0;
        if (!number(args[i].c_str(), &v))
            return usage();
        n.push_back(v);
    }
    double dx = 0, dy = 0;
    if (screen > 0) {
        if (size_t(screen) > screens.size()) {
            std::fprintf(stderr, "no screen %d (%zu found)\n", screen, screens.size());
            return 1;
        }
        dx = screens[size_t(screen) - 1].rect.left;
        dy = screens[size_t(screen) - 1].rect.top;
    }
    auto at = [&](double x, double y) { return Finger{x + dx, y + dy}; };

    Injector in(legacy);
    if (!in.ready()) {
        std::fprintf(stderr, "touch injection is not available (error %lu)\n", GetLastError());
        return 2;
    }

    bool ok = false;
    if (command == L"tap" && n.size() == 2) {
        const std::vector<Finger> f{at(n[0], n[1])};
        ok = in.down(f) && still(in, f, 60) && in.up(f);
    } else if (command == L"longpress" && (n.size() == 2 || n.size() == 3)) {
        const std::vector<Finger> f{at(n[0], n[1])};
        ok = in.down(f) && still(in, f, n.size() == 3 ? DWORD(n[2]) : 1200) && in.up(f);
    } else if (command == L"swipe" && (n.size() == 4 || n.size() == 5)) {
        const std::vector<Finger> from{at(n[0], n[1])}, to{at(n[2], n[3])};
        ok = in.down(from) && glide(in, from, to, n.size() == 5 ? DWORD(n[4]) : 300) && in.up(to);
    } else if (command == L"twofinger-tap" && (n.size() == 2 || n.size() == 3)) {
        const double gap = (n.size() == 3 ? n[2] : 40) / 2;
        const std::vector<Finger> f{at(n[0] - gap, n[1]), at(n[0] + gap, n[1])};
        ok = in.down(f) && still(in, f, 80) && in.up(f);
    } else if (command == L"pinch" && (n.size() == 4 || n.size() == 5)) {
        const double a = n[2] / 2, b = n[3] / 2;
        const std::vector<Finger> from{at(n[0] - a, n[1]), at(n[0] + a, n[1])};
        const std::vector<Finger> to{at(n[0] - b, n[1]), at(n[0] + b, n[1])};
        ok = in.down(from) && glide(in, from, to, n.size() == 5 ? DWORD(n[4]) : 400) && in.up(to);
    } else {
        return usage();
    }
    if (!ok) {
        std::fprintf(stderr, "%s refused the input (error %lu)\n", in.kind(), GetLastError());
        return 2;
    }
    return 0;
}
