// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_hostile: harmless until `storm` is set, then a timer throws on
// every tick - an error without end, as a plugin's bug would.
Item {
    id: root
    objectName: "storm"
    implicitWidth: 16
    implicitHeight: 16

    property var settings: ({})
    property bool storm: false
    property int thrown: 0

    Timer {
        interval: 1
        repeat: true
        running: root.storm
        onTriggered: {
            root.thrown = root.thrown + 1
            throw new TypeError("storm " + root.thrown)
        }
    }
}
