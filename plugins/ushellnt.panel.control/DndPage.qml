// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Do not disturb tile's page: on or off, on for an hour, until
// tomorrow morning or until the user turns it off (the shell's "dnd"
// mode: its notifications kept in the centre); a mode with an end says
// when it ends. Windows' own do not disturb cannot be set by other apps:
// one sentence says what Windows does now, and a link opens its page.
Item {
    id: page
    objectName: "dndPage"
    implicitHeight: column.implicitHeight

    readonly property bool on: Shell.mode === "dnd"
    readonly property bool timed: Shell.mode !== "" && Shell.modeUntil && !isNaN(Shell.modeUntil.getTime())
    // A time as the user's locale writes it, without seconds.
    function hm(date) { return Qt.formatTime(date, Qt.locale().timeFormat(Locale.ShortFormat).replace(/[:.]ss/, "")) }
    function dayHm(date) { return Qt.formatDateTime(date, Qt.locale().dateTimeFormat(Locale.ShortFormat).replace(/[:.]ss/, "")) }
    // Tomorrow at 8:00, the end of "until tomorrow".
    function tomorrowMorning() {
        const d = new Date()
        d.setDate(d.getDate() + 1)
        d.setHours(8, 0, 0, 0)
        return d
    }
    // Read when the page shows and when a mode changes, not polled.
    property var notifState: ({})
    function refresh() { notifState = Shell.windowsFocus() }
    Component.onCompleted: refresh()
    Connections {
        target: Shell
        function onModeChanged() { page.refresh() }
    }

    ColumnLayout {
        id: column
        width: page.width
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: page.on ? qsTr("On") : qsTr("Off")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
            }
            Switch {
                objectName: "dndSwitch"
                focus: true
                checked: page.on
                onToggled: Shell.setMode(checked ? "dnd" : "")
                Accessible.name: qsTr("Do not disturb")
            }
        }
        Text {
            objectName: "modeUntil"
            Layout.fillWidth: true
            visible: page.on && page.timed
            text: visible ? qsTr("Ends by itself at %1").arg(Shell.modeUntil.toDateString() === new Date().toDateString()
                                                                    ? page.hm(Shell.modeUntil) : page.dayHm(Shell.modeUntil)) : ""
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }

        Text {
            Layout.topMargin: 4
            text: qsTr("Turn on").toUpperCase()
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(10.5 * Theme.textScale)
            font.weight: Font.DemiBold
            font.letterSpacing: 1
        }
        Repeater {
            model: [
                { id: "dndHour", text: qsTr("For 1 hour") },
                { id: "dndTomorrow", text: qsTr("Until tomorrow, %1").arg(page.hm(page.tomorrowMorning())) },
                { id: "dndOn", text: qsTr("Until I turn it off") }
            ]
            delegate: ItemDelegate {
                required property var modelData
                objectName: modelData.id
                Layout.fillWidth: true
                text: modelData.text
                onClicked: {
                    if (modelData.id === "dndHour")
                        Shell.setModeUntil("dnd", new Date(Date.now() + 3600 * 1000))
                    else if (modelData.id === "dndTomorrow")
                        Shell.setModeUntil("dnd", page.tomorrowMorning())
                    else
                        Shell.setMode("dnd")
                }
                background: Rectangle {
                    radius: 8
                    color: parent.down ? Qt.alpha(Theme.colors.text, 0.1)
                                       : parent.hovered ? Qt.alpha(Theme.colors.text, 0.06) : Theme.colors.card
                    border.width: parent.visualFocus ? Theme.metrics.focusWidth : 0
                    border.color: Theme.colors.accent
                }
            }
        }

        Text {
            objectName: "windowsFocus"
            Layout.fillWidth: true
            Layout.topMargin: 4
            text: qsTr("Windows' notifications: %1").arg(page.notifState.text || "")
            wrapMode: Text.Wrap
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11.5 * Theme.textScale)
        }
        LinkButton {
            objectName: "focusSettings"
            text: qsTr("Do not disturb settings…")
            onClicked: Shell.openSystemSettings("focus")
        }
    }
}
