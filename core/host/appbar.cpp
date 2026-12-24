// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "appbar.h"

#include "leftovers.h"

#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QWindow>

#include <utility>

#ifdef Q_OS_WIN
#  include <QAbstractNativeEventFilter>
#  include <QtGui/qscreen_platform.h>
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace {

// Where the bar goes on its screen, in the units of `screen`.
QRect edgeRect(const QRect &screen, AppBar::Edge edge, int thickness)
{
    switch (edge) {
    case AppBar::Left:
        return QRect(screen.left(), screen.top(), thickness, screen.height());
    case AppBar::Right:
        return QRect(screen.right() + 1 - thickness, screen.top(), thickness, screen.height());
    case AppBar::Top:
        return QRect(screen.left(), screen.top(), screen.width(), thickness);
    case AppBar::Bottom:
        break;
    }
    return QRect(screen.left(), screen.bottom() + 1 - thickness, screen.width(), thickness);
}

// Without the AppBar API (other Qt platforms, offscreen in tests): the
// window onto its own screen first, then its edge there. A geometry alone
// does not move a window to another screen on every platform plugin - the
// offscreen one keeps it on the screen it was created on (the main one,
// as the window is shown before it is placed), so every bar reported
// that screen whatever monitor it was built for (VM run 11).
// The window's rectangle: the reserved strip, grown inwards by `overhang`
// (room for what a bar draws over the desktop, as a dock's magnified icons;
// only the strip is ever reserved).
QRect withOverhang(QRect r, AppBar::Edge edge, int overhang)
{
    switch (edge) {
    case AppBar::Left: r.setRight(r.right() + overhang); break;
    case AppBar::Right: r.setLeft(r.left() - overhang); break;
    case AppBar::Top: r.setBottom(r.bottom() + overhang); break;
    case AppBar::Bottom: r.setTop(r.top() - overhang); break;
    }
    return r;
}

void placeOn(QWindow *window, QScreen *target, AppBar::Edge edge, int thickness, int overhang)
{
    QScreen *s = target ? target : window->screen();
    if (!s)
        return;
    if (window->screen() != s)
        window->setScreen(s);
    window->setGeometry(withOverhang(edgeRect(s->geometry(), edge, thickness), edge, overhang));
}

} // namespace

#ifdef Q_OS_WIN

namespace {

UINT callbackMessage()
{
    static const UINT message = RegisterWindowMessageW(L"uShellNT.AppBarNotify");
    return message;
}

// Broadcast when Explorer (re)started: every AppBar registration is gone.
UINT taskbarCreatedMessage()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

UINT abEdge(AppBar::Edge edge)
{
    switch (edge) {
    case AppBar::Left: return ABE_LEFT;
    case AppBar::Top: return ABE_TOP;
    case AppBar::Right: return ABE_RIGHT;
    case AppBar::Bottom: break;
    }
    return ABE_BOTTOM;
}

} // namespace

class AppBar::Private : public QAbstractNativeEventFilter
{
public:
    AppBar *q = nullptr;
    QWindow *window = nullptr;
    Edge edge = Bottom;
    bool reserve = true;
    int thickness = 48;
    int overhang = 0;
    // False on other Qt platforms (offscreen in tests): no HWND, no AppBar.
    bool native = QGuiApplication::platformName() == QLatin1String("windows");
    bool registered = false;
    bool fullscreen = false;
    bool wanted = false; // place() was called and remove() not since
    bool autoHide = false;
    bool autoHideClaimed = false; // ABM_SETAUTOHIDEBAREX said yes
    RECT claimedOn{};             // the monitor that claim is for
    RECT placed{};
    // The screen its edge is on (Surface's own): placed there even when
    // Windows or Qt moved the window to another monitor meanwhile.
    QPointer<QScreen> target;
    bool targeted = false; // setScreen() named one: never another monitor's edge

    // Every bar there is, in the order they came (without Explorer they
    // share the edges among themselves).
    static inline QList<Private *> all;
    HMONITOR sharing = nullptr; // the monitor it holds a strip of without Explorer

    HWND hwnd() const { return reinterpret_cast<HWND>(window->winId()); }

    APPBARDATA data() const
    {
        APPBARDATA a{};
        a.cbSize = sizeof a;
        a.hWnd = hwnd();
        a.uEdge = abEdge(edge);
        a.uCallbackMessage = callbackMessage();
        return a;
    }

    void place()
    {
        wanted = true;
        if (!native) {
            placeOn(window, target, edge, thickness, overhang);
            return;
        }
        MONITORINFO mi{};
        qreal scale = 1;
        HMONITOR monitor = nullptr;
        if (!ownMonitor(&mi, &scale, &monitor))
            return;
        if (!GetShellWindow()) {
            allowExplorersMessages(); // to hear of it when it comes back
            // What Explorer kept for this bar went with it.
            registered = false;
            autoHideClaimed = false;
            claimedOn = {};
            placed = {};
            const HMONITOR before = std::exchange(sharing, monitor);
            if (before && before != monitor)
                share(before);
            share(monitor);
            return;
        }
        sharing = nullptr;
        const int px = qRound(thickness * scale);
        const QRect screen(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                           mi.rcMonitor.bottom - mi.rcMonitor.top);
        QRect r = edgeRect(screen, edge, px);

        // Every bar is a registered AppBar, so each hears ABN_FULLSCREENAPP
        // and gets out of a full-screen game's way; only a reserving one
        // sets a position (ABM_SETPOS) and so takes space from maximised
        // windows - an overlay or auto-hide bar registered without one
        // reserves nothing.
        if (!registered) {
            allowExplorersMessages();
            APPBARDATA a = data();
            registered = SHAppBarMessage(ABM_NEW, &a) != 0;
            // Refused when it is registered already: an Explorer that came
            // back is seen twice, by its desktop (NoExplorer) and by
            // "TaskbarCreated". From the start then.
            if (!registered) {
                SHAppBarMessage(ABM_REMOVE, &a);
                registered = SHAppBarMessage(ABM_NEW, &a) != 0;
            }
        }
        // Auto-hide: the edge's auto-hide bar, so Windows and apps that
        // ask (ABM_GETAUTOHIDEBAREX) leave its hot edge free. Only one per
        // edge and monitor - Windows' own auto-hidden taskbar may hold it;
        // then the bar still hides, just unannounced.
        // The claim is per monitor: moved to another one, the old edge is
        // given back before this one is asked for.
        if (autoHideClaimed && !EqualRect(&claimedOn, &mi.rcMonitor))
            releaseAutoHide();
        if (registered && autoHide && !autoHideClaimed) {
            APPBARDATA a = data();
            a.rc = mi.rcMonitor;
            a.lParam = TRUE;
            autoHideClaimed = SHAppBarMessage(ABM_SETAUTOHIDEBAREX, &a) != 0;
            if (autoHideClaimed)
                claimedOn = mi.rcMonitor;
        }
        if (reserve && !autoHide) {
            APPBARDATA a = data();
            a.rc = {r.left(), r.top(), r.right() + 1, r.bottom() + 1};
            SHAppBarMessage(ABM_QUERYPOS, &a);
            // QUERYPOS may move the inner edge; keep the thickness.
            switch (edge) {
            case Left: a.rc.right = a.rc.left + px; break;
            case Right: a.rc.left = a.rc.right - px; break;
            case Top: a.rc.bottom = a.rc.top + px; break;
            case Bottom: a.rc.top = a.rc.bottom - px; break;
            }
            if (!EqualRect(&a.rc, &placed)) {
                SHAppBarMessage(ABM_SETPOS, &a);
                placed = a.rc;
            }
            r = QRect(placed.left, placed.top, placed.right - placed.left, placed.bottom - placed.top);
        }
        r = withOverhang(r, edge, qRound(overhang * scale));
        SetWindowPos(hwnd(), HWND_TOPMOST, r.x(), r.y(), r.width(), r.height(),
                     SWP_NOACTIVATE); // never shows it: it may be hidden for a fullscreen app
    }

    // Run as administrator, Explorer (not elevated) could not reach this
    // window: no ABN_* notices and no "TaskbarCreated" after it restarts, so
    // the bar would lose its edge for good.
    void allowExplorersMessages() const
    {
        ChangeWindowMessageFilterEx(hwnd(), callbackMessage(), MSGFLT_ALLOW, nullptr);
        ChangeWindowMessageFilterEx(hwnd(), taskbarCreatedMessage(), MSGFLT_ALLOW, nullptr);
    }

    // The monitor its edge is on and that monitor's scale; false: its own
    // one is going away, no other one's edge is taken.
    bool ownMonitor(MONITORINFO *mi, qreal *scale, HMONITOR *monitor) const
    {
        // Physical pixels: the AppBar API is not DPI-virtualised for a
        // per-monitor-aware process. Its own monitor, not the one nearest
        // the window: a monitor moved in Display settings, or one that went
        // away and came back, leaves the window over another one.
        *mi = {};
        mi->cbSize = sizeof *mi;
        *scale = window->devicePixelRatio();
        if (target) {
            if (auto *ws = target->nativeInterface<QNativeInterface::QWindowsScreen>()) {
                *monitor = ws->handle();
                if (GetMonitorInfoW(*monitor, mi)) {
                    *scale = target->devicePixelRatio(); // the scale it will have there
                    return true;
                }
            }
        }
        // Its own monitor is going (unplugged: Windows moves the window to
        // another one before Qt says the screen left) or gone: not placed
        // on the monitor the window was moved to - that edge is another
        // bar's, and the host retires this one in a moment. Placed again
        // when its screen settles or comes back.
        if (targeted)
            return false;
        *monitor = MonitorFromWindow(hwnd(), MONITOR_DEFAULTTONEAREST);
        return GetMonitorInfoW(*monitor, mi) != 0;
    }

    // Without Explorer: the bars on `monitor` beside one another, and the
    // rest of it the work area - what maximised windows fill.
    static void share(HMONITOR monitor)
    {
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        if (!GetMonitorInfoW(monitor, &mi))
            return; // unplugged
        const QRect screen(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                           mi.rcMonitor.bottom - mi.rcMonitor.top);
        QList<Private *> reserving;
        QList<Strip> wantedStrips;
        QList<qreal> scales;
        const auto put = [](const Private *p, const QRect &strip, qreal scale) {
            const QRect r = withOverhang(strip, p->edge, qRound(p->overhang * scale));
            RECT now{};
            if (GetWindowRect(p->hwnd(), &now) && now.left == r.left() && now.top == r.top()
                && now.right == r.right() + 1 && now.bottom == r.bottom() + 1)
                return;
            SetWindowPos(p->hwnd(), HWND_TOPMOST, r.x(), r.y(), r.width(), r.height(), SWP_NOACTIVATE);
        };
        for (Private *p : std::as_const(all)) {
            MONITORINFO own{};
            qreal scale = 1;
            HMONITOR on = nullptr;
            if (!p->wanted || p->sharing != monitor || !p->ownMonitor(&own, &scale, &on) || on != monitor)
                continue;
            const int px = qRound(p->thickness * scale);
            if (p->reserve && !p->autoHide) {
                reserving.append(p);
                wantedStrips.append({p->edge, px});
                scales.append(scale);
            } else {
                put(p, edgeRect(screen, p->edge, px), scale);
            }
        }
        QRect room;
        const QList<QRect> strips = AppBar::strips(screen, wantedStrips, &room);
        for (int i = 0; i < reserving.size(); ++i)
            put(reserving.at(i), strips.at(i), scales.at(i));
        RECT area{room.left(), room.top(), room.right() + 1, room.bottom() + 1};
        if (EqualRect(&area, &mi.rcWork))
            return;
        // For this session only (no SPIF_UPDATEINIFILE), and noted for the
        // guard: a shell that is gone for good leaves no empty strips.
        if (SystemParametersInfoW(SPI_SETWORKAREA, 0, &area, 0)) {
            Leftovers::noteWorkArea(room != screen);
            // Posted, not SPIF_SENDCHANGE: that waits for every window.
            SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
        }
    }

    void remove()
    {
        wanted = false;
        if (const HMONITOR shared = std::exchange(sharing, nullptr); shared && !GetShellWindow())
            share(shared);
        if (!registered)
            return;
        releaseAutoHide();
        APPBARDATA a = data();
        SHAppBarMessage(ABM_REMOVE, &a);
        registered = false;
        placed = {};
    }
    // Given back for the monitor it was claimed on (the window may have
    // moved to another one since).
    void releaseAutoHide()
    {
        if (!autoHideClaimed)
            return;
        APPBARDATA a = data();
        a.rc = claimedOn;
        a.lParam = FALSE;
        SHAppBarMessage(ABM_SETAUTOHIDEBAREX, &a);
        autoHideClaimed = false;
        claimedOn = {};
    }
    // Offscreen (tests): no AppBar - held in auto-hide mode counts.
    bool autoHideNow() const { return native ? autoHideClaimed : wanted && autoHide; }

    // The desktop itself (Progman, or the WorkerW behind the icons that
    // wallpaper apps use) is reported as a full-screen app on some systems
    // when it is clicked: never one - the bars would vanish.
    static bool isDesktop(HWND w)
    {
        wchar_t name[16]{};
        if (!w || !GetClassNameW(w, name, 16))
            return false;
        return lstrcmpW(name, L"Progman") == 0 || lstrcmpW(name, L"WorkerW") == 0;
    }

    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override
    {
        if (!native || type != "windows_generic_MSG" || !window->handle())
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->hwnd != hwnd())
            return false;
        if (msg->message == callbackMessage()) {
            switch (msg->wParam) {
            case ABN_POSCHANGED:
                // Only a bar that holds its edge: a notice already on its
                // way when the edge was given back (a mode, its screen
                // leaving) must not take it again.
                if (wanted)
                    place();
                break;
            case ABN_FULLSCREENAPP: {
                // Sent to every bar; only the one on the fullscreen app's
                // monitor hides.
                const HWND foreground = GetForegroundWindow();
                const bool mine = !(msg->lParam != 0 && isDesktop(foreground)) &&
                                  MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) ==
                                      MonitorFromWindow(hwnd(), MONITOR_DEFAULTTONEAREST);
                q->notifyFullscreen(msg->lParam != 0, mine);
                break;
            }
            }
            // Null for posted messages: Qt's event dispatcher calls the
            // filter before dispatching and has no result to give.
            if (result)
                *result = 0;
            return true;
        }
        if (msg->message == taskbarCreatedMessage()) {
            q->explorerRestarted();
            return false;
        }
        switch (msg->message) {
        case WM_ACTIVATE: {
            APPBARDATA a = data();
            SHAppBarMessage(ABM_ACTIVATE, &a);
            break;
        }
        case WM_WINDOWPOSCHANGED: {
            APPBARDATA a = data();
            SHAppBarMessage(ABM_WINDOWPOSCHANGED, &a);
            break;
        }
        case WM_CLOSE:
            remove();
            break;
        case WM_ENDSESSION:
            if (msg->wParam) // the session really ends (not cancelled)
                remove();
            break;
        }
        return false; // Qt still handles these
    }
};

#else // not Windows

class AppBar::Private
{
public:
    AppBar *q = nullptr;
    QWindow *window = nullptr;
    Edge edge = Bottom;
    bool reserve = true;
    int thickness = 48;
    int overhang = 0;
    bool fullscreen = false;
    bool wanted = false;
    bool autoHide = false;
    bool registered = false; // there is no AppBar to lose here
    QPointer<QScreen> target;
    bool targeted = false;
    bool autoHideNow() const { return wanted && autoHide; }

    void place()
    {
        wanted = true;
        placeOn(window, target, edge, thickness, overhang);
    }
    void remove() { wanted = false; }
};

#endif

AppBar::AppBar(QWindow *window, Edge edge, bool reserve, QObject *parent)
    : QObject(parent), d(new Private)
{
    d->q = this;
    d->window = window;
    d->edge = edge;
    d->reserve = reserve;
#ifdef Q_OS_WIN
    if (d->native)
        Private::all.append(d);
    qApp->installNativeEventFilter(d);
#endif
    connect(qApp, &QCoreApplication::aboutToQuit, this, &AppBar::remove);
}

AppBar::~AppBar()
{
    remove();
#ifdef Q_OS_WIN
    Private::all.removeOne(d);
    qApp->removeNativeEventFilter(d);
#endif
    delete d;
}

void AppBar::setThickness(int thickness)
{
    if (thickness <= 0 || thickness == d->thickness)
        return;
    d->thickness = thickness;
    // Only a bar that holds its edge takes the new size now; one hidden by
    // a mode (or not shown yet) takes it when it is placed.
    if (d->wanted)
        place();
}

void AppBar::setOverhang(int overhang)
{
    overhang = qMax(0, overhang);
    if (overhang == d->overhang)
        return;
    d->overhang = overhang;
    if (d->wanted)
        place();
}

int AppBar::overhang() const
{
    return d->overhang;
}

void AppBar::place()
{
    d->place();
}

void AppBar::setScreen(QScreen *screen)
{
    d->target = screen;
    d->targeted = screen != nullptr;
}

QScreen *AppBar::screen() const
{
    return d->target;
}

void AppBar::remove()
{
    d->remove();
}

bool AppBar::placedNow() const
{
    return d->wanted;
}

void AppBar::setMode(bool reserve, bool autoHide)
{
    if (reserve == d->reserve && autoHide == d->autoHide)
        return;
    const bool held = d->wanted;
    // ABM_REMOVE gives the reserved space back at once; place() registers
    // again the new way.
    if (held)
        d->remove();
    d->reserve = reserve;
    d->autoHide = autoHide;
    if (held)
        d->place();
}

bool AppBar::reservingNow() const
{
    return d->wanted && d->reserve && !d->autoHide;
}

bool AppBar::autoHideNow() const
{
    return d->autoHideNow();
}

void AppBar::explorerRestarted()
{
    d->registered = false;
#ifdef Q_OS_WIN
    d->placed = {};
    d->autoHideClaimed = false; // gone with every other registration
    d->claimedOn = {};
#endif
    // Given back on purpose (a mode hid the bar): stays so until the mode
    // ends. Hidden for a full-screen app it still takes its registration
    // again, or it would never hear that the app closed.
    if (d->wanted)
        d->place();
}

void AppBar::placeAll()
{
#ifdef Q_OS_WIN
    const QList<Private *> bars = Private::all;
    // Back: only the ones that have not registered with it yet.
    for (Private *p : bars)
        if (!GetShellWindow() || p->sharing)
            p->q->explorerRestarted();
#endif
}

void AppBar::foregroundFullscreen(bool on)
{
#ifdef Q_OS_WIN
    const HMONITOR there = on ? MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONULL) : nullptr;
    const QList<Private *> bars = Private::all;
    for (Private *p : bars) {
        const bool mine = on && there && MonitorFromWindow(p->hwnd(), MONITOR_DEFAULTTONEAREST) == there;
        p->q->notifyFullscreen(mine);
    }
#else
    Q_UNUSED(on)
#endif
}

QList<QRect> AppBar::strips(const QRect &screen, const QList<Strip> &bars, QRect *room)
{
    QList<QRect> out(bars.size());
    QRect left = screen;
    // The top and bottom ones first: the side ones end where they begin.
    for (const bool across : {true, false}) {
        for (int i = 0; i < bars.size(); ++i) {
            const Strip &bar = bars.at(i);
            if ((bar.edge == Top || bar.edge == Bottom) != across)
                continue;
            // Never past the middle of what is left: whatever a layout asks
            // for, windows keep some room.
            const int most = (across ? left.height() : left.width()) / 2;
            const int thickness = qBound(0, bar.thickness, most);
            out[i] = edgeRect(left, bar.edge, thickness);
            switch (bar.edge) {
            case Top: left.setTop(left.top() + thickness); break;
            case Bottom: left.setBottom(left.bottom() - thickness); break;
            case Left: left.setLeft(left.left() + thickness); break;
            case Right: left.setRight(left.right() - thickness); break;
            }
        }
    }
    if (room)
        *room = left;
    return out;
}

void AppBar::notifyFullscreen(bool on, bool onThisScreen)
{
    if (on == d->fullscreen || (on && !onThisScreen))
        return;
    d->fullscreen = on;
    emit fullscreenChanged(on);
}

bool AppBar::fullscreen() const
{
    return d->fullscreen;
}
