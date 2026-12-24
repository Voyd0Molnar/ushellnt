// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "appbar.h"

#include <QColor>
#include <QElapsedTimer>
#include <QRegion>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>

#include <functional>

class QQuickWindow;

// A bar that slides out of the way (the layout's "mode": "autohide", or
// "Hide automatically" under Tweaks in the bar's card). Hidden, its window
// stays where it is, at its size, but only a strip of kHotEdge pixels along
// the screen edge is left of it (a window mask, so the windows under the
// rest get the clicks) and its content is moved off that edge. The pointer
// resting on the strip for kShowDelay brings it back; kHideDelay after the
// pointer left it goes again - unless something holds it:
//
// - a popover or menu of the bar is open (a visible window whose transient
//   parent is the bar);
// - a panel opened from the bar is open (Control Center, the task manager:
//   Panels::holds()); the hide delay starts again when it closes;
// - the bar has the keyboard (Win+T, Win+B: BarFocus);
// - edit mode is on;
// - peek(): an app asks for attention, for a moment.
//
// Over a full-screen app the bar is not even a strip (Surface hides the
// window): only the pointer pressed against that edge for
// kFullscreenPress brings it, polled while a full-screen app is on.
//
// The slide takes Theme.motion.normal; with animations off (reduced motion,
// Game mode) it jumps.
class AutoHide : public QObject
{
    Q_OBJECT

public:
    static constexpr int kHotEdge = 2;           // px left on screen while hidden
    static constexpr int kShowDelay = 150;       // ms on the strip before it comes
    static constexpr int kHideDelay = 600;       // ms after the pointer left
    static constexpr int kFullscreenPress = 400; // ms against the edge over a full-screen app
    static constexpr int kPeekTime = 1500;       // ms an attention peek lasts

    AutoHide(QQuickWindow *window, AppBar::Edge edge, QObject *parent = nullptr);
    ~AutoHide() override;

    void setEnabled(bool on);
    bool enabled() const { return m_enabled; }
    // Out (or coming out): the bar can be seen. Always true while disabled.
    bool shown() const { return !m_enabled || m_wantShown; }
    // 0: fully out, 1: slid away to the strip.
    double offset() const { return m_offset; }

    // The window's Enter and Leave (Surface::event); tests call them.
    void pointerEntered();
    void pointerLeft();
    // Out for a moment (an app asks for attention), then back unless held.
    void peek(int ms = kPeekTime);
    // A full-screen app on this bar's screen opened or closed.
    void setFullscreen(bool on);
    // Whether something holds the bar out now (see the class comment).
    bool held() const;
    // A hold may have begun or ended (edit mode on or off): out at once if
    // held, else away after the delay.
    void reconsider();
    // The bar's size or place changed: the mask and the content again.
    void reapply();
    // The mask while it is out and not sliding (empty: the whole window).
    // A dock whose window is taller than its strip (Surface's overhang)
    // takes clicks on the strip only, until its icons grow over the rest.
    void setRestMask(const QRegion &mask);
    QRegion restMask() const { return m_restMask; }
    // The window mask while away: the strip along `edge` of a w x h bar.
    static QRegion hotStrip(AppBar::Edge edge, int w, int h);
    // The window mask while it slides away, `offset` of the way (0..1): the
    // part of the bar still on screen, and the strip - the band it left
    // already lets the clicks through to the windows below.
    static QRegion slideMask(AppBar::Edge edge, int w, int h, double offset);

    // Nothing to show: a mode (Cinema) hid the bar.
    std::function<bool()> blocked;
    // What else holds it out (Surface: edit mode).
    std::function<bool()> extraHold;
    // A test stands in for the pointer polled over a full-screen app (real
    // cursor otherwise): whether it is against the bar's edge now.
    std::function<bool()> pointerAtEdge;

signals:
    void shownChanged();
    // Over a full-screen app: the window is to be shown (true, on top) or
    // hidden again (false). Surface does it.
    void fullscreenReveal(bool show);

private:
    void setWantShown(bool shown, bool animate = true);
    void apply();
    void hideTimeout();
    void pollEdge();
    bool pointerInside() const;
    bool cursorAtEdge() const;
    int duration() const;

    QPointer<QQuickWindow> m_window;
    AppBar::Edge m_edge;
    bool m_enabled = false;
    bool m_wantShown = true;
    bool m_inside = false;
    bool m_fullscreen = false;
    bool m_revealed = false; // shown over a full-screen app
    double m_offset = 0;
    QRegion m_restMask;
    bool m_faint = false;  // the window cleared with alpha 1 while away
    QColor m_savedColor;   // its colour before that
    QTimer m_showTimer;
    QTimer m_hideTimer;
    QTimer m_peekTimer;
    QTimer m_edgePoll;
    QElapsedTimer m_pressed; // against the edge since (full-screen app)
    QVariantAnimation m_slide;
};

// windows/1's attentionRequested (an app flashing its button) turned into a
// peek of the auto-hidden bars that show the apps: Host connects the
// replica's signal to the slot (by name: the replica is only a QObject here).
class AttentionRelay : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

public slots:
    void attentionRequested(quint64 windowId);

signals:
    void attention(quint64 windowId);
};
