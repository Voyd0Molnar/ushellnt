// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// Network drives (office/1): a drive in red, with how many, while a mapped
// network drive is disconnected - the morning after the VPN came up late. A
// click lists them with Reconnect. No room while all are connected, unless
// "always" is on (then grey).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var office: Services.get("office", 1)
    readonly property bool ready: office !== null && office.available
    readonly property var drives: ready && office.drives ? office.drives : []
    readonly property var lost: drives.filter(d => !d.connected)
    readonly property string tip: lost.length > 0
        ? qsTr("Disconnected: %1").arg(lost.map(d => d.name + " " + d.remote).join(", "))
        : qsTr("Network drives connected")

    visible: drives.length > 0 && (lost.length > 0 || settings.always === true)
    implicitWidth: visible ? row.implicitWidth + 8 : 0
    implicitHeight: visible ? 24 : 0

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 3
        // A drive: a case with a light.
        Rectangle {
            objectName: "driveIcon"
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 16 : 18
            height: width * 0.6
            radius: 2
            color: "transparent"
            border.width: 2
            border.color: root.lost.length > 0 ? Theme.colors.error : Theme.colors.textSecondary
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 3
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: 3
                radius: 1.5
                color: parent.border.color
            }
            // Lost: struck through, not only red (high contrast has no red).
            Rectangle {
                objectName: "driveLostMark"
                visible: root.lost.length > 0
                anchors.centerIn: parent
                width: parent.width * 1.2
                height: 2
                rotation: -30
                antialiasing: true
                color: parent.border.color
            }
        }
        Text {
            objectName: "lostCount"
            visible: root.lost.length > 1
            anchors.verticalCenter: parent.verticalCenter
            text: root.lost.length
            color: Theme.colors.error
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 11 : 12) * Theme.barTextScale)
            font.bold: true
        }
    }

    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }
    TapHandler { onTapped: card.opened ? card.close() : card.openNear(root) }

    Popover {
        id: card
        objectName: "drivesCard"
        content: Component { ColumnLayout {
            spacing: 8
            Repeater {
                model: root.drives.length
                delegate: RowLayout {
                    id: entry
                    required property int index
                    readonly property var d: root.drives[index] || ({ id: "", name: "", remote: "", connected: true })
                    objectName: "drive:" + d.id
                    spacing: 12
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Layout.minimumWidth: 180
                        Label {
                            text: entry.d.name
                            color: entry.d.connected ? Theme.colors.text : Theme.colors.error
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.bold: !entry.d.connected
                        }
                        Label { text: entry.d.remote; color: Theme.colors.textSecondary; font.family: Theme.fonts.ui; font.pixelSize: Math.round(11 * Theme.textScale) }
                    }
                    Button {
                        objectName: "reconnect"
                        visible: !entry.d.connected
                        text: qsTr("Reconnect")
                        onClicked: root.office.reconnectDrive(entry.d.id)
                    }
                    Label {
                        visible: entry.d.connected
                        text: qsTr("Connected")
                        color: Theme.colors.success
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                }
            }
        } }
    }
}
