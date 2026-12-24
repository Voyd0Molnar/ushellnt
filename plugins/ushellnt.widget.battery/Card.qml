// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center's battery card (power/1): how full, charging or not,
// the time left, battery saver. Left out on a computer without a battery.
Item {
    id: card
    objectName: "batteryCard"
    implicitHeight: column.implicitHeight

    readonly property var power: Services.get("power", 1)
    readonly property bool has: power !== null && power.available && power.hasBattery
    readonly property int percent: has ? power.batteryPercent : -1
    // On mains power with no battery: the Control Center leaves the card out.
    readonly property bool empty: !has

    function timeText(seconds) {
        if (seconds < 0)
            return ""
        const h = Math.floor(seconds / 3600), m = Math.floor(seconds / 60) % 60
        return h > 0 ? qsTr("%1 h %2 min").arg(h).arg(m) : qsTr("%1 min").arg(m)
    }

    ColumnLayout {
        id: column
        width: card.width
        spacing: 4
        RowLayout {
            Layout.fillWidth: true
            Text {
                objectName: "state"
                Layout.fillWidth: true
                text: !card.has ? qsTr("No battery: on mains power")
                      : card.power.charging ? qsTr("Charging")
                      : card.power.pluggedIn ? qsTr("Plugged in")
                      : qsTr("On battery")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
            }
            Text {
                objectName: "percent"
                visible: card.has
                text: card.percent < 0 ? "-" : card.percent + "%"
                color: card.has && !card.power.charging && card.percent >= 0 && card.percent <= 20 ? Theme.colors.warning : Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
        }
        Rectangle {
            visible: card.has
            Layout.fillWidth: true
            implicitHeight: 6
            radius: 3
            color: Theme.colors.highlight
            Rectangle {
                width: parent.width * Math.max(0, card.percent) / 100
                height: parent.height
                radius: parent.radius
                color: card.power && card.power.charging ? Theme.colors.success : Theme.colors.accent
            }
        }
        Text {
            objectName: "timeLeft"
            visible: card.has && (card.power.secondsLeft >= 0 || card.power.batterySaver)
            text: [card.power && card.power.secondsLeft >= 0
                       ? (card.power.charging ? qsTr("Full in %1") : qsTr("%1 left")).arg(card.timeText(card.power.secondsLeft)) : "",
                   card.power && card.power.batterySaver ? qsTr("Battery saver is on") : ""].filter(s => s).join("  ·  ")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
    }
}
