// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes

// A small drawn sign: "microphone", "camera" or "location" (no icon font:
// the same on every system).
Item {
    id: glyph
    property string kind: "microphone"
    property color color: "white"
    implicitWidth: 12
    implicitHeight: 12

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        // Microphone: a capsule, the cradle under it, the stand.
        ShapePath {
            fillColor: glyph.kind === "microphone" ? glyph.color : "transparent"
            strokeWidth: -1
            PathRectangle { x: glyph.width * 0.34; y: 0; width: glyph.width * 0.32; height: glyph.height * 0.62; radius: glyph.width * 0.16 }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: glyph.kind === "microphone" ? glyph.color : "transparent"
            strokeWidth: glyph.width * 0.1
            capStyle: ShapePath.RoundCap
            startX: glyph.width * 0.18; startY: glyph.height * 0.42
            PathArc { x: glyph.width * 0.82; y: glyph.height * 0.42; radiusX: glyph.width * 0.32; radiusY: glyph.height * 0.34; direction: PathArc.Counterclockwise }
            PathMove { x: glyph.width * 0.5; y: glyph.height * 0.76 }
            PathLine { x: glyph.width * 0.5; y: glyph.height * 0.96 }
        }
        // Camera: a body and the lens's wedge.
        ShapePath {
            fillColor: glyph.kind === "camera" ? glyph.color : "transparent"
            strokeWidth: -1
            PathRectangle { x: 0; y: glyph.height * 0.22; width: glyph.width * 0.68; height: glyph.height * 0.56; radius: glyph.width * 0.1 }
        }
        ShapePath {
            fillColor: glyph.kind === "camera" ? glyph.color : "transparent"
            strokeWidth: -1
            startX: glyph.width * 0.72; startY: glyph.height * 0.5
            PathLine { x: glyph.width; y: glyph.height * 0.26 }
            PathLine { x: glyph.width; y: glyph.height * 0.74 }
            PathLine { x: glyph.width * 0.72; y: glyph.height * 0.5 }
        }
        // Location: a pin.
        ShapePath {
            fillColor: glyph.kind === "location" ? glyph.color : "transparent"
            strokeWidth: -1
            startX: glyph.width * 0.5; startY: glyph.height
            PathLine { x: glyph.width * 0.16; y: glyph.height * 0.5 }
            PathArc { x: glyph.width * 0.84; y: glyph.height * 0.5; radiusX: glyph.width * 0.36; radiusY: glyph.height * 0.38; useLargeArc: true }
            PathLine { x: glyph.width * 0.5; y: glyph.height }
        }
    }
    // The pin's hole.
    Rectangle {
        visible: glyph.kind === "location"
        x: glyph.width * 0.36; y: glyph.height * 0.22
        width: glyph.width * 0.28; height: width; radius: width / 2
        color: Qt.rgba(0, 0, 0, 0.35)
    }
}
