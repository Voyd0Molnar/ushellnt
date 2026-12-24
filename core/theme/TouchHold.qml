// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// A finger held on a touch screen: the right click it stands for, as on
// Windows. `held(position)` comes once the finger has stayed put for the
// system's press-and-hold time, at the point in the parent's coordinates.
// A mouse or a pen never sets it off: their clicks stay as they were.
//
//   TouchHold { onHeld: p => menu.popup(parent, p.x, p.y) }
//
// It only watches (a passive grab): a tap, a drag or a flick under it goes
// on as before, and a TapHandler beside it gives no tap after a hold. A
// MouseArea beside it does click on the release, so it checks `fired`
// (true from the hold until the next press):
//
//   TouchHold { id: hold; onHeld: p => openMenu(p) }
//   MouseArea { onClicked: if (!hold.fired) open() }
//
// Windows makes a right click of its own of every hold, as the finger goes
// up: PointerWatch keeps it from the shell once a TouchHold has answered,
// or it would close the menu just opened (and open another one).
TapHandler {
    id: hold
    objectName: "touchHold"
    signal held(point position)
    property bool fired: false
    acceptedDevices: PointerDevice.TouchScreen
    acceptedButtons: Qt.LeftButton
    gesturePolicy: TapHandler.DragThreshold
    onPressedChanged: if (pressed) fired = false
    onLongPressed: {
        fired = true
        PointerWatch.holdTaken()
        held(point.position)
    }
}
