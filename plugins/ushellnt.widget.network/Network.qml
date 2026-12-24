// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The network (network/1): how the computer is connected - Wi-Fi bars, a
// wired screen, struck through without a connection, a "!" when it reaches
// no further than the local network or a sign-in page. A click opens the
// quick settings: the Wi-Fi and Bluetooth switches, the Wi-Fi networks in
// reach (looked for only while the card is open) and links to Windows'
// settings.
//
// Joining: a network Windows has a profile for, at once; an open one after
// a warning ("Connect anyway"); a secured one never asks for its key here -
// Windows' own list of networks opens for it. No room without a provider
// (Linux for now).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var service: Services.get("network", 1)
    readonly property bool ready: service !== null && service.available
    readonly property int kind: ready ? service.kind : 0
    readonly property int connectivity: ready ? service.connectivity : 0
    readonly property bool connected: kind !== 0 && connectivity > 0
    readonly property bool limited: connected && connectivity < 3
    readonly property bool metered: ready && connected && service.metered
    readonly property string name: ready && service.name ? service.name : ""
    // Wi-Fi and mobile: 0..5 bars from Windows, drawn as 0..4 (all four when unknown).
    readonly property int bars: !ready || service.signalBars < 0 ? 4 : Math.ceil(service.signalBars * 4 / 5)
    readonly property var networks: ready && service.wifiNetworks ? service.wifiNetworks : []
    readonly property int wifiRadio: ready ? service.wifiRadio : -1
    readonly property int bluetoothRadio: ready ? service.bluetoothRadio : -1

    readonly property string stateText: !connected ? qsTr("Not connected")
                                        : connectivity === 3 ? qsTr("Connected")
                                        : connectivity === 2 ? qsTr("Limited: a sign-in page may be waiting")
                                        : qsTr("No internet")
    readonly property string tip: !connected ? stateText
                                  : (name !== "" ? name + ": " : "") + stateText + (metered ? qsTr(", metered") : "")

    // The open network waiting for "Connect anyway", the one being joined,
    // and what came of the last try.
    property string openAsked: ""
    property string joining: ""
    property string message: ""
    // The card has asked the provider to look for networks.
    property bool watching: false

    visible: ready
    implicitWidth: visible ? glyph.width + 12 + (nameText.visible ? nameText.implicitWidth + 4 : 0) : 0
    implicitHeight: visible ? 24 : 0

    NetworkGlyph {
        id: glyph
        objectName: "networkGlyph"
        anchors.verticalCenter: parent.verticalCenter
        x: 6
        width: root.compact ? 15 : 18
        height: root.compact ? 13 : 16
        wired: root.kind === 1
        connected: root.connected
        limited: root.limited
        bars: root.bars
        tone: Theme.colors.text
    }
    Text {
        id: nameText
        objectName: "networkName"
        visible: root.settings.showName === true && root.name !== ""
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: glyph.right
        anchors.leftMargin: 4
        text: root.name
        elide: Text.ElideRight
        width: Math.min(implicitWidth, 120)
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round((root.compact ? 12 : 13) * Theme.barTextScale)
    }

    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }
    // In kiosk mode only the glyph and its tip: the card changes networks
    // and leads to Settings.
    function keyboardActivate(tile) {
        if (!Shell.kiosk)
            card.opened ? card.close() : card.openNear(root, tile || true)
    }
    TapHandler {
        enabled: !Shell.kiosk
        onTapped: card.opened ? card.close() : card.openNear(root)
    }

    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: qsTr("Network settings…"), run: () => root.openWindows("ms-settings:network-status") }]
    }

    function watch(on) {
        if (!root.ready || root.watching === on)
            return
        root.watching = on
        root.service.watchNetworks(on)
    }
    function openWindows(page) {
        Qt.openUrlExternally(page)
        card.close()
    }
    function join(n) {
        root.message = ""
        if (n.connected) {
            root.service.disconnectWifi()
        } else if (n.known) {
            root.joining = n.ssid
            root.service.connectWifi(n.ssid)
        } else if (n.secured) {
            // Its key goes to Windows, never through the shell.
            root.openWindows("ms-availablenetworks:")
        } else if (root.openAsked !== n.ssid) {
            root.openAsked = n.ssid // warn first
        } else {
            root.openAsked = ""
            root.joining = n.ssid
            root.service.connectWifi(n.ssid)
        }
    }

    Connections {
        target: root.ready ? root.service : null
        function onConnectFinished(ssid, result) {
            if (ssid === root.joining)
                root.joining = ""
            if (result === "needsSettings")
                root.openWindows("ms-availablenetworks:")
            else if (result === "failed")
                root.message = qsTr("Could not connect to %1.").arg(ssid)
            else
                root.message = ""
        }
    }

    Popover {
        id: card
        objectName: "networkCard"
        onOpened: root.watch(true)
        onClosed: {
            root.watch(false)
            root.openAsked = ""
        }
        content: Component { ColumnLayout {
            spacing: 8

            ColumnLayout {
                spacing: 0
                Layout.fillWidth: true
                Layout.minimumWidth: 328 // every popover 360 wide with its padding
                Label {
                    objectName: "networkStatus"
                    text: root.connected && root.name !== "" ? root.name : root.stateText
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(14 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Label {
                    objectName: "networkState"
                    visible: root.connected
                    text: root.stateText
                    color: root.limited ? Theme.colors.warning : Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                Label {
                    objectName: "networkMetered"
                    visible: root.metered
                    text: qsTr("Metered connection: apps download less")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
            }

            RowLayout {
                spacing: 16
                visible: root.wifiRadio >= 0 || root.bluetoothRadio >= 0
                Switch {
                    objectName: "wifiSwitch"
                    visible: root.wifiRadio >= 0
                    text: qsTr("Wi-Fi")
                    checked: root.wifiRadio === 1
                    onToggled: {
                        root.service.setRadio("wifi", checked)
                        checked = Qt.binding(() => root.wifiRadio === 1) // the provider says when it is done
                    }
                }
                Switch {
                    objectName: "bluetoothSwitch"
                    visible: root.bluetoothRadio >= 0
                    text: qsTr("Bluetooth")
                    checked: root.bluetoothRadio === 1
                    onToggled: {
                        root.service.setRadio("bluetooth", checked)
                        checked = Qt.binding(() => root.bluetoothRadio === 1)
                    }
                }
            }

            Label {
                objectName: "networkScanning"
                visible: root.networks.length === 0 && root.ready && root.service.hasWifi && root.wifiRadio !== 0
                         && !root.service.namesHidden
                text: root.service && root.service.scanning ? qsTr("Looking for networks…") : qsTr("No Wi-Fi networks in reach")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Label {
                objectName: "networkNamesHidden"
                visible: root.ready && root.service.namesHidden === true
                Layout.maximumWidth: 320
                wrapMode: Text.Wrap
                text: qsTr("Windows shows the networks' names only to apps that may use your location.")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            PopoverLink {
                objectName: "locationSettings"
                visible: root.ready && root.service.namesHidden === true
                text: qsTr("Location settings…")
                onClicked: root.openWindows("ms-settings:privacy-location")
            }

            // By index: a new list must not rebuild a row being pressed.
            Repeater {
                model: root.networks.length
                delegate: RowLayout {
                    id: entry
                    required property int index
                    readonly property var n: root.networks[index] || ({ ssid: "", strength: 0, secured: false, known: false, connected: false })
                    readonly property bool asking: n.ssid !== "" && root.openAsked === n.ssid
                    objectName: "wifi:" + n.ssid
                    Layout.fillWidth: true
                    spacing: 10
                    NetworkGlyph {
                        Layout.preferredWidth: 15
                        Layout.preferredHeight: 13
                        bars: Math.max(1, Math.ceil(entry.n.strength / 25))
                        tone: entry.n.connected ? Theme.colors.accent : Theme.colors.text
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Label {
                            text: entry.n.ssid
                            elide: Text.ElideRight
                            // As wide as the row leaves: a maximum here was
                            // the whole row's, and each button stood where
                            // its network's name ended.
                            Layout.fillWidth: true
                            Layout.preferredWidth: Math.min(implicitWidth, 200)
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.weight: entry.n.connected ? Font.DemiBold : Font.Normal
                        }
                        Label {
                            objectName: "detail"
                            Layout.fillWidth: true
                            Layout.preferredWidth: Math.min(implicitWidth, 220)
                            wrapMode: Text.Wrap
                            text: root.joining === entry.n.ssid ? qsTr("Connecting…")
                                : entry.n.connected ? qsTr("Connected")
                                : entry.asking ? qsTr("Open network: others nearby can see what you send.")
                                : entry.n.known ? qsTr("Saved")
                                : entry.n.secured ? qsTr("Secured") : qsTr("Open")
                            color: entry.asking ? Theme.colors.warning : Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                    Button {
                        objectName: "wifiButton"
                        enabled: root.joining === ""
                        text: entry.n.connected ? qsTr("Disconnect")
                            : entry.asking ? qsTr("Connect anyway")
                            : qsTr("Connect")
                        Accessible.name: text + " " + entry.n.ssid
                        onClicked: root.join(entry.n)
                    }
                }
            }

            Label {
                objectName: "networkMessage"
                visible: root.message !== ""
                text: root.message
                color: Theme.colors.warning
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }

            ColumnLayout {
                spacing: 0
                PopoverLink {
                    visible: root.ready && root.service.hasWifi
                    text: qsTr("More Wi-Fi networks…")
                    onClicked: root.openWindows("ms-availablenetworks:")
                }
                PopoverLink {
                    visible: root.bluetoothRadio >= 0
                    text: qsTr("Bluetooth devices…")
                    onClicked: root.openWindows("ms-settings:bluetooth")
                }
                PopoverLink {
                    text: qsTr("Network settings…")
                    onClicked: root.openWindows("ms-settings:network-status")
                }
            }
        } }
    }
}
