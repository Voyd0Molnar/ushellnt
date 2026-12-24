// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls

// One look for a popover's way elsewhere ("Sound settings", "Network
// settings…", "All notifications…"): a 32 px row, the accent's text in line
// with the popover's other words (16 px from its edge), no underline; on
// hover and for the keyboard a soft tint that reaches 8 px into the margin.
//
//   PopoverLink { text: qsTr("Sound settings"); onClicked: ... }
AbstractButton {
    id: link
    implicitHeight: 32
    implicitWidth: label.implicitWidth
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    padding: 0
    Accessible.role: Accessible.Link
    Accessible.name: text
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    contentItem: Text {
        id: label
        text: link.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: Theme.colors.accent
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(13 * Theme.textScale)
    }
    background: Rectangle {
        x: -8
        width: link.width + 16
        height: link.height
        radius: Math.max(2, Theme.metrics.radiusSmall - 4)
        color: link.down ? Qt.alpha(Theme.colors.text, 0.12)
                         : link.hovered ? Qt.alpha(Theme.colors.text, 0.07) : "transparent"
        border.width: link.visualFocus ? Theme.metrics.focusWidth : 0
        border.color: Theme.colors.accent
    }
}
