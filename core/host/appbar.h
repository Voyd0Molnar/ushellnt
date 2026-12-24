// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QRect>

class QScreen;
class QWindow;

// Reserves a strip along one edge of one screen, so maximised windows stop
// at it. On Windows this is an AppBar (SHAppBarMessage); elsewhere it only
// places the window for now (layer-shell comes with the Linux port).
//
// What the prototypes showed (prototypes/win32/README.md):
// - every ABM_SETPOS causes an ABN_POSCHANGED, so the position is set again
//   only when the rectangle really changed;
// - a window destroyed without ABM_REMOVE keeps its space until the next
//   AppBar message, so remove() runs on close, end of session and quit.
//
// AppBars are Explorer's: with no Explorer (core/host/noexplorer.h) nobody
// answers SHAppBarMessage, and a maximised window would lie under the bars,
// its buttons out of reach. Then the bars share each monitor's edges among
// themselves (strips()) and set its work area (SPI_SETWORKAREA, for this
// session only) - and give it back as they go. With Explorer there the
// work area is never touched.
class AppBar : public QObject
{
    Q_OBJECT

public:
    enum Edge { Left, Top, Right, Bottom };

    AppBar(QWindow *window, Edge edge, bool reserve, QObject *parent = nullptr);
    ~AppBar() override;

    // Thickness in device-independent pixels; places the window again.
    void setThickness(int thickness);
    // Room past the strip, towards the middle of the screen, in
    // device-independent pixels: the window is that much larger than what
    // it reserves (a dock's icons grow over the desktop). 0: none.
    void setOverhang(int overhang);
    int overhang() const;
    // Takes its edge (again): on its screen, at its thickness, topmost.
    void place();
    // The screen it holds its edge on. Unset: the one the window is on
    // now. Set (Surface: the screen it was built for), place() puts the
    // window back there and at that screen's scale, wherever Windows or Qt
    // moved it - a monitor rearranged, or one about to leave.
    void setScreen(QScreen *screen);
    QScreen *screen() const;
    // Gives its edge back (hidden by a mode, closing); place() takes it again.
    void remove();
    // Whether it holds its edge now (placed and not removed since).
    bool placedNow() const;

    // How it holds its edge (the layout's "mode" changed in place): with
    // `reserve` maximised windows stop at it; with `autoHide` it is the
    // edge's auto-hide bar (ABM_SETAUTOHIDEBAREX) and reserves nothing, as
    // Windows' own auto-hidden taskbar. Given back and taken again if held.
    void setMode(bool reserve, bool autoHide);
    // Whether it takes space from maximised windows now (held, reserving).
    bool reservingNow() const;
    // Whether it is registered as its edge's auto-hide bar now. Off Windows
    // (tests): held in auto-hide mode.
    bool autoHideNow() const;

    // What Explorer starting again (TaskbarCreated) does: every AppBar
    // registration is gone, so a bar that held its edge takes it again; one
    // given back (hidden by a mode) stays so. The native message lands here;
    // tests call it directly.
    void explorerRestarted();
    // Explorer went away or came back: every bar that holds its edge takes
    // it again, by the AppBar API or without it.
    static void placeAll();
    // Without Explorer nobody sends ABN_FULLSCREENAPP either: the window in
    // front covers its whole screen (`on`), or no longer does.
    static void foregroundFullscreen(bool on);

    // One monitor's reserving bars, in the order they came, without Explorer:
    // where each goes - the top and bottom ones across the whole edge, the
    // side ones between them, two on one edge one after the other - and in
    // `room` what is left for windows.
    struct Strip
    {
        Edge edge;
        int thickness;
    };
    static QList<QRect> strips(const QRect &screen, const QList<Strip> &bars, QRect *room);
    // What ABN_FULLSCREENAPP does: a full-screen app opened (`on`) or closed;
    // `onThisScreen` - it is on this bar's monitor (only that bar hides).
    void notifyFullscreen(bool on, bool onThisScreen = true);
    bool fullscreen() const;

signals:
    // A fullscreen app opened or closed on this bar's screen.
    void fullscreenChanged(bool fullscreen);

private:
    class Private;
    Private *d;
};
