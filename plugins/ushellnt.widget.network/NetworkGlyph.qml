// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT.Theme

// The network drawn: four rising bars for a wireless connection (as many
// filled as the signal has), a small screen on a stand for a wired one.
// Not connected: every bar hollow and struck through; reaching no further
// than the local network or a sign-in page: a "!" beside it. None of it is
// said by colour alone (high contrast has one colour).
Item {
    id: glyph

    property bool wired: false
    property bool connected: true
    property bool limited: false
    property int bars: 4 // 0..4 filled
    property color tone: Theme.colors.text

    implicitWidth: 18
    implicitHeight: 16

    Row {
        visible: !glyph.wired
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        spacing: Math.max(1, Math.round(glyph.width / 12))
        Repeater {
            model: 4
            delegate: Rectangle {
                required property int index
                readonly property bool filled: glyph.connected && index < glyph.bars
                objectName: "networkBar" + index
                width: Math.max(2, Math.round((glyph.width - 3 * parent.spacing) / 4))
                height: Math.round(glyph.height * (0.3 + 0.7 * (index + 1) / 4))
                radius: 1
                color: filled ? glyph.tone : "transparent"
                border.width: filled ? 0 : 1
                border.color: glyph.tone
                opacity: filled ? 1 : 0.55
            }
        }
    }
    Item {
        visible: glyph.wired
        anchors.fill: parent
        Rectangle { // the screen
            x: parent.width * 0.1
            width: parent.width * 0.8
            height: parent.height * 0.62
            radius: 2
            color: "transparent"
            border.width: 2
            border.color: glyph.tone
            opacity: glyph.connected ? 1 : 0.55
        }
        Rectangle { // its stand
            x: parent.width * 0.45
            y: parent.height * 0.62
            width: parent.width * 0.1
            height: parent.height * 0.24
            color: glyph.tone
        }
        Rectangle {
            x: parent.width * 0.25
            y: parent.height * 0.86
            width: parent.width * 0.5
            height: Math.max(2, parent.height * 0.14)
            radius: 1
            color: glyph.tone
        }
    }
    Rectangle { // not connected: struck through
        objectName: "networkStrike"
        visible: !glyph.connected
        anchors.centerIn: parent
        width: Math.hypot(glyph.width, glyph.height)
        height: 2
        radius: 1
        rotation: -Math.atan2(glyph.height, glyph.width) * 180 / Math.PI
        color: glyph.tone
    }
    Text { // limited: the "!" beside it
        objectName: "networkLimited"
        visible: glyph.connected && glyph.limited
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: -4
        anchors.topMargin: -4
        text: "!"
        color: Theme.colors.warning
        font.family: Theme.fonts.ui
        font.bold: true
        font.pixelSize: Math.round(glyph.height * 0.75)
    }
}
