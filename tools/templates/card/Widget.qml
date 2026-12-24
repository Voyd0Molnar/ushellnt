// SPDX-License-Identifier: @LICENSE@

import QtQuick
import UShellNT
import UShellNT.Theme

// @NAME@ on the bar: a dot, lit while it is on; a click switches it. The
// same switch is a card in the Control Center (Card.qml). Made by
// `ushellnt new card` - replace this comment with what the widget does.
Item {
    id: root

    // Set by the shell. Declare only the ones you use.
    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property bool on: Shell.stateRevision >= 0 ? String(Shell.state("@ID@", "on", "false")) === "true" : false

    implicitWidth: compact ? 22 : 28
    implicitHeight: compact ? 22 : 28

    // What a screen reader says: a switch, its name and whether it is on.
    Accessible.role: Accessible.CheckBox
    Accessible.name: qsTr("@NAME@")
    Accessible.checkable: true
    Accessible.checked: root.on

    Rectangle {
        anchors.centerIn: parent
        width: root.compact ? 10 : 12
        height: width
        radius: width / 2
        color: root.on ? Theme.colors.accent : "transparent"
        border.color: Theme.colors.text
        border.width: root.on ? 0 : 1.5
        Behavior on color { ColorAnimation { duration: Theme.motion.fast } }
    }

    function toggle() { Shell.setState("@ID@", "on", !root.on) }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: root.toggle() }
    // Enter or Space with the keyboard on the widget's tile (Win+T, then
    // Tab): the same as a click; the keyboard stays on the tile.
    function keyboardActivate(tile) { root.toggle() }
}
