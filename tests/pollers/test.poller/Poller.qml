// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT

// tst_modes: polls like the weather and calendar widgets - a tick does the
// work unless Shell.quiet (Game mode), where it is only noted; when quiet
// ends the missed work is done once.
Item {
    id: root
    objectName: "poller"
    implicitWidth: 16
    implicitHeight: 16

    property var settings: ({})
    property int polls: 0       // work done
    property int caughtUp: 0    // done once after quiet ended
    property bool missed: false

    Timer {
        interval: 50; running: true; repeat: true
        onTriggered: Shell.quiet ? root.missed = true : root.polls++
    }
    Connections {
        target: Shell
        function onModeChanged() {
            if (!Shell.quiet && root.missed) {
                root.missed = false
                root.polls++
                root.caughtUp++
            }
        }
    }
}
