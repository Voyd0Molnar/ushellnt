// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "barfocus.h"

#include "noactivate.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcBarFocus, "ushellnt.barfocus")

static int g_foreignForTest = -1;

// The window a window was opened from, set by markOpenedFrom() (a value
// only: compared, never followed).
static const char *const kOpenedFrom = "_ushellnt_openedFrom";

void BarFocus::setForeignForegroundForTest(int foreign)
{
    g_foreignForTest = foreign;
}

BarFocus *BarFocus::instance()
{
    static QPointer<BarFocus> focus;
    if (!focus)
        focus = new BarFocus(qApp);
    return focus;
}

BarFocus::BarFocus(QObject *parent) : QObject(parent) {}

void BarFocus::markOpenedFrom(QWindow *window, QWindow *bar)
{
    if (window)
        window->setProperty(kOpenedFrom, QVariant::fromValue(reinterpret_cast<quintptr>(bar)));
}

QList<QWindow *> BarFocus::asides() const
{
    QList<QWindow *> list;
    for (const Aside &a : m_asides)
        if (a.window)
            list << a.window.data();
    return list;
}

int BarFocus::asideIndex(const QWindow *w) const
{
    for (int i = 0; i < m_asides.size(); ++i)
        if (m_asides.at(i).id == w)
            return i;
    return -1;
}

bool BarFocus::openedFromBar(QWindow *w) const
{
    const auto ours = [this](quintptr id) {
        const auto *p = reinterpret_cast<const QWindow *>(id);
        return p && (p == m_window.data() || asideIndex(p) >= 0);
    };
    // Up its transient parents (a menu in a popover in the bar), each one
    // also by what it was marked opened from (a panel opened by a widget).
    for (QWindow *x = w; x; x = x->transientParent()) {
        if (x != w && ours(reinterpret_cast<quintptr>(x)))
            return true;
        const QVariant from = x->property(kOpenedFrom);
        if (from.isValid() && ours(from.value<quintptr>()))
            return true;
    }
    return false;
}

bool BarFocus::take(QQuickItem *item)
{
    QQuickWindow *w = item ? item->window() : nullptr;
    if (!w || !w->isVisible())
        return false;
    if (m_window == w) { // already ours: only another item
        bool asideActive = false;
        for (const Aside &a : std::as_const(m_asides))
            asideActive = asideActive || (a.window && a.window->isActive());
        if (!w->isActive() && !asideActive)
            bringToFront(w);
        m_item = item;
        item->forceActiveFocus(Qt::ShortcutFocusReason);
        return true;
    }
    if (m_window)
        giveBack(false);

#ifdef Q_OS_WIN
    const bool native = QGuiApplication::platformName() == QLatin1String("windows");
    if (native) {
        HWND fg = GetForegroundWindow();
        m_previous = fg != reinterpret_cast<HWND>(w->winId()) ? reinterpret_cast<quintptr>(fg) : 0;
    }
#endif
    m_flagLifted = w->flags().testFlag(Qt::WindowDoesNotAcceptFocus);
    if (m_flagLifted) {
        w->setFlag(Qt::WindowDoesNotAcceptFocus, false);
        NoActivate::sync(w); // WS_EX_NOACTIVATE off with it, or Windows refuses the front
    }
    m_window = w;
    m_wasActive = w->isActive();
    clearAsides();
    m_focus = QGuiApplication::focusWindow();
    m_focusWindow = QGuiApplication::focusWindow();
    m_activeConnection = connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &BarFocus::focusWindowChanged);
    // The bar rebuilt or closed while it has the keyboard: over, and said so.
    m_windowDestroyed = connect(w, &QObject::destroyed, this, &BarFocus::windowGone);

    m_item = item;
    bringToFront(w);
    item->forceActiveFocus(Qt::ShortcutFocusReason);
    qCInfo(lcBarFocus) << "keyboard into" << w->title();
    emit windowChanged();

    // Windows may refuse the front (a full-screen app, the lock screen):
    // then the bar does not stay able to take the keyboard.
    QPointer<QWindow> asked = w;
    QTimer::singleShot(1500, this, [this, asked] {
        if (m_window && m_window == asked && !m_wasActive) {
            qCInfo(lcBarFocus) << "the bar did not come to the front: keyboard left where it was";
            giveBack(false);
        }
    });
    return true;
}

void BarFocus::bringToFront(QWindow *w)
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QLatin1String("windows")) {
        // A key the hook took is not input this process received, so Windows
        // would only flash the bar: joined to the input of the window in
        // front for the moment, the bar may come to the front itself.
        const HWND target = reinterpret_cast<HWND>(w->winId());
        const HWND fg = GetForegroundWindow();
        const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        const DWORD me = GetCurrentThreadId();
        const bool attached = fgThread && fgThread != me && AttachThreadInput(fgThread, me, TRUE);
        SetForegroundWindow(target);
        SetActiveWindow(target);
        if (attached)
            AttachThreadInput(fgThread, me, FALSE);
    }
#endif
    w->requestActivate();
}

void BarFocus::makeSure(QWindow *w)
{
    for (const int ms : {120, 400, 1000}) {
        QTimer::singleShot(ms, w, [w] {
            // One that stays on top (the search) is there to be typed in,
            // active or not yet; it is gone once the user goes elsewhere.
            if (!w->isVisible() || !(w->isActive() || w->flags().testFlag(Qt::WindowStaysOnTopHint))
                || !instance()->foregroundIsForeign())
                return;
            qCInfo(lcBarFocus).noquote() << "another app kept the keyboard from" << w->title() << "- asked for again";
            bringToFront(w);
        });
    }
}

void BarFocus::focusWindowChanged(QWindow *now)
{
    if (!m_window)
        return;
    // A window that shows itself (the OSD, a notice) got the keyboard on a
    // platform that activates whatever it shows: not the user going there.
    // NoActivate hands it back to the bar; nothing changes here.
    if (NoActivate::refuses(now))
        return;
    // The window that had the keyboard until now: its focused item is where
    // the keyboard goes back to when a window opened from it goes.
    QPointer<QWindow> before = m_focusWindow;
    // An aside hiding with the keyboard (Esc, a choice) may hand it to
    // nothing for a moment: it still had it - asideGone() tells.
    const bool hiding = !now && before && asideIndex(before) >= 0 && !before->isVisible();
    if (!hiding)
        m_focus = now;
    m_focusWindow = now;
    if (now == m_window) {
        m_wasActive = true;
        return;
    }
    if (!m_wasActive) // not in front yet
        return;
    if (now && asideIndex(now) >= 0) // back in one of them (a click in the popover)
        return;
    if (now && openedFromBar(now)) {
        // A popover, a menu or a panel opened from the bar (or from one of
        // those): the bar keeps the keyboard, and the window below has it
        // back when this one goes.
        Aside a;
        a.id = now;
        a.window = now;
        if (auto *quick = qobject_cast<QQuickWindow *>(before.data()))
            if (before == m_window || asideIndex(before) >= 0)
                a.returnTo = quick->activeFocusItem();
        m_asides.append(a);
        const QWindow *id = now;
        connect(now, &QWindow::visibleChanged, this, [this, id](bool visible) {
            if (!visible)
                asideGone(const_cast<QWindow *>(id));
        });
        connect(now, &QObject::destroyed, this, [this, id] { asideGone(const_cast<QWindow *>(id)); });
        return;
    }
    if (now) {
        // Another window of the shell's, not opened from the bar (the
        // command palette from its hotkey, a prompt): the user went there.
        qCInfo(lcBarFocus) << "another window of the shell's took the keyboard:" << now->title();
        giveBack(false);
        return;
    }
    // No window of ours: an app came up, a click elsewhere - over. Checked
    // once the events settle: a popover going may hand the keyboard to
    // nothing for a moment before the bar has it again.
    QPointer<QWindow> bar = m_window;
    QTimer::singleShot(150, this, [this, bar] {
        if (m_window && m_window == bar && !QGuiApplication::focusWindow())
            giveBack(false);
    });
}

void BarFocus::asideGone(QWindow *gone)
{
    const int index = asideIndex(gone);
    if (index < 0)
        return;
    // It had the keyboard until it went (Esc, a choice in it) - not a click
    // into an app or into a window below that closed it.
    const bool hadKeyboard = m_focus == gone;
    const QPointer<QQuickItem> returnTo = m_asides.at(index).returnTo;
    // It and whatever was opened from it (gone with it).
    while (m_asides.size() > index) {
        const Aside a = m_asides.takeLast();
        if (a.window)
            disconnect(a.window, nullptr, this, nullptr);
    }
    if (!m_window)
        return;
    // Another app's window in front: the user went there, whichever of our
    // windows Qt hands its focus to as this one hides (the owner, at once,
    // on some platforms) - the bar never comes back then.
    if (foregroundIsForeign()) {
        qCInfo(lcBarFocus) << "the window the bar opened went with the user in another app";
        giveBack(false);
        return;
    }
    // The window below it, if still shown: the next aside, else the bar.
    QWindow *below = m_window;
    for (int i = m_asides.size() - 1; i >= 0; --i) {
        if (m_asides.at(i).window && m_asides.at(i).window->isVisible()) {
            below = m_asides.at(i).window;
            break;
        }
    }
    QWindow *focused = QGuiApplication::focusWindow();
    if (!focused || (focused != m_window && asideIndex(focused) < 0)) {
        // Closed because the user clicked into an app (a popover, a menu
        // or a panel goes when its window loses the keyboard): the
        // keyboard is the app's now - the bar must not take it back. Over.
        if (!hadKeyboard || foregroundIsForeign()) {
            qCInfo(lcBarFocus) << "the window the bar opened went with the user elsewhere";
            giveBack(false);
            return;
        }
        // Esc or a choice in it: the window below in front again.
        if (!below->isVisible())
            return;
        bringToFront(below);
    } else if (!hadKeyboard) {
        return; // a click in the bar or in a window of it closed it: the keyboard is there
    }
    // On the item that opened it (Windows may have brought the window
    // below up by itself: the item still).
    if (returnTo && returnTo->window() == below)
        returnTo->forceActiveFocus(Qt::PopupFocusReason);
}

void BarFocus::clearAsides()
{
    for (const Aside &a : std::as_const(m_asides))
        if (a.window)
            disconnect(a.window, nullptr, this, nullptr);
    m_asides.clear();
}

bool BarFocus::foregroundIsForeign() const
{
    if (g_foreignForTest >= 0)
        return g_foreignForTest > 0;
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QLatin1String("windows")) {
        // Read after the window is hidden: Windows has already given the
        // front to the next window - the bar (its owner) or the user's app.
        const HWND fg = GetForegroundWindow();
        if (!fg)
            return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        return pid != GetCurrentProcessId();
    }
#endif
    return false;
}

void BarFocus::windowGone()
{
    // Half destroyed already: nothing asks it anything; the rest of
    // giveBack by hand.
    m_window = nullptr;
    disconnect(m_activeConnection);
    disconnect(m_windowDestroyed);
    clearAsides();
    m_focus = nullptr;
    m_flagLifted = false;
    m_previous = 0;
    qCInfo(lcBarFocus) << "the bar with the keyboard went";
    emit windowChanged();
}

void BarFocus::giveBack(bool restorePrevious)
{
    QPointer<QWindow> w = m_window;
    if (!w)
        return;
    disconnect(m_activeConnection);
    disconnect(m_windowDestroyed);
    clearAsides();
    m_focus = nullptr;
    m_window = nullptr;
    m_item = nullptr;
    const bool wasActive = w->isActive();
    if (m_flagLifted) {
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
        NoActivate::sync(w); // Qt wrote the style afresh: WS_EX_NOACTIVATE back
    }
    m_flagLifted = false;
#ifdef Q_OS_WIN
    const HWND previous = reinterpret_cast<HWND>(m_previous);
    m_previous = 0;
    // In front ourselves, so allowed to hand the front on.
    if (restorePrevious && wasActive && previous && IsWindow(previous))
        SetForegroundWindow(previous);
#else
    Q_UNUSED(restorePrevious)
    Q_UNUSED(wasActive)
#endif
    if (auto *quick = qobject_cast<QQuickWindow *>(w.data()))
        if (QQuickItem *focused = quick->activeFocusItem())
            focused->setFocus(false);
    qCInfo(lcBarFocus) << "keyboard given back" << (restorePrevious ? "(to the window before)" : "");
    emit windowChanged();
}

QPoint BarFocus::physicalCenter(QQuickItem *item)
{
    QQuickWindow *w = item ? item->window() : nullptr;
    if (!w)
        return {-1, -1};
    const QPointF local = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
    const qreal dpr = w->devicePixelRatio();
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == QLatin1String("windows")) {
        POINT p{LONG(local.x() * dpr), LONG(local.y() * dpr)};
        if (ClientToScreen(reinterpret_cast<HWND>(w->winId()), &p))
            return {int(p.x), int(p.y)};
    }
#endif
    const QPoint global = w->mapToGlobal(local.toPoint());
    QScreen *screen = w->screen();
    if (!screen)
        return global;
    // Each screen at its own scale from its corner.
    const QPoint corner = screen->geometry().topLeft();
    return corner + (global - corner) * dpr;
}
