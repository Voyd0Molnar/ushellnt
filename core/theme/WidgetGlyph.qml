// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes

// A widget's sign from its manifest (widget.glyph): lines in the text's
// colour. Without one, a small empty square.
Item {
    id: sign
    property string path
    property color color: Theme.colors.text
    property real size: 18
    implicitWidth: size
    implicitHeight: size
    width: size
    height: size

    Shape {
        width: 18
        height: 18
        scale: sign.size / 18
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: sign.color
            strokeWidth: 1.6
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: sign.path !== "" ? sign.path : "M4.5 3h9a1.5 1.5 0 0 1 1.5 1.5v9a1.5 1.5 0 0 1-1.5 1.5h-9a1.5 1.5 0 0 1-1.5-1.5v-9a1.5 1.5 0 0 1 1.5-1.5z" }
        }
    }
}
