// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// Kiosk mode's way out (Ctrl+Alt+Shift+K): the administrator's code. A
// few wrong codes in a row and it waits (30 s, then twice as long).
Rectangle {
    id: box
    objectName: "kioskExit"
    Accessible.role: Accessible.Dialog
    Accessible.name: qsTr("Leave kiosk mode")
    implicitWidth: 320
    implicitHeight: column.implicitHeight + 32
    radius: Theme.metrics.radiusSmall
    color: Theme.colors.card
    border.color: Theme.colors.surfaceBorder

    Column {
        id: column
        anchors.centerIn: parent
        width: parent.width - 32
        spacing: 10

        Text {
            width: parent.width
            text: qsTr("Leave kiosk mode")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(15 * Theme.textScale)
            font.bold: true
        }
        TextField {
            id: code
            objectName: "code"
            width: parent.width
            echoMode: TextInput.Password
            placeholderText: qsTr("Administrator's code")
            focus: true
            onAccepted: leave.clicked()
            Keys.onEscapePressed: Shell.cancelKioskExit()
        }
        Text {
            id: why
            objectName: "why"
            width: parent.width
            visible: text !== ""
            onTextChanged: if (text !== "") Accessible.announce(text)
            wrapMode: Text.WordWrap
            color: Theme.colors.text
            opacity: 0.8
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Row {
            anchors.right: parent.right
            spacing: 8
            Button {
                text: qsTr("Cancel")
                onClicked: Shell.cancelKioskExit()
            }
            Button {
                id: leave
                objectName: "leave"
                text: qsTr("Leave")
                highlighted: true
                onClicked: {
                    why.text = Shell.leaveKiosk(code.text)
                    code.text = ""
                }
            }
        }
    }
}
