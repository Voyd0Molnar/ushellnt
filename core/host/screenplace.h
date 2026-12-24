// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

#include <functional>

class QScreen;
class QWindow;

// Where the windows that show themselves go - the OSD, a notice, the trial
// line, the mode pill - and keeping them there while they show. They used
// to be placed once, when they appeared: a monitor unplugged, its
// resolution or scale changed, or a bar reserving an edge left them where
// that screen was until they next appeared.
//
// One rule for all of them: a spot of the screen's free area (its
// availableGeometry - the room bars and the taskbar leave), with a margin.
// Logical pixels throughout: Qt keeps the scale per screen.
namespace ScreenPlace {

enum class Spot { TopCenter, BottomCenter, TopRight };

// The window's top-left corner for a window of `size` at `spot` of `area`,
// `margin` in from the edges; kept inside the area when it is too small.
QPoint position(const QRect &area, const QSize &size, Spot spot, int margin);

// The free area of `screen` (tests may say otherwise, see setAreaForTests).
QRect area(QScreen *screen);

// The screen a window should be on now: its own while that is still
// connected, else the main screen; nullptr with no screen at all.
QScreen *screenFor(QWindow *window);

// Moves `window` to `pos` on `screen`. Never activates it: Qt moves a
// window with SWP_NOACTIVATE, and these windows are marked NoActivate.
void moveTo(QWindow *window, QScreen *screen, const QPoint &pos);

// Every follower looks again - the host calls this once its sync after a
// burst of screen changes is done (Host::syncSurfaces), and tests call it
// after setAreaForTests.
void screensSettled();

// Tests: a free area of their own per screen (an offscreen screen never
// changes its own when a bar reserves an edge). Empty function: the real
// one again.
void setAreaForTests(std::function<QRect(QScreen *)> area);

// Keeps one window placed while it shows. `place` puts it where it belongs
// (asked on the window's screen changing size, free area or scale, the
// window moving to another screen, and screensSettled()); `gone` runs when
// the window's screen is unplugged while it shows - by default `place`,
// which then finds the main screen (screenFor). Changes in one burst are
// one call, a moment later.
class Follower : public QObject
{
    Q_OBJECT

public:
    Follower(QWindow *window, std::function<void()> place, std::function<void()> gone = {},
             QObject *parent = nullptr);

    // What the signals call (tests call it too).
    void refresh();
    void screenGone(QScreen *screen);
    // How often it placed the window again (tests).
    int placed() const { return m_placed; }

private:
    void watch(QScreen *screen);
    void queue();

    QPointer<QWindow> m_window;
    QPointer<QScreen> m_screen;
    std::function<void()> m_place;
    std::function<void()> m_gone;
    QList<QMetaObject::Connection> m_screenConnections;
    bool m_queued = false;
    int m_placed = 0;
};

} // namespace ScreenPlace
