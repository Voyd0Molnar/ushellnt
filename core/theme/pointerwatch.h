// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QPointF>
#include <QQuickItem> // whole: moc needs a full type for a pointer in a Q_INVOKABLE
#include <QtQml/qqmlregistration.h>

// Where the pointer last was, in global coordinates, whichever of the
// shell's windows heard it. QML singleton `PointerWatch` of UShellNT.Theme.
//
// A popup in its own window (Popup.Window: a Qt::Popup window; Windows
// captures the mouse for it) takes the pointer's moves for itself while it
// is open: the bar under it never hears the pointer leave a button, whose
// hover then stays on. What a card that closes "when the pointer has left"
// asks instead (the apps' thumbnail strip):
//
//   if (PointerWatch.known() && !PointerWatch.over(card.background, 2)) ...
//
// Functions, no bindable properties: nothing re-evaluates on every move.
//
// One place for the whole process, heard from start() on: the theme calls
// it when it is made, before any bar shows. The QML singleton is made only
// when a card first asks, which was after the pointer's last move in a
// test (VM runs 19 and 23: hoverOpensTheStrip - the strip never learnt the
// pointer had left).
class PointerWatch : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PointerWatch(QObject *parent = nullptr);

    // Starts hearing the pointer (once; nothing before the application
    // object exists - the singleton asks again when it is made).
    static void start();

    // A move, press or window entry seen since start().
    Q_INVOKABLE bool known() const;
    Q_INVOKABLE QPointF position() const;
    // Is the pointer's last place on `item` (its scene rectangle, `margin`
    // pixels larger on every side)? False when not known or no item.
    Q_INVOKABLE bool over(QQuickItem *item, qreal margin = 0) const;

    // A click past an open card (a Popover; `card` is its background): it
    // closes the card - and is passed on, once the card is gone, to the
    // shell's window it was meant for. An open popup takes the clicks over
    // the shell's other windows (their release at least), so with the
    // calendar open a click on the Control Center's button only closed the
    // calendar (0.1.0.4, seen every time). Not for a left click on
    // `opener`, the widget the card belongs to: that one closes it, and
    // passed on would open it again. Null: none, every click is passed on.
    // Whole clicks and a finger's taps only, no drags, swipes or holds. Said
    // again on every opening.
    Q_INVOKABLE void passClicks(QQuickItem *card, QQuickItem *opener);

    // A TouchHold answered this finger: the right click Windows makes of
    // the same hold as the finger goes up is not for the shell, nor is the
    // finger's lifting for the menu it opened. Until the next finger. (The
    // left click Windows makes of a tap never is for the shell.)
    Q_INVOKABLE void holdTaken();

    // For the tests: a place as if the pointer had moved there.
    static void setPosition(const QPointF &global);
};
