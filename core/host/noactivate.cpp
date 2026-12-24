// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "noactivate.h"

#include <QEvent>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QtGui/qevent.h>
#include <QPointer>
#include <QWindow>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcNoActivate, "ushellnt.noactivate")

namespace {

// The mark: a dynamic property, so any window (a QML Window included) can
// carry it without a subclass.
const char kMark[] = "ushellntNoActivate";
// Qt's own: QWindowsWindow shows a window with it by SW_SHOWNOACTIVATE.
const char kShowWithoutActivating[] = "_q_showWithoutActivating";

// The native style again once the native window exists: a window marked
// before create() has nothing to set yet.
class Watcher : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::PlatformSurface) {
            auto *e = static_cast<QPlatformSurfaceEvent *>(event);
            if (e->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
                if (auto *w = qobject_cast<QWindow *>(watched))
                    // After Qt has written its own style for the new window.
                    QMetaObject::invokeMethod(w, [w] { NoActivate::sync(w); }, Qt::QueuedConnection);
        }
        return false;
    }
};

Watcher *watcher()
{
    static Watcher *w = new Watcher(qGuiApp);
    return w;
}

// The last window that had the keyboard and may have it: what a refusing
// window that got it anyway gives it back to.
QPointer<QWindow> &lastAllowed()
{
    static QPointer<QWindow> w;
    return w;
}

bool canHaveKeyboard(const QWindow *w)
{
    return w && w->isVisible() && !w->flags().testFlag(Qt::WindowDoesNotAcceptFocus);
}

} // namespace

namespace NoActivate {

void apply(QWindow *w)
{
    if (!w)
        return;
    w->setProperty(kMark, true);
    w->setProperty(kShowWithoutActivating, true);
    if (!w->flags().testFlag(Qt::WindowDoesNotAcceptFocus))
        w->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    if (!w->property("ushellntNoActivateWatched").toBool()) {
        w->setProperty("ushellntNoActivateWatched", true);
        w->installEventFilter(watcher());
    }
    sync(w);
}

void sync(QWindow *w)
{
    if (!w || !w->property(kMark).toBool())
        return;
#ifdef Q_OS_WIN
    // Only a window Qt made natively already (handle()): winId() would make
    // one now, before its flags and screen are final.
    if (!w->handle() || QGuiApplication::platformName() != QLatin1String("windows"))
        return;
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const bool want = w->flags().testFlag(Qt::WindowDoesNotAcceptFocus);
    const LONG_PTR next = want ? (ex | WS_EX_NOACTIVATE) : (ex & ~LONG_PTR(WS_EX_NOACTIVATE));
    if (next != ex) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, next);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
#endif
}

bool refuses(const QWindow *w)
{
    return w && w->property(kMark).toBool() && w->flags().testFlag(Qt::WindowDoesNotAcceptFocus);
}

void install()
{
    static bool installed = false;
    if (installed || !qGuiApp)
        return;
    installed = true;
    if (canHaveKeyboard(QGuiApplication::focusWindow()) && !refuses(QGuiApplication::focusWindow()))
        lastAllowed() = QGuiApplication::focusWindow();
    QObject::connect(qGuiApp, &QGuiApplication::focusWindowChanged, watcher(), [](QWindow *now) {
        if (!now) {
            lastAllowed() = nullptr; // an app has it: nothing of ours to give back to
            return;
        }
        if (!refuses(now)) {
            lastAllowed() = now;
            return;
        }
        // A window that must never have it got it anyway: on Windows the
        // style keeps that from happening; a platform that activates what
        // it shows (offscreen) did it. Back to the one before, if it can.
        QWindow *back = lastAllowed();
        if (canHaveKeyboard(back) && !refuses(back)) {
            qCDebug(lcNoActivate) << "keyboard back from" << now->title() << "to" << back->title();
            back->requestActivate();
        }
    });
}

} // namespace NoActivate
