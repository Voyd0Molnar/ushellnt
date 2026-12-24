// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QVariantList>
#include <QString>
#include <QTimer>

#include <functional>

class GlobalHotkey;
class QScreen;

// Scratchpads: a key brings a chosen app's window over the work - started
// first when it does not run - and the same key puts it away again (hidden:
// off the screen and the taskbar). From the layout:
//
//   "scratchpads": [
//     { "name": "terminal", "app": "<appId>", "key": "Ctrl+Alt+T",
//       "size": [80, 50], "place": "top" },
//     { "name": "notes", "title": "Notes", "key": "Ctrl+Alt+N" }
//   ]
//
// title: a window whose title has this text (case ignored) - with "app",
// one of that app's windows; alone, any app's window that is open (nothing
// is started then: no window, no scratchpad).
// size: width and height in percent of the screen's free area (60 x 50);
// place: "top" (the default, like a drop-down terminal), "bottom", "left",
// "right" or "center" - on the screen of the active window, else the
// mouse's. Each scratchpad keeps its own window: the first of the app's
// windows that no other scratchpad has. A visible scratchpad that is not in
// front comes to the front; the one in front goes away.
// `ushellnt msg scratchpad <name>` does what its key does (on Linux, the
// desktop's shortcuts run it). Needs windows/1.2 (Windows:
// ushellnt.win.windows). Limit: a window running as administrator cannot be
// moved by a shell that is not.
//
// With windows/1.3 a scratchpad slides in from its screen's edge ("top"
// from above, "left" from the left, ...; "center" rises a little) and back
// out, in Theme.motion.fast (about 120 ms) - the provider moves the window,
// so nothing waits here. No slide while the theme's motion is off (Windows'
// "Animation effects" off, Game mode's animations off) or in a quiet mode
// (Modes::quiet); USHELLNT_SCRATCHPAD_ANIMATION_MS sets the time (0: none,
// as in the tests).
class Scratchpads : public QObject
{
    Q_OBJECT

public:
    // windows: the windows/1 service as the registry gives it (a QML proxy
    // with "replica" and "gate"), or null.
    using Service = std::function<QObject *()>;
    Scratchpads(Service windows, bool hotkeys, QObject *parent = nullptr);
    ~Scratchpads() override;

    // The layout's "scratchpads"; keys registered again when it changed.
    void setConfig(const QJsonArray &config);
    QStringList names() const;
    // The one the host made (for the bars' menu), or null.
    static Scratchpads *instance();
    // For the bars' menu: [{ name, key, what, state }] - state "shown",
    // "away" (put away) or "closed" (not open).
    QVariantList list() const;
    // What its key does. False with *error when it cannot.
    bool toggle(const QString &name, QString *error = nullptr);
    // Puts a shown scratchpad away (in front or not); nothing when it is not shown.
    bool putAway(const QString &name, QString *error = nullptr);
    // For `ushellnt msg scratchpad`: one line per scratchpad.
    QStringList describe() const;

    // Where a scratchpad goes on that screen: physical pixels (public for tests).
    static QRect geometryFor(QScreen *screen, const QString &place, double widthPercent, double heightPercent);
    // Where a slide starts (in) or ends (out) for a window at `target`:
    // just past the screen's edge on the side of `place`; for "center", a
    // little below. Physical pixels (public for tests).
    static QPoint slideEdge(QScreen *screen, const QString &place, const QRect &target);
    // How long a slide takes now, in ms; 0: none.
    static int slideMs();

private:
    struct Pad
    {
        QString name, app, title, key, place;
        double width = 60, height = 50;
        quint64 window = 0;
        GlobalHotkey *hotkey = nullptr;
        QElapsedTimer launched; // started its app, waiting for the window
        int waits = 0;          // toggles put off while the model fills in
    };
    struct Row
    {
        quint64 id = 0;
        QString appId, screen;
        bool hidden = false;
        QString title;
    };

    QObject *replica() const;
    // `filling`: rows the model replica has not filled in yet (no id).
    QList<Row> rows(int *filling = nullptr) const;
    bool owned(quint64 window, const Pad *except) const;
    static bool fits(const Row &row, const Pad &pad);
    void show(Pad &pad, const QList<Row> &rows);
    void putAway(const Pad &pad, const Row &row);
    QString stateOf(const Pad &pad, const QList<Row> &rows) const;
    static QScreen *screenNamed(const QString &name);
    void checkLaunched();

    Service m_windows;
    bool m_hotkeys = false;
    QJsonArray m_config;
    QList<Pad> m_pads;
    QTimer m_wait; // for windows of apps just started
};
