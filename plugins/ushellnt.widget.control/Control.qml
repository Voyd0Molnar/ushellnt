// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// The button for the Control Center (ushellnt.panel.control): two sliders,
// a click opens or closes it. Its key (Ctrl+Alt+Shift+Q unless the user
// chose another: the Keyboard shortcuts panel) does the same from anywhere.
Item {
    id: root
    objectName: "controlButton"

    property var settings: ({})
    property bool vertical: false

    readonly property string panel: "ushellnt.panel.control"

    // Not in kiosk mode, which opens no panel.
    visible: !Shell.kiosk
    implicitWidth: visible ? 28 : 0
    implicitHeight: visible ? 24 : 0

    // Two slider tracks with their knobs at different places.
    Item {
        anchors.centerIn: parent
        width: 16
        height: 12
        Repeater {
            model: [{ y: 2, knob: 10 }, { y: 9, knob: 4 }]
            delegate: Item {
                required property var modelData
                y: modelData.y - 1
                width: 16
                height: 3
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 2
                    radius: 1
                    color: Theme.colors.text
                    opacity: 0.6
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: modelData.knob - 3
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.colors.text
                }
            }
        }
    }

    // The tip would lie over the open panel: gone with a press and until the
    // pointer comes back, and not shown at all while the panel is open.
    property bool tipOff: false
    function toggle() {
        root.tipOff = true
        Shell.togglePanel(root.panel, root)
    }

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
        onHoveredChanged: root.tipOff = hovered && Shell.isPanelOpen(root.panel)
    }
    TapHandler { onTapped: root.toggle() }
    // Enter or Space with the keyboard on its tile (WidgetSlot): the same.
    // The Control Center takes the keyboard (Tab from card to card); Esc
    // closes it and the bar has the keyboard again, on this tile.
    function keyboardActivate(tile) { root.toggle() }

    BarTip {
        objectName: "controlTip"
        visible: hover.hovered && !root.tipOff
        // The key in effect (core/host/shortcuts.h), read while the pointer
        // waits: a text that grew as the tip shows would not fit its window.
        readonly property string keys: hover.hovered ? String(Shell.command(["shortcut", "controlCenter"]).output || "") : ""
        text: keys !== "" && keys !== "none" ? qsTr("Control Center (%1)").arg(Shell.keyNames(keys)) : qsTr("Control Center")
    }

    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Control Center")
}
