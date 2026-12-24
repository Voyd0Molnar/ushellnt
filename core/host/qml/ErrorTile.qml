// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// Shown in a slot instead of a widget that could not load or stopped. The
// rest of the bar goes on; hovering names the widget and why, a click offers
// to write a problem report (the log names the widget too) and, for one the
// shell stopped, to try it again.
Rectangle {
    id: errorTile
    objectName: "errorTile"
    property string title
    property string reason
    // The widget's plugin, and whether it was stopped (its script froze the
    // shell, or it threw without end): then the menu offers to try again.
    property string plugin
    property bool canRetry: false

    implicitWidth: 40
    implicitHeight: 40
    radius: Theme.metrics.radiusSmall
    color: "transparent"
    // While the bar is walked with the keyboard (Shell.keyboardBar) Tab
    // lands here too; Enter, Space or the menu key open the menu. The ring
    // is the theme's focus width in the accent, as on the bar's buttons.
    activeFocusOnTab: Shell.keyboardBar !== null && Shell.keyboardBar === errorTile.Window.window && visible
    border.width: activeFocus ? (Theme.metrics.focusWidth || 2) : 1
    border.color: activeFocus ? Theme.colors.accent : Theme.colors.error
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space
                || event.key === Qt.Key_Menu) {
            menu.popup()
            event.accepted = true
        }
    }

    Accessible.role: Accessible.Button
    Accessible.name: title + ": " + reason
    Accessible.onPressAction: menu.popup()

    Text {
        anchors.centerIn: parent
        text: "!"
        color: Theme.colors.error
        font.pixelSize: 18
        font.bold: true
    }

    HoverHandler { id: hover }
    // In its own window: a bare Text above the tile was cut off by the
    // bar's window and had no backing to be read on.
    BarTip {
        visible: hover.hovered && !menu.visible
        text: errorTile.title + ": " + errorTile.reason
    }

    TapHandler {
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onTapped: menu.popup()
    }
    // A finger held on it: the same menu, at the finger (docs/touch.md);
    // the tile's own hold in WidgetSlot leaves it alone.
    readonly property bool handlesTouchHold: true
    TouchHold {
        onHeld: p => menu.popup(errorTile, p.x, p.y)
    }

    Menu {
        id: menu
        // Its own window: inside the bar it would be cut to the bar's height.
        popupType: Popup.Window
        MenuItem {
            enabled: false
            text: errorTile.title
        }
        MenuItem {
            objectName: "errorTileRetry"
            readonly property bool shown: errorTile.canRetry
            visible: shown
            height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
            text: qsTr("Try again")
            onTriggered: Shell.retryWidget(errorTile.plugin)
        }
        MenuItem {
            objectName: "errorTileReport"
            text: qsTr("Report a problem…")
            onTriggered: Shell.reportProblem()
        }
    }
}
