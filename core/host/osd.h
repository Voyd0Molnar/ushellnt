// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QTimer>

class QQmlEngine;
class QQuickView;
class QScreen;
namespace ScreenPlace {
class Follower;
}

// The shell's own on-screen display for volume and brightness (ROADMAP
// 0.8), and the microphone's key (showMicrophone): when audio/1 or
// brightness/1 says the value changed - a hardware key, the mouse wheel on
// a bar, another app - a small themed card shows
// on the screen under the pointer for a moment. It never takes the focus
// and lets clicks through; with reduced motion it appears without a fade.
//
// It listens only to services the shell already uses - a volume widget, a
// card - and never starts a provider of its own (lightness).
//
// The QML (qml/Osd.qml) watches the services and calls back with what to
// show; it lets the first values after a (re)connection pass, so a start
// or a new device shows nothing. Nothing shows while the Control Center
// is open (its sliders say it already).
//
// Where: the layout's "osd": "bottom" (default elsewhere), "top" (default
// on Windows) or "off". On Windows, the system's own volume and
// brightness flyout also shows for the hardware keys and there is no
// supported way to turn it off; Windows 11 puts it at the bottom of the
// screen, so ours goes to the top there rather than on top of it.
class Osd : public QObject
{
    Q_OBJECT

public:
    Osd(QQmlEngine *engine, QObject *parent = nullptr);
    ~Osd() override;

    // "bottom", "top" or "off" (anything else: the platform's default).
    void setPlace(const QString &place);
    QString place() const { return m_place; }
    // How long it stays (tests make it short).
    void setTimeout(int ms) { m_hide.setInterval(ms); }

    // Its window and QML, made now if they were not yet: the host asks once
    // the bars' first frame is out, show() at the latest.
    void prepare();
    bool prepared() const { return m_view != nullptr; }
    // The window (for the tests), prepared first: hidden while nothing shows.
    QQuickView *window();
    // Shown, as the window manager knows it.
    bool isShowing() const;

    static QString defaultPlace();

    // The microphone muted or back for every app (the microphoneMute key,
    // Host::microphone): "Microphone muted" / "Microphone on", said to
    // Narrator too. Also while the Control Center is open (it has no
    // microphone switch to say it).
    void showMicrophone(bool muted, const QString &name);

    // Placed again where it belongs while it shows (its screen changed size,
    // free area or scale); the screen it is on left: it just goes - it says
    // something only for a moment (ScreenPlace). Tests call both.
    void followScreen();
    void screenLeft();
    ScreenPlace::Follower *follower() const { return m_follower; }

private slots:
    void show(const QString &kind, double value, bool muted, const QString &label);

private:
    QQmlEngine *m_engine = nullptr;
    QQuickView *m_view = nullptr;
    QTimer m_hide;
    QString m_place;
    ScreenPlace::Follower *m_follower = nullptr;

    void placeOn(QScreen *screen);
};
