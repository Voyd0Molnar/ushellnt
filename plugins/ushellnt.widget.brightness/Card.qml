// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center's brightness card (brightness/1): a slider for every
// display that can change it - the laptop's own and monitors with DDC/CI.
// Left out when none can.
Item {
    id: card
    objectName: "brightnessCard"
    implicitHeight: column.implicitHeight

    readonly property var service: Services.get("brightness", 1)
    readonly property var displays: service !== null && service.available && service.displays ? service.displays : []
    // No display here lets its brightness be set: the Control Center leaves the card out.
    readonly property bool empty: displays.length === 0

    ColumnLayout {
        id: column
        width: card.width
        spacing: 4
        // By index: a new list must not rebuild a slider being dragged.
        Repeater {
            model: card.displays.length
            delegate: ColumnLayout {
                id: display
                required property int index
                readonly property var modelData: card.displays[index] || ({ id: "", name: "", brightness: 0 })
                objectName: "display:" + modelData.id
                Layout.fillWidth: true
                spacing: 0
                Text {
                    visible: card.displays.length > 1
                    text: Shell.providerText(display.modelData, "name", "brightness")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    spacing: 8
                    Text {
                        Layout.preferredWidth: 32
                        horizontalAlignment: Text.AlignHCenter
                        text: "󰖙"
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui // the glyph falls back to the bundled Symbols Nerd Font
                        font.pixelSize: Math.round(16 * Theme.textScale)
                        Accessible.ignored: true
                    }
                    Slider {
                        objectName: "slider"
                        Layout.fillWidth: true
                        focus: display.index === 0
                        from: 0
                        to: 1
                        value: display.modelData.brightness
                        onMoved: card.service.setBrightness(display.modelData.id, Math.round(value * 100) / 100)
                        Accessible.name: qsTr("Brightness of %1").arg(Shell.providerText(display.modelData, "name", "brightness"))
                        Accessible.description: qsTr("%1 %").arg(Math.round(value * 100))
                    }
                    Text {
                        Layout.preferredWidth: 44
                        horizontalAlignment: Text.AlignRight
                        text: Math.round(display.modelData.brightness * 100) + "%"
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                        font.features: { "tnum": 1 }
                    }
                }
            }
        }
    }
}
