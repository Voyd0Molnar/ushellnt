// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The VPN (office/1): a padlock, closed and green while a connection is up,
// open and grey when none is. A click lists the user's VPN connections
// with Connect / Disconnect (Windows asks for what it needs itself). No room
// without any VPN connection.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var office: Services.get("office", 1)
    readonly property bool ready: office !== null && office.available
    readonly property var vpns: ready && office.vpns ? office.vpns : []
    readonly property var connected: vpns.filter(v => v.state === "connected")
    readonly property bool connecting: vpns.some(v => v.state === "connecting")
    readonly property string tip: connected.length > 0 ? qsTr("VPN: %1").arg(connected.map(v => v.name).join(", "))
                                : connecting ? qsTr("VPN: connecting…") : qsTr("VPN: not connected")

    visible: vpns.length > 0
    implicitWidth: visible ? 30 : 0
    implicitHeight: visible ? 24 : 0

    // A padlock: closed while connected.
    Item {
        id: lock
        objectName: "vpnLock"
        readonly property bool closed: root.connected.length > 0
        readonly property color tone: closed ? Theme.colors.success : root.connecting ? Theme.colors.warning : Theme.colors.textSecondary
        anchors.centerIn: parent
        width: root.compact ? 14 : 16
        height: width * 1.15
        Rectangle { // the shackle
            x: parent.width * 0.2
            y: lock.closed ? 0 : -parent.height * 0.12
            width: parent.width * 0.6
            height: parent.height * 0.6
            radius: width / 2
            color: "transparent"
            border.color: lock.tone
            border.width: 2
            Behavior on y { NumberAnimation { duration: Theme.motion.fast } }
        }
        Rectangle { // the body: hollow while connecting, so it is not only
            // the colour that says so (high contrast has one colour)
            objectName: "vpnBody"
            readonly property bool hollow: root.connecting && !lock.closed
            y: parent.height * 0.42
            width: parent.width
            height: parent.height * 0.58
            radius: 2
            color: hollow ? "transparent" : lock.tone
            border.width: hollow ? 2 : 0
            border.color: lock.tone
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
        objectName: "vpnCard"
        content: Component { ColumnLayout {
            spacing: 8
            Repeater {
                model: root.vpns.length
                delegate: RowLayout {
                    id: entry
                    required property int index
                    readonly property var v: root.vpns[index] || ({ id: "", name: "", state: "" })
                    objectName: "vpn:" + v.id
                    spacing: 12
                    Rectangle {
                        implicitWidth: 8
                        implicitHeight: 8
                        radius: 4
                        color: entry.v.state === "connected" ? Theme.colors.success
                             : entry.v.state === "connecting" ? Theme.colors.warning : Theme.colors.textSecondary
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Layout.minimumWidth: 160
                        Label { text: entry.v.name; color: Theme.colors.text; font.family: Theme.fonts.ui; font.pixelSize: Math.round(13 * Theme.textScale) }
                        Label {
                            text: entry.v.state === "connected" ? qsTr("Connected")
                                : entry.v.state === "connecting" ? qsTr("Connecting…") : qsTr("Not connected")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                    Button {
                        objectName: "vpnButton"
                        text: entry.v.state === "disconnected" ? qsTr("Connect") : qsTr("Disconnect")
                        onClicked: entry.v.state === "disconnected" ? root.office.connectVpn(entry.v.id)
                                                                     : root.office.disconnectVpn(entry.v.id)
                    }
                }
            }
            PopoverLink {
                objectName: "vpnSettings"
                text: qsTr("VPN settings…")
                onClicked: { root.office.openSettings("vpn"); card.close() }
            }
        } }
    }
}
