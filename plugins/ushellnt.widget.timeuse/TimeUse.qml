// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// Where my day went (timeuse/1): today's time at the computer on the bar
// ("3 h 20 min"; "Off" until it is turned on); a click shows the apps it
// went to, the last seven days as bars, and the switch - with what it keeps
// and where (this computer only) - and "Forget everything".
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property var timeUse: Services.get("timeuse", 1)
    readonly property bool ready: timeUse !== null && timeUse.available
    readonly property bool supported: ready && timeUse.supported
    readonly property bool on: ready && timeUse.enabled
    readonly property var today: ready && timeUse.today ? timeUse.today : []
    readonly property var week: ready && timeUse.week ? timeUse.week : []
    readonly property int total: today.reduce((sum, r) => sum + r.seconds, 0)
    readonly property int weekMax: week.reduce((m, d) => Math.max(m, d.seconds), 0)

    function duration(seconds) {
        const h = Math.floor(seconds / 3600), m = Math.floor(seconds / 60) % 60
        if (h > 0)
            return m > 0 ? qsTr("%1 h %2 min").arg(h).arg(m) : qsTr("%1 h").arg(h)
        return seconds >= 60 ? qsTr("%1 min").arg(m) : qsTr("< 1 min")
    }

    implicitWidth: label.implicitWidth + 14
    implicitHeight: root.compact ? 18 : 22

    Text {
        id: label
        objectName: "timeuseLabel"
        anchors.centerIn: parent
        text: !root.supported ? "" : root.on ? root.duration(root.total) : qsTr("Off")
        rotation: root.vertical ? -90 : 0
        color: root.on ? Theme.colors.text : Theme.colors.textSecondary
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round((root.compact ? 11 : 12) * Theme.barTextScale)
        font.features: { "tnum": 1 }
    }
    visible: root.supported

    HoverHandler { id: hover }
    readonly property string accessibleDescription: on ? qsTr("Today at the computer: %1").arg(duration(total)) : qsTr("Where my day went - off")
    function keyboardActivate(tile) { popup.opened ? popup.close() : popup.openNear(root, tile || true) }
    TapHandler { onTapped: popup.opened ? popup.close() : popup.openNear(root) }
    BarTip {
        visible: hover.hovered && !popup.opened
        text: root.on ? qsTr("Today at the computer: %1").arg(root.duration(root.total)) : qsTr("Where my day went - off")
    }

    Popover {
        id: popup
        objectName: "timeusePopup"
        content: Component { ColumnLayout {
            spacing: 10
            width: 320

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Where my day went")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(14 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Switch {
                    objectName: "enable"
                    Accessible.name: qsTr("Where my day went")
                    checked: root.on
                    onToggled: root.timeUse.enable(checked)
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.preferredWidth: 320
                wrapMode: Text.WordWrap
                text: qsTr("Counts the time each app is in front while you are at the computer (not after 2 minutes without input). Kept only on this computer for 30 days, never sent anywhere.")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.textScale)
            }

            // Today's apps.
            Repeater {
                model: root.today.slice(0, 8)
                delegate: RowLayout {
                    id: app
                    required property var modelData
                    objectName: "today:" + modelData.appId
                    Layout.fillWidth: true
                    spacing: 8
                    Image {
                        Layout.preferredWidth: 16
                        Layout.preferredHeight: 16
                        source: app.modelData.iconUrl
                        sourceSize: Qt.size(32, 32)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                Layout.fillWidth: true
                                text: app.modelData.appName
                                elide: Text.ElideRight
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                            }
                            Text {
                                text: root.duration(app.modelData.seconds)
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                                font.features: { "tnum": 1 }
                            }
                        }
                        Rectangle {
                            Layout.preferredWidth: Math.max(2, 260 * app.modelData.seconds / Math.max(1, root.today[0].seconds))
                            Layout.preferredHeight: 3
                            radius: 1.5
                            color: Theme.colors.accent
                        }
                    }
                }
            }
            Text {
                visible: root.on && root.today.length === 0
                text: qsTr("Nothing yet today.")
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }

            // The last seven days.
            Row {
                Layout.alignment: Qt.AlignHCenter
                spacing: 10
                visible: root.weekMax > 0
                Repeater {
                    model: root.week
                    delegate: Column {
                        id: day
                        required property var modelData
                        objectName: "day:" + modelData.day
                        spacing: 3
                        Item {
                            width: 26
                            height: 48
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: Math.max(2, parent.height * day.modelData.seconds / Math.max(1, root.weekMax))
                                radius: 3
                                color: day.modelData.day === root.timeUse.day ? Theme.colors.accent : Theme.colors.textSecondary
                                opacity: day.modelData.day === root.timeUse.day ? 1 : 0.5
                            }
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: Qt.formatDate(new Date(day.modelData.day + "T12:00:00"), "ddd")
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(10 * Theme.textScale)
                        }
                    }
                }
            }

            Button {
                objectName: "forget"
                Layout.alignment: Qt.AlignRight
                flat: true
                text: qsTr("Forget everything")
                enabled: root.weekMax > 0
                onClicked: root.timeUse.forget()
            }
        } }
    }
}
