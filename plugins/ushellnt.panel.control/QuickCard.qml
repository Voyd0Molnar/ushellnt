// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center's tiles (docs/design/2026-12/4-control-center.svg):
// an icon, one word and its state, three to a row. A click switches what
// can be switched - Wi-Fi and Bluetooth (network/1 setRadio), do not
// disturb, a mode that is on - and opens the rest: Windows' own page for
// what Windows lets no app switch (night light, airplane mode, battery
// saver), the Mode page for a mode that is off. Every tile has the same
// small chevron to its page: the Control Center's own (Do not disturb,
// Mode) or Windows'. Right-click or the menu key does the same.
// "On": a tint of the accent and an accent icon; the words stay neutral.
Item {
    id: card
    objectName: "quickCard"
    implicitHeight: grid.implicitHeight
    // The tiles sit on the panel itself, not in a card's box.
    readonly property bool bare: true

    // The Control Center's own page for a tile (DndPage, ModePage).
    signal openPage(string page)

    readonly property var net: Services.get("network", 1)
    readonly property var power: Services.get("power", 1)
    readonly property bool netReady: net !== null && net.available
    readonly property bool hasWifi: netReady && net.wifiRadio >= 0
    readonly property bool connected: netReady && net.kind !== 0 && net.connectivity > 0
    readonly property var modeNames: ({ cinema: qsTr("Cinema"), game: qsTr("Game"), presentation: qsTr("Presentation") })
    readonly property bool modeOn: modeNames[Shell.mode] !== undefined

    readonly property var tiles: [
        { id: "wifi", name: qsTr("Wi-Fi"), glyph: "", page: "wifi",
          shown: hasWifi, on: hasWifi && net.wifiRadio === 1,
          state: hasWifi && net.wifiRadio === 1 ? (net.kind === 2 && net.name ? net.name : qsTr("On")) : qsTr("Off") },
        // A computer without Wi-Fi: its wired network, to look at.
        { id: "network", name: qsTr("Network"), glyph: "", page: "network",
          shown: netReady && !hasWifi, on: connected,
          state: !connected ? qsTr("Not connected") : net.kind === 1 ? qsTr("Ethernet") : (net.name || qsTr("Connected")) },
        { id: "bluetooth", name: qsTr("Bluetooth"), glyph: "", page: "bluetooth",
          shown: netReady && net.bluetoothRadio >= 0, on: netReady && net.bluetoothRadio === 1,
          state: netReady && net.bluetoothRadio === 1 ? qsTr("On") : qsTr("Off") },
        { id: "airplanemode", name: qsTr("Airplane mode"), glyph: "", page: "airplanemode",
          shown: Shell.platform === "windows", on: false, state: qsTr("Settings") },
        { id: "dnd", name: qsTr("Do not disturb"), glyph: "", page: "dnd",
          shown: true, on: Shell.mode === "dnd", state: Shell.mode === "dnd" ? qsTr("On") : qsTr("Off") },
        { id: "nightlight", name: qsTr("Night light"), glyph: "󰖙", page: "nightlight",
          shown: Shell.platform === "windows", on: false, state: qsTr("Settings") },
        { id: "mode", name: qsTr("Mode"), glyph: "", page: "mode",
          shown: true, on: modeOn, state: modeOn ? modeNames[Shell.mode] : qsTr("Off") },
        { id: "batterysaver", name: qsTr("Battery saver"), glyph: "", page: "batterysaver",
          shown: power !== null && power.available && power.hasBattery,
          on: power !== null && power.batterySaver === true,
          state: power !== null && power.hasBattery ? (power.batterySaver ? qsTr("On") : qsTr("Off")) + " · " + power.batteryPercent + " %" : "" }
    ]

    // Which tiles show, as one string: the tiles are made again only when
    // that changes, not with every state (a tile keeps the keyboard).
    readonly property string shownIds: tiles.filter(t => t.shown).map(t => t.id).join(",")

    // Windows' page for a tile ("" when the Control Center has its own).
    function windowsPage(page) {
        return page === "dnd" || page === "mode" ? "" : page
    }
    function more(t) {
        if (windowsPage(t.page) !== "")
            Shell.openSystemSettings(t.page)
        else
            card.openPage(t.page)
    }
    function toggle(t) {
        switch (t.id) {
        case "wifi":
        case "bluetooth":
            card.net.setRadio(t.id, !t.on)
            break
        case "dnd":
            Shell.setMode(t.on ? "" : "dnd")
            break
        case "mode":
            if (t.on)
                Shell.setMode("")
            else
                card.openPage("mode") // which one: its page
            break
        default:
            card.more(t)
        }
    }

    GridLayout {
        id: grid
        width: card.width
        columns: 3
        rowSpacing: 8
        columnSpacing: 8
        Repeater {
            model: card.shownIds.split(",")
            delegate: AbstractButton {
                id: tile
                required property string modelData
                // This tile's state, followed live.
                readonly property var t: card.tiles.find(x => x.id === modelData) || ({ id: modelData, name: "", glyph: "", page: "", on: false, state: "" })
                objectName: "tile:" + modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                // 72 px; more only for a font whose lines need it (the words never leave the padding).
                implicitHeight: Math.max(Math.round(72 * Theme.textScale),
                                         Math.ceil(implicitContentHeight + topPadding + bottomPadding))
                checkable: false
                readonly property bool switches: ["wifi", "bluetooth", "dnd"].indexOf(tile.t.id) >= 0
                Accessible.role: switches ? Accessible.CheckBox : Accessible.Button
                Accessible.checkable: switches
                Accessible.checked: tile.t.on
                Accessible.name: tile.t.name
                Accessible.description: tile.t.state
                onClicked: if (!hold.fired) card.toggle(tile.t)
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                        card.more(tile.t)
                        event.accepted = true
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
                    onTapped: card.more(tile.t)
                }
                TouchHold {
                    id: hold
                    onHeld: card.more(tile.t)
                }
                background: Rectangle {
                    radius: Math.max(2, Theme.metrics.radiusSmall - 4)
                    color: tile.t.on ? Qt.alpha(Theme.colors.accent, tile.down ? 0.3 : tile.hovered ? 0.24 : 0.18)
                                             : Qt.alpha(Theme.colors.text, tile.down ? 0.12 : tile.hovered ? 0.08 : 0.05)
                    border.width: tile.visualFocus ? Theme.metrics.focusWidth : 0
                    border.color: Theme.colors.accent
                }
                contentItem: ColumnLayout {
                    spacing: 0
                    Text {
                        objectName: "tileGlyph"
                        // Its own box: the glyphs' font has a much taller line,
                        // which pushed the state onto the tile's bottom edge.
                        Layout.preferredHeight: Math.round(16 * Theme.textScale)
                        verticalAlignment: Text.AlignVCenter
                        text: tile.t.glyph
                        color: tile.t.on ? Theme.colors.accent : Theme.colors.text
                        font.family: Theme.fonts.ui // the glyphs fall back to the bundled Symbols Nerd Font
                        font.pixelSize: Math.round(16 * Theme.textScale)
                    }
                    Item { Layout.fillHeight: true; Layout.minimumHeight: 4 }
                    Text {
                        Layout.fillWidth: true
                        text: tile.t.name
                        // A longer name ("Nie przeszkadzać") a little smaller, not cut.
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: Math.round(10 * Theme.textScale)
                        elide: Text.ElideRight
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                        font.weight: Font.DemiBold
                    }
                    Text {
                        objectName: "tileState"
                        Layout.fillWidth: true
                        text: tile.t.state
                        elide: Text.ElideRight
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                }
                // Three to a row in 372 px: 10 keeps "Do not disturb" whole; the same all round.
                padding: 10

                // Its page: small and dim, the same on every tile.
                AbstractButton {
                    objectName: "more:" + tile.t.id
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.topMargin: 4
                    anchors.rightMargin: 2
                    width: 28
                    height: 28
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("More about %1").arg(tile.t.name)
                    onClicked: card.more(tile.t)
                    contentItem: Text {
                        text: ""
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: Theme.colors.textSecondary
                        opacity: parent.hovered ? 1 : 0.7
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    background: Item {}
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: Accessible.name
                }
            }
        }
    }
}
