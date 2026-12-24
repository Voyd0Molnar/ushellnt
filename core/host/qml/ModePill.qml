// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import UShellNT.Theme

// Shown while a mode hides every bar, and in a presentation: which mode
// is on, and a click ends it. In a presentation it is also a timer: a click
// on the time starts it again.
Rectangle {
    id: pill
    objectName: "modePill"
    implicitWidth: row.implicitWidth + 28
    implicitHeight: 30
    radius: height / 2
    color: Theme.colors.card
    border.color: Theme.colors.surfaceBorder
    opacity: hover.hovered ? 1 : 0.75

    readonly property string mode: Shell.mode
    readonly property bool timed: mode === "presentation"
    property date now: new Date()
    readonly property int seconds: timed && Shell.modeSince ? Math.max(0, Math.floor((now - Shell.modeSince) / 1000)) : 0
    readonly property string elapsed: {
        const h = Math.floor(seconds / 3600), m = Math.floor(seconds / 60) % 60, s = seconds % 60
        const two = n => (n < 10 ? "0" : "") + n
        return (h > 0 ? h + ":" + two(m) : two(m)) + ":" + two(s)
    }

    // The presentation's timer counts while someone can see it; back
    // (unlocked, the displays lit), it reads the time at once.
    Timer {
        interval: 1000
        repeat: true
        running: pill.timed && !Shell.unseen
        onTriggered: pill.now = new Date()
        onRunningChanged: if (running) pill.now = new Date()
    }
    HoverHandler { id: hover }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 0
        Text {
            text: (pill.mode === "cinema" ? qsTr("Cinema") : pill.mode === "game" ? qsTr("Game")
                   : pill.mode === "presentation" ? qsTr("Presentation") : pill.mode) + "  ·  "
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Text {
            objectName: "time"
            visible: pill.timed
            text: pill.elapsed + "  ·  "
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
            font.features: { "tnum": 1 }
            // The pill never takes the keyboard (it must not steal it from a
            // presentation): Narrator reaches these through its press action;
            // the keyboard ends a mode in the Control Center's Modes card.
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Restart the timer, %1").arg(pill.elapsed)
            Accessible.onPressAction: { Shell.restartModeTimer(); pill.now = new Date() }
            TapHandler {
                onTapped: {
                    Shell.restartModeTimer()
                    pill.now = new Date()
                }
            }
        }
        Text {
            objectName: "end"
            text: qsTr("End")
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("End the mode")
            Accessible.onPressAction: Shell.setMode("")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
            TapHandler { onTapped: Shell.setMode("") }
        }
    }
}
