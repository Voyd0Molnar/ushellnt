// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_resilience: harmless until `spin` is set, then a timer runs a loop
// that never ends - as a plugin's bug would - and freezes every bar until
// the watchdog stops it.
Item {
    id: root
    objectName: "endless"
    implicitWidth: 16
    implicitHeight: 16

    property var settings: ({})
    property bool spin: false
    property int turns: 0

    Timer {
        interval: 10
        running: root.spin
        onTriggered: {
            for (;;)
                root.turns = root.turns + 1
        }
    }
}
