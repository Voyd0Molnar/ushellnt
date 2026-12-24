// SPDX-License-Identifier: @LICENSE@

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// @NAME@'s card in the Control Center (Ctrl+Alt+Shift+Q): the panel gives it its
// width, the card sets its own height, and the Control Center scrolls when
// its cards do not fit - never give the card a fixed height. Tab reaches
// its switch, Space switches it. Made by `ushellnt new card` - replace this
// comment with what the card does.
Item {
    id: card

    // Shared with the widget on the bar: both read and write the same state.
    readonly property bool on: Shell.stateRevision >= 0 ? String(Shell.state("@ID@", "on", "false")) === "true" : false

    implicitHeight: row.implicitHeight

    RowLayout {
        id: row
        width: card.width
        spacing: Theme.metrics.spacing
        Label {
            Layout.fillWidth: true
            text: card.on ? qsTr("@NAME@ is on") : qsTr("@NAME@ is off")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.textScale)
            elide: Text.ElideRight
        }
        Switch {
            checked: card.on
            onToggled: Shell.setState("@ID@", "on", checked)
            // The label beside it is not the switch's own text: name it.
            Accessible.name: qsTr("@NAME@")
        }
    }
}
