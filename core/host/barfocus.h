// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QQuickItem>
#include <QWindow>


// The keyboard in a bar (Win+T into the apps, Win+B into the tray, Tab
// between widgets - as on the Windows taskbar). A bar never takes the
// keyboard by itself (Qt::WindowDoesNotAcceptFocus: a click on it leaves
// the user's window active), so for a while it is let take it: take()
// lifts the flag on the item's window and brings that window to the front
// with the item focused; giveBack() puts the flag back and, after Esc, the
// window that had the keyboard before in front again. The bar losing the
// keyboard any other way (an app it opened came up, a click elsewhere)
// just ends it, without bringing anything back. One bar at a time.
//
// A window of the shell's own opened from the bar meanwhile (a popover, a
// menu, the Control Center) may take the keyboard: the bar keeps it then,
// and when that window goes (Esc, a choice) the bar is in front again with
// the keyboard where it was - one more Esc gives it back to the app. They
// stack: a menu opened in a popover going gives the keyboard back to the
// popover, on the item that opened the menu; the bar comes back only when
// the outermost one goes. "Opened from the bar" is what the windows say,
// never a guess: a transient parent leading to the bar or to one of those
// windows (Qt's popups and menus), or markOpenedFrom() (a panel opened
// from a widget). Any other window of the shell's taking the keyboard
// meanwhile (the command palette from its hotkey, a prompt, the welcome)
// is the user going there: the bar's turn is over and it does not come back.
//
// Shell.takeKeys(item) / Shell.giveKeysBack() / Shell.keyboardBar give it
// to the official widgets.
class BarFocus : public QObject
{
    Q_OBJECT

public:
    static BarFocus *instance();

    // The keyboard into `item`'s window, to `item`. False without a window.
    bool take(QQuickItem *item);
    // Ends it; `restorePrevious`: the window that had the keyboard comes back.
    void giveBack(bool restorePrevious);
    // The bar that has the keyboard now, or null.
    QWindow *window() const { return m_window; }
    // The item take() gave the keyboard to (null once it went or was given back).
    QQuickItem *item() const { return m_window ? m_item.data() : nullptr; }

    // `item`'s middle in physical screen pixels, as tray/1 wants a place for
    // an app's menu (Windows: through the window's own client origin, right
    // on any monitor and scale).
    static QPoint physicalCenter(QQuickItem *item);

    // `window` was opened from `bar` (a panel opened by a widget on it), or
    // from nothing (`bar` null: opened by a hotkey, a command). Only the
    // pointer's value is kept, never followed.
    static void markOpenedFrom(QWindow *window, QWindow *bar);
    // The windows opened from the bar that have the keyboard in turn now,
    // outermost first (for the tests).
    QList<QWindow *> asides() const;

    // Tests: whether the user is in another app's window when a window the
    // bar opened goes (-1: ask the system, the default; 0: no; 1: yes).
    static void setForeignForegroundForTest(int foreign);

    // For a window the user has just opened (a panel): that it really gets
    // the keyboard. While another app is just coming to the front - one
    // started a moment ago - Windows may refuse the front and give the
    // window the focus of the shell's own thread alone: it shows a caret,
    // and what is typed goes to that app. Looked at three times within a
    // second, and asked for again as for a bar.
    static void makeSure(QWindow *w);

signals:
    void windowChanged();

private:
    explicit BarFocus(QObject *parent = nullptr);
    void focusWindowChanged(QWindow *now);
    // `gone` (its address only: it may be half destroyed) hid or went.
    void asideGone(QWindow *gone);
    void clearAsides();
    void windowGone();
    // Whether `w` was opened from the bar or from a window opened from it.
    bool openedFromBar(QWindow *w) const;
    int asideIndex(const QWindow *w) const;
    // The user went to another app's window (Windows: the window in front
    // is not this process's). Never bring the bar back then.
    bool foregroundIsForeign() const;
    // The bar to the front with the keyboard (Windows: past the foreground
    // lock, joined to the input of the window in front for the moment).
    static void bringToFront(QWindow *w);

    QPointer<QWindow> m_window;
    QPointer<QQuickItem> m_item;
    QMetaObject::Connection m_activeConnection;
    QMetaObject::Connection m_windowDestroyed;
    // The shell's own windows that have the keyboard for the bar in turn
    // (see above), outermost first.
    struct Aside {
        const QWindow *id = nullptr;   // compared only: the window may be gone
        QPointer<QWindow> window;
        QPointer<QQuickItem> returnTo; // focused in the window below when it took the keyboard
    };
    QList<Aside> m_asides;
    // The window that has the keyboard now (address only), to tell Esc or a
    // choice in an aside (it still had the keyboard when it hid) from a
    // click into an app that closed it (it had lost the keyboard first).
    const QWindow *m_focus = nullptr;
    QPointer<QWindow> m_focusWindow;
    bool m_flagLifted = false; // WindowDoesNotAcceptFocus was set and is lifted now
    bool m_wasActive = false;  // the bar did become active (losing it after that ends it)
    quintptr m_previous = 0;   // Windows: the window that had the keyboard (HWND)
};
