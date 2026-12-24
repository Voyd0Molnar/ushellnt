// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes
import UShellNT.Theme

// Play, pause, next and previous, drawn (no font has them everywhere).
Item {
    id: glyph
    property string kind: "play" // play, pause, next, previous
    property color color: Theme.colors.text
    implicitWidth: 14
    implicitHeight: 14

    // Pause: two bars.
    Row {
        visible: glyph.kind === "pause"
        anchors.centerIn: parent
        spacing: glyph.width * 0.2
        Repeater {
            model: 2
            Rectangle { width: glyph.width * 0.26; height: glyph.height * 0.8; radius: 1; color: glyph.color }
        }
    }
    // Play, next, previous: a triangle (and a bar for the last two).
    Shape {
        visible: glyph.kind !== "pause"
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        transform: Scale {
            origin.x: glyph.width / 2
            xScale: glyph.kind === "previous" ? -1 : 1
        }
        // Straight from the glyph's size: a ShapePath's own properties do
        // not move the path when they change.
        ShapePath {
            strokeWidth: -1
            fillColor: glyph.color
            startX: glyph.width * 0.15
            startY: glyph.height * 0.1
            PathLine { x: glyph.width * (glyph.kind === "play" ? 0.9 : 0.7); y: glyph.height / 2 }
            PathLine { x: glyph.width * 0.15; y: glyph.height * 0.9 }
            PathLine { x: glyph.width * 0.15; y: glyph.height * 0.1 }
        }
    }
    Rectangle {
        visible: glyph.kind === "next" || glyph.kind === "previous"
        x: glyph.kind === "next" ? glyph.width * 0.72 : glyph.width * 0.28 - width
        y: glyph.height * 0.1
        width: glyph.width * 0.14
        height: glyph.height * 0.8
        radius: 1
        color: glyph.color
    }
}
