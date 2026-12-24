// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT.Theme

// A link in the Control Center ("Do not disturb settings…"): a button for
// the keyboard and Narrator, drawn as underlined accent text.
AbstractButton {
    id: link
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.role: Accessible.Link
    Accessible.name: text
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    contentItem: Text {
        text: link.text
        color: Theme.colors.accent
        font.family: Theme.fonts.ui
        font.pixelSize: Math.round(12.5 * Theme.textScale)
        font.underline: true
        opacity: link.down ? 0.7 : 1
    }
    background: Rectangle {
        color: "transparent"
        radius: 4
        border.width: link.visualFocus ? Theme.metrics.focusWidth : 0
        border.color: Theme.colors.accent
    }
}
