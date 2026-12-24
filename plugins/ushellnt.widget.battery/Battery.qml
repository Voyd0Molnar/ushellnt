// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import UShellNT
import UShellNT.Theme

// The battery (power/1): how full, charging or not, time left in the
// tooltip. Takes no room on a computer without a battery.
// Settings: showPercent, lowAt (percent that counts as low).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false

    readonly property var power: Services.get("power", 1)
    readonly property bool ready: power !== null && power.available
    readonly property bool shown: ready && power.hasBattery
    readonly property int percent: shown ? power.batteryPercent : -1
    readonly property bool charging: shown && power.charging
    readonly property bool pluggedIn: shown && power.pluggedIn
    readonly property bool low: percent >= 0 && percent <= (settings.lowAt > 0 ? settings.lowAt : 20) && !pluggedIn
    readonly property color tone: low ? Theme.colors.error : charging ? Theme.colors.success : Theme.colors.text

    function duration(seconds) {
        const h = Math.floor(seconds / 3600), m = Math.round(seconds % 3600 / 60)
        return h > 0 ? qsTr("%1 h %2 min").arg(h).arg(m) : qsTr("%1 min").arg(m)
    }
    readonly property string tip: {
        if (!shown)
            return ""
        const left = power.secondsLeft
        let state
        if (charging)
            state = left > 0 ? qsTr("charging, full in %1").arg(duration(left)) : qsTr("charging")
        else if (pluggedIn)
            state = percent >= 99 ? qsTr("fully charged") : qsTr("plugged in, not charging")
        else
            state = left > 0 ? qsTr("%1 left").arg(duration(left)) : qsTr("on battery")
        return qsTr("Battery %1%: %2").arg(percent).arg(state) + (power.batterySaver ? "\n" + qsTr("Battery saver is on") : "")
    }

    // Narrator hears a change of state, not every percent: plugged in or
    // out, and falling to low (red on the bar, and said in words here).
    readonly property string accessibleDescription: tip + (low ? ", " + qsTr("battery low") : "")
    function say(text) {
        if (shown && typeof root.Accessible.announce === "function")
            root.Accessible.announce(text)
    }
    property bool primed: false
    Timer { interval: 3000; running: root.shown; onTriggered: root.primed = true } // the first values are no change
    onChargingChanged: if (primed) say(charging ? qsTr("Battery charging, %1%").arg(percent) : qsTr("Battery not charging, %1%").arg(percent))
    onLowChanged: if (primed && low) say(qsTr("Battery low, %1%").arg(percent))

    visible: shown
    implicitWidth: shown ? row.implicitWidth + 8 : 0
    implicitHeight: row.implicitHeight

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Item {
            id: icon
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 25
            implicitHeight: 13
            Rectangle {
                id: body
                width: 22
                height: 13
                radius: 3.5
                color: "transparent"
                border.width: 1.4
                border.color: root.power && root.power.batterySaver ? Theme.colors.warning : Theme.colors.text
                Rectangle {
                    objectName: "batteryFill"
                    x: 2.5
                    y: 2.5
                    height: parent.height - 5
                    width: Math.max(root.percent > 0 ? 2 : 0, (parent.width - 5) * Math.max(0, root.percent) / 100)
                    radius: 1.5
                    color: root.tone
                    Behavior on width { NumberAnimation { duration: Theme.motion.normal } }
                }
            }
            Rectangle { // the terminal
                x: body.width + 1
                anchors.verticalCenter: body.verticalCenter
                width: 2
                height: 5
                radius: 1
                color: body.border.color
            }
            Rectangle { // battery saver: a mark, not only the border's colour
                objectName: "batterySaverMark"
                visible: root.power !== null && root.power.batterySaver === true
                x: body.width - width / 2 - 1
                y: -height / 2 + 1
                width: 6
                height: 6
                radius: 3
                color: body.border.color
                border.width: 1
                border.color: Theme.colors.background
            }
            Shape { // a bolt while charging, outlined so it reads over the fill
                visible: root.charging
                anchors.centerIn: body
                width: 10
                height: 12
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeWidth: 1
                    strokeColor: Theme.colors.background
                    fillColor: Theme.colors.text
                    joinStyle: ShapePath.RoundJoin
                    startX: 6; startY: 0
                    PathLine { x: 1; y: 7 }
                    PathLine { x: 5; y: 7 }
                    PathLine { x: 4; y: 12 }
                    PathLine { x: 9; y: 5 }
                    PathLine { x: 5; y: 5 }
                    PathLine { x: 6; y: 0 }
                }
            }
        }
        Text { // low: a mark as well as the red, for whoever does not see the red
            objectName: "batteryLowMark"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.low
            text: "!"
            color: Theme.colors.error
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            font.weight: Font.Bold
            Accessible.ignored: true
        }
        Text {
            objectName: "batteryPercent"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.settings.showPercent !== false && !root.vertical
            text: root.percent < 0 ? "-" : root.percent + "%"
            color: root.low ? Theme.colors.error : Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            font.weight: Font.DemiBold
        }
    }

    HoverHandler { id: hover; cursorShape: Qt.platform.os === "windows" ? Qt.PointingHandCursor : Qt.ArrowCursor }
    // A click, or Enter / Space on its tile: Windows' battery settings.
    function keyboardActivate(tile) {
        if (Qt.platform.os === "windows")
            Qt.openUrlExternally("ms-settings:batterysaver")
    }
    TapHandler {
        enabled: Qt.platform.os === "windows"
        onTapped: root.keyboardActivate(null)
    }
    BarTip {
        visible: hover.hovered && root.tip !== ""
        text: root.tip
    }
}
