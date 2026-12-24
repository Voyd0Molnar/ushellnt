// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <QTimer>

class PluginRegistry;
class QQmlEngine;
class QQuickView;
class QScreen;
class QWindow;

// Panel plugins (kind "panel"): windows opened on demand - the task manager,
// Get apps, later Settings. One window per panel; closing it
// destroys it, so the services it asked for (with itself as owner) stop
// their work. QML reaches this through Shell.openPanel() & co.
//
// The panel's root item gets `pluginId` and `settings` (the manifest's
// defaults) when it declares them. Its window size comes from the manifest:
// "panel": { "width": 960, "height": 640, "minWidth": ..., "minHeight": ...,
//            "frameless": false, "closeOnDeactivate": false, "keep": false }.
// "keep": closing only hides the window and the next open shows the same
// one at once (the command palette, opened many times a day, must open in
// under 100 ms); its root item's reopened() function, when it has one, is
// called before it shows again. Its services keep their interest meanwhile.
//
// Kept to their monitor: a panel is never bigger than what the bars leave
// free on its screen (a 1366x768 laptop at 125 %, Windows' text size at
// 225 %). Its manifest size grows with the text size (Theme.textScale) and
// its width with its root's implicitWidth (when the root sets one), both up
// to that room. While it
// is open it is fitted again when its screen changes size, place or scale,
// or the text size changes (once things settle, 250 ms), and it closes -
// as with Esc, the keyboard going back - when its screen goes away. The
// panel's own content scrolls what does not fit (UShellNT.Theme FocusInView,
// ScrollHint).
class Panels : public QObject
{
    Q_OBJECT

public:
    Panels(const PluginRegistry &plugins, QQmlEngine *engine, QObject *parent = nullptr);
    ~Panels() override;

    static Panels *instance();

    // `opener`: the bar it was opened from (the window of the widget that
    // asked), when known - an auto-hidden bar stays out while a panel it
    // opened is open (holds()). Without one, the bar with the keyboard or
    // the one under the pointer counts (a click on a widget) - unless
    // `guess` is false: opened by a hotkey or a command, from no bar (the
    // bar's keyboard turn is then not held, nor brought back after it).
    // `from`: the screen rect of the item that asked (a bar's widget): a
    // panel with "drop" in its manifest opens under it (an empty rect:
    // where frameless panels go).
    bool open(const QString &pluginId, QWindow *opener = nullptr, bool guess = true, const QRect &from = QRect());
    void close(const QString &pluginId);
    void closeAll();
    // The QML was reloaded (Host::reloadSurfaces): the kept windows still
    // run the old one, so the hidden ones go now and the open ones go when
    // they close - the next open loads the new QML.
    void forgetKept();
    // ... for one plugin's panel only (turned off, removed or changed: the
    // plugin switched without a restart, Host::rescanRegistry).
    void forgetKept(const QString &pluginId);
    // The language changed: the names on the title bars, of the open and the
    // kept windows. What is inside follows by itself (the engine retranslates).
    void retitle();
    // How many closed panels are kept hidden (for the tests).
    int keptCount() const;
    void toggle(const QString &pluginId, QWindow *opener = nullptr, bool guess = true, const QRect &from = QRect());
    bool isOpen(const QString &pluginId) const;
    QQuickView *window(const QString &pluginId) const;
    // Whether a panel opened from `bar` is open now.
    bool holds(const QWindow *bar) const;
    // The window a panel was opened from (nullptr: none known, or gone).
    QWindow *opener(const QString &pluginId) const;

    // Where a panel goes in `free` (what the bars leave of its screen):
    // the window's own geometry (without the frame) and its minimum size.
    struct Fit
    {
        QRect geometry;
        QSize minimum;
    };
    // `size`: the manifest's "panel" object; `implicitWidth`: what its root
    // asks for (0: nothing); `implicitHeight`: the same, for a panel with
    // "drop", which is as tall as its content, up to its manifest height.
    // Pure, for the tests.
    static Fit fit(const QJsonObject &size, const QRect &free, double textScale, int implicitWidth = 0,
                   int implicitHeight = 0);
    // A dropped panel of `size` under the item at `from` (over it, for a
    // bar in the lower half), centred on it, kept inside `free`.
    static QRect dropFrom(const QSize &size, const QRect &from, const QRect &free);
    // The room a panel has on `screen`; the tests may stand in a smaller
    // one for every screen (an empty rect: the real one again).
    static QRect freeArea(const QScreen *screen);
    static void setFreeAreaOverride(const QRect &area);
    // Fits every open panel to its screen at once (what the 250 ms timer
    // does); `regrow`: from its manifest size again (the text size
    // changed), else only kept within the room, a size the user gave kept.
    void refitAll(bool regrow);
    // A screen went away (QGuiApplication::screenRemoved, before Qt moves
    // its windows): the panels on it close.
    void screenGone(QScreen *screen);
    // The screen a panel was placed on (nullptr: none, or gone).
    QScreen *home(const QString &pluginId) const;

signals:
    // A panel opened or closed (also: hidden to be kept).
    void changed();

private:
    static QWindow *guessOpener();
    bool openWindow(const QString &pluginId);
    void place(QQuickView *w, const QString &pluginId, const QJsonObject &size);
    Fit fitFor(const QQuickView *w, const QString &pluginId, const QJsonObject &size, const QRect &free) const;
    void refit(const QString &pluginId, bool regrow);
    void scheduleRefit(bool regrow);
    void watchScreen(QScreen *screen);

    // The screen each open (or kept) panel was placed on, and its manifest size.
    QHash<QString, QPointer<QScreen>> m_homes;
    QHash<QString, QJsonObject> m_sizes;
    // Fitting again once a burst of screen or text-size changes settles.
    QTimer m_refit;
    bool m_regrow = false;

    // The bar each open panel was opened from.
    QHash<QString, QPointer<QWindow>> m_openers;
    // The item each panel was last opened from, on the screen (none: by a
    // key or a command).
    QHash<QString, QRect> m_from;
    const PluginRegistry &m_plugins;
    QQmlEngine *m_engine;
    QHash<QString, QPointer<QQuickView>> m_windows;
    // Closed panels with "keep", hidden until they open again.
    QHash<QString, QPointer<QQuickView>> m_kept;
};
