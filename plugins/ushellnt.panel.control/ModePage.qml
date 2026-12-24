// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Mode tile's page: the modes that give everything back (Modes), one
// choice each; the one on has the accent, a second click ends it. Under
// them one sentence on what the chosen mode does (Modes), and when it
// ends; each puts everything back when it ends.
Item {
    id: page
    objectName: "modePage"
    implicitHeight: column.implicitHeight

    // Windows lets its presentation settings, which keep its notifications
    // back, only on laptops (or the user has them on already).
    readonly property bool windowsWaits: {
        const focus = Shell.windowsFocus()
        return focus.canHold === true || focus.state === "presentation"
    }
    readonly property var modes: [
        { id: "cinema", name: qsTr("Cinema"), says: qsTr("Cinema: the docks step aside, the screen stays on.") },
        { id: "game", name: qsTr("Game"), says: qsTr("Game: no animations, full power, widgets that poll wait.") },
        { id: "presentation", name: qsTr("Presentation"),
          says: windowsWaits ? qsTr("Presentation: Windows' notifications and screen saver off, the screen stays on.")
                             : qsTr("Presentation: the shell's notifications wait, the screen stays on. Windows' own still show: turn on its do not disturb.") }
    ]
    readonly property var current: modes.find(m => m.id === Shell.mode) || null
    readonly property bool timed: Shell.mode !== "" && Shell.modeUntil && !isNaN(Shell.modeUntil.getTime())

    ColumnLayout {
        id: column
        width: page.width
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: page.modes
                delegate: AbstractButton {
                    id: choice
                    required property var modelData
                    required property int index
                    objectName: "mode:" + modelData.id
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    implicitHeight: Math.round(56 * Theme.textScale)
                    focus: index === 0
                    checkable: true
                    checked: Shell.mode === modelData.id
                    text: modelData.name
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.name
                    onClicked: Shell.setMode(Shell.mode === modelData.id ? "" : modelData.id)
                    background: Rectangle {
                        radius: 10
                        color: choice.checked ? Qt.alpha(Theme.colors.accent, 0.18)
                                              : choice.hovered ? Qt.alpha(Theme.colors.text, 0.06) : Theme.colors.card
                        border.width: choice.checked || choice.visualFocus ? 1.5 : 1
                        border.color: choice.checked || choice.visualFocus ? Theme.colors.accent : Theme.colors.surfaceBorder
                    }
                    contentItem: Text {
                        text: choice.text
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                        font.weight: choice.checked ? Font.DemiBold : Font.Normal
                    }
                }
            }
        }
        Text {
            objectName: "modeSays"
            Layout.fillWidth: true
            text: page.current ? page.current.says : qsTr("No mode is on.")
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11.5 * Theme.textScale)
        }
        Text {
            objectName: "modeUntil"
            Layout.fillWidth: true
            visible: page.current !== null && page.timed
            text: visible ? qsTr("Ends by itself at %1").arg(Qt.formatDateTime(Shell.modeUntil, Qt.locale().dateTimeFormat(Locale.ShortFormat).replace(/[:.]ss/, ""))) : ""
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11.5 * Theme.textScale)
        }
        LinkButton {
            objectName: "nightLightSettings"
            visible: Shell.mode === "cinema"
            text: qsTr("Night light settings…")
            onClicked: Shell.openSystemSettings("nightlight")
        }
    }
}
