// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "layout.h"

#include <QObject>
#include <QTimer>

#include <functional>

class QQmlEngine;
class QQuickView;
class QScreen;
namespace ScreenPlace {
class Follower;
}

// Safe apply (ROADMAP 0.5): a change that could leave the user stranded -
// a whole preset, the bars moved to another monitor, a scene - is shown at
// once with a small bar, "<what> · Keep · Back (15)", in its own window at
// the top of the screen under the pointer (the bars may be what changed,
// or gone). Enter keeps, Esc goes back; without an answer it goes back by
// itself when the time is up. The bar takes the keyboard only when no
// full-screen app is on that screen, so a game or a presentation never
// loses its focus to it.
// One trial at a time: a new one keeps the one before - unless it has the
// same `key` (the same bar moved again): then it is one trial, the first
// `back` stays and the countdown starts again.
// A trial may name the screens it is about (a bar moved from one monitor
// to another), by their stable identity (ScreenSpec: serial, model, place -
// never Qt's screen order). Then its bar shows on the first of them that is
// connected - where the change went, so where the user looks - and when
// Windows' arrangement changes while it counts (a monitor unplugged, the
// lid closed, Remote Desktop) it counts on as long as they are all still
// there; once one of them is gone it goes back, with a notice saying so.
// Going back never strands a bar on a monitor that is gone: that is the
// `back` function's part (Shell::screensOnTrial shows it on the main screen
// meanwhile).
class Trial : public QObject
{
    Q_OBJECT

public:
    explicit Trial(QQmlEngine *engine, QObject *parent = nullptr);
    ~Trial() override;
    static Trial *instance();

    // Starts a trial of `description`; `back` undoes the change. A `back`
    // should put back only what the change set and is still so: what the
    // user changed meanwhile stays.
    void start(const QString &description, std::function<void()> back, int seconds = 15,
               const QString &key = QString(), const QList<ScreenSpec> &screens = {});
    void keep();
    void revert();

    bool active() const { return bool(m_back); }
    int secondsLeft() const { return m_left; }
    QString description() const { return m_description; }
    QString key() const { return m_key; }
    // The screens the trial is about (empty: none in particular).
    QList<ScreenSpec> screens() const { return m_screens; }
    // The screen its bar is on, while it shows (tests).
    QScreen *screen() const;
    // Checks the screens now rather than after the arrangement settles
    // (tests; Windows sends several changes in a burst).
    void checkScreens();
    // The monitors connected now (Surface::screenInfos). Tests stand in for
    // it: offscreen, a screen can be neither plugged in nor unplugged.
    QList<ScreenInfo> connectedScreens() const;
    void setConnectedScreens(std::function<QList<ScreenInfo>()> source) { m_connected = std::move(source); }
    // The bar's window (tests), and whether it took the keyboard.
    QQuickView *window() const { return m_bar; }
    bool takesKeys() const { return m_takesKeys; }
    // Placed again while it shows (ScreenPlace::Follower calls it; tests too).
    void followScreen();

signals:
    void changed();
    // A new trial began (not each second of its countdown): said once to a
    // screen reader.
    void started();

private:
    void tick();
    void finish();
    void place();
    void placeOn(QScreen *screen);
    QScreen *screenToShowOn() const;

    QQmlEngine *m_engine;
    QQuickView *m_bar = nullptr;
    ScreenPlace::Follower *m_follower = nullptr;
    QTimer m_timer;
    QTimer m_screensSettle; // after the last screen change of a burst
    QList<ScreenSpec> m_screens;
    std::function<QList<ScreenInfo>()> m_connected;
    std::function<void()> m_back;
    QString m_description;
    QString m_key;
    int m_left = 0;
    bool m_takesKeys = false;
};
