// SPDX-License-Identifier: @LICENSE@

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// @NAME@: a label on the bar; a click opens a card next to it. Made by
// `ushellnt new widget` - replace this comment with what the widget does.
Item {
    id: root

    // Set by the shell. Declare only the ones you use.
    property var settings: ({})      // this instance's settings, defaults filled in
    property bool vertical: false    // on a left or right edge
    property bool compact: false     // in a slim bar (the menu bar): one line, ~18 px icons

    // State the user changes on the widget itself, kept between runs and
    // shared by every instance (one per monitor): read it through
    // Shell.stateRevision so every instance follows a change.
    readonly property int clicks: Shell.stateRevision >= 0 ? Number(Shell.state("@ID@", "clicks", 0)) : 0

    implicitWidth: (root.vertical ? label.implicitHeight : label.implicitWidth) + 2 * Theme.metrics.spacing
    implicitHeight: root.vertical ? label.implicitWidth : label.implicitHeight

    // What a screen reader says for the widget on the bar.
    Accessible.role: Accessible.Button
    Accessible.name: root.settings.label || qsTr("@NAME@")
    Accessible.description: qsTr("Opens a card")

    Text {
        id: label
        anchors.centerIn: parent
        text: root.settings.label
        rotation: root.vertical ? -90 : 0
        color: Theme.colors.text
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round((root.compact ? 13 : 14) * Theme.barTextScale) // on the bar: Windows' text size, kept to 1.5
    }

    // A click, or Enter with the keyboard on the tile: the card opens, or
    // closes when it is open.
    function toggle(focusBack) {
        if (pop.opened) {
            pop.close()
            return
        }
        Shell.setState("@ID@", "clicks", root.clicks + 1)
        pop.openNear(root, focusBack)
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: root.toggle() }
    // Enter or Space with the keyboard on the widget's tile (Win+T, then
    // Tab): the same as a click. The card takes the keyboard (its
    // keyboardItem) and gives it back to the tile when it closes.
    function keyboardActivate(tile) { root.toggle(tile || true) }

    // A card in its own window, on the side away from the bar's edge.
    // Never draw a background on the bar itself: the bar's glass is it.
    // `content` builds the card on its first opening, and a card taller
    // than the room beside the widget scrolls. Ids inside are the card's
    // own: reach them from inside, as the button below does.
    Popover {
        id: pop
        content: Component {
            ColumnLayout {
                spacing: Theme.metrics.spacing
                Label {
                    text: root.settings.label
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(15 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Label {
                    text: qsTr("Opened %n time(s)", "", root.clicks)
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
                Button {
                    id: reset
                    Layout.alignment: Qt.AlignRight
                    text: qsTr("Count from zero")
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                    Accessible.name: qsTr("Count from zero")
                    onClicked: Shell.setState("@ID@", "clicks", 0)
                    // Where the keyboard starts when the card opens from it.
                    Component.onCompleted: pop.keyboardItem = reset
                }
            }
        }
    }
}
