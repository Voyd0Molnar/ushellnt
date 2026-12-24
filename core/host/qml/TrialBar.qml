// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// Safe apply: what was just changed, Keep, Back - and the seconds until
// it goes back by itself. Enter keeps, Esc goes back (when the bar has the
// keyboard: not over a full-screen app).
Rectangle {
    id: bar
    objectName: "trialBar"
    focus: true
    Accessible.role: Accessible.AlertMessage
    Accessible.name: Shell.trialText
    Accessible.description: qsTr("Enter keeps it, Esc goes back")
    // Said once when a trial begins - not each second of the countdown
    // (Shell.trialChanged comes every second; trialStarted once).
    Connections {
        target: Shell
        function onTrialStarted() {
            Qt.callLater(bar.sayIt)
        }
    }
    function sayIt() {
        if (!Shell.trialActive || !bar.Window.window || !bar.Window.window.visible)
            return
        bar.forceActiveFocus()
        if (typeof bar.Accessible.announce === "function")
            bar.Accessible.announce(qsTr("%1. Enter keeps it, Esc goes back; back by itself in %2 seconds.")
                                    .arg(Shell.trialText).arg(Shell.trialSeconds))
    }
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            Shell.keepTrial()
            event.accepted = true
        } else if (event.key === Qt.Key_Escape) {
            Shell.revertTrial()
            event.accepted = true
        }
    }
    // Added up here: a Row knows its own width only once it is drawn, and the
    // window is placed before that.
    // Whole pixels, as a window is.
    implicitWidth: Math.ceil(what.implicitWidth + keep.implicitWidth + back.implicitWidth + 2 * row.spacing + 24)
    implicitHeight: Math.ceil(row.implicitHeight + 16)
    radius: Theme.metrics.radiusSmall
    color: Theme.colors.card
    border.color: Theme.colors.surfaceBorder

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 10
        Text {
            id: what
            anchors.verticalCenter: parent.verticalCenter
            text: Shell.trialText
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
        }
        Button {
            id: keep
            objectName: "keep"
            text: qsTr("Keep")
            Accessible.name: qsTr("Keep: %1").arg(Shell.trialText)
            highlighted: true
            focusPolicy: Qt.NoFocus
            onClicked: Shell.keepTrial()
        }
        Button {
            id: back
            objectName: "back"
            focusPolicy: Qt.NoFocus
            text: qsTr("Back (%1)").arg(Shell.trialSeconds)
            Accessible.name: qsTr("Back: as it was before")
            onClicked: Shell.revertTrial()
        }
    }
}
