// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// The left end of a bar on top: the Start button and, in bold, the name of
// the app whose window is active (the windows/1 list's "active" row). No
// name while the desktop has the focus. On a vertical bar only the button.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false

    readonly property var win: Services.get("windows", 1)
    readonly property bool showStart: settings.showStart !== false && !Shell.kiosk
    readonly property bool showSearch: settings.showSearch !== false && !Shell.kiosk
    property string appName: ""

    function follow() {
        let name = ""
        for (let i = 0; i < rows.count; ++i) {
            const r = rows.objectAt(i)
            // Its contents are on the way (another process has them), asked
            // for again when they are here: the name stays, no blink.
            if (r && r.active === undefined)
                return
            if (r && r.active === true) {
                name = r.appName || r.title || ""
                break
            }
        }
        appName = name
    }
    Instantiator {
        id: rows
        model: root.win ? root.win.windows : null
        delegate: QtObject {
            required property var appName
            required property var title
            required property var active
            readonly property var signature: [appName, title, active]
            onSignatureChanged: Qt.callLater(root.follow)
        }
        onObjectAdded: Qt.callLater(root.follow)
        onObjectRemoved: Qt.callLater(root.follow)
    }

    implicitWidth: row.implicitWidth + 8
    implicitHeight: row.implicitHeight

    Row {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        x: 4
        spacing: 10

        AbstractButton {
            id: start
            objectName: "startGlyph"
            visible: root.showStart
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 24
            implicitHeight: 22
            Accessible.name: qsTr("Start")
            BarTip {
                visible: start.hovered && !start.pressed
                text: qsTr("Start")
            }
            onClicked: Shell.startPressed()
            background: Rectangle {
                radius: 5
                color: Theme.colors.text
                opacity: start.pressed ? 0.14 : start.hovered ? 0.08 : 0
            }
            contentItem: Item {
                Grid {
                    anchors.centerIn: parent
                    columns: 2
                    spacing: 2
                    Repeater {
                        model: 4
                        Rectangle {
                            required property int index
                            width: 6
                            height: 6
                            radius: 1.5
                            color: Theme.colors.text
                            opacity: index === 3 ? 0.45 : 1
                        }
                    }
                }
            }
        }
        // The shell's own search (ushellnt.panel.palette).
        AbstractButton {
            id: lens
            objectName: "searchGlyph"
            visible: root.showSearch
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 24
            implicitHeight: 22
            Accessible.name: qsTr("Search")
            BarTip {
                visible: lens.hovered && !lens.pressed
                text: qsTr("Search")
            }
            onClicked: Shell.command(["palette"])
            background: Rectangle {
                radius: 5
                color: Theme.colors.text
                opacity: lens.pressed ? 0.14 : lens.hovered ? 0.08 : 0
            }
            contentItem: Item {
                Item {
                    anchors.centerIn: parent
                    width: 14
                    height: 14
                    // The lens, drawn: a ring and its handle.
                    Rectangle {
                        x: 0
                        y: 0
                        width: parent.width * 0.78
                        height: width
                        radius: width / 2
                        color: "transparent"
                        border.width: Math.max(1.5, parent.width * 0.11)
                        border.color: Theme.colors.text
                    }
                    Rectangle {
                        x: parent.width * 0.66
                        y: parent.width * 0.66 - height / 2
                        width: parent.width * 0.44
                        height: Math.max(1.5, parent.width * 0.12)
                        radius: height / 2
                        color: Theme.colors.text
                        transformOrigin: Item.Left
                        rotation: 45
                    }
                }
            }
        }
        Text {
            objectName: "activeAppName"
            visible: !root.vertical && text !== ""
            anchors.verticalCenter: parent.verticalCenter
            text: root.appName
            elide: Text.ElideRight
            width: Math.min(implicitWidth, 240)
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.barTextScale)
            font.weight: Font.DemiBold
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Active app: %1").arg(text)
        }
    }
}
