// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes
import UShellNT.Theme

// The search's small drawings, all on a 24 x 24 grid and in one line's
// width: what has no icon of its own, and the actions beside a result.
Item {
    id: glyph
    property string kind: "command"
    property color color: Theme.colors.text
    // The line's width in the drawing's own size.
    property real line: 1.5

    readonly property var paths: ({
        "lens": "M10.5 4a6.5 6.5 0 1 0 0 13a6.5 6.5 0 1 0 0 -13M15.3 15.3L20.5 20.5",
        "folder": "M3.5 18.5V6.5A1 1 0 0 1 4.5 5.5H9L11 8H19.5A1 1 0 0 1 20.5 9V18.5A1 1 0 0 1 19.5 19.5H4.5A1 1 0 0 1 3.5 18.5Z",
        "copy": "M9 8H18.5A1 1 0 0 1 19.5 9V18.5A1 1 0 0 1 18.5 19.5H9A1 1 0 0 1 8 18.5V9A1 1 0 0 1 9 8ZM5.5 15.5A1 1 0 0 1 4.5 14.5V5.5A1 1 0 0 1 5.5 4.5H14.5A1 1 0 0 1 15.5 5.5",
        "shield": "M12 3.5L19 6V11.5C19 16 16 19 12 20.5C8 19 5 16 5 11.5V6Z",
        "close": "M6.5 6.5L17.5 17.5M17.5 6.5L6.5 17.5",
        "window": "M4.5 5.5H19.5A1 1 0 0 1 20.5 6.5V17.5A1 1 0 0 1 19.5 18.5H4.5A1 1 0 0 1 3.5 17.5V6.5A1 1 0 0 1 4.5 5.5ZM3.5 9.5H20.5",
        "gear": "M12 8.5a3.5 3.5 0 1 0 0 7a3.5 3.5 0 1 0 0 -7M12 5a7 7 0 1 0 0 14a7 7 0 1 0 0 -14M12 5V2.5M12 21.5V19M5 12H2.5M21.5 12H19M7.05 7.05L5.3 5.3M18.7 18.7L16.95 16.95M7.05 16.95L5.3 18.7M18.7 5.3L16.95 7.05",
        "globe": "M12 3.5a8.5 8.5 0 1 0 0 17a8.5 8.5 0 1 0 0 -17M3.5 12H20.5M12 3.5C7 8 7 16 12 20.5M12 3.5C17 8 17 16 12 20.5",
        "file": "M6.5 3.5H14L18.5 8V19.5A1 1 0 0 1 17.5 20.5H6.5A1 1 0 0 1 5.5 19.5V4.5A1 1 0 0 1 6.5 3.5ZM13.5 3.5V8.5H18.5",
        "remote": "M4.5 4.5H19.5A1 1 0 0 1 20.5 5.5V15A1 1 0 0 1 19.5 16H4.5A1 1 0 0 1 3.5 15V5.5A1 1 0 0 1 4.5 4.5ZM8.5 19.5H15.5M12 16V19.5",
        "command": "M5.5 7L10.5 12L5.5 17M12.5 17.5H18.5",
        "app": "M5.5 4.5H18.5A1 1 0 0 1 19.5 5.5V18.5A1 1 0 0 1 18.5 19.5H5.5A1 1 0 0 1 4.5 18.5V5.5A1 1 0 0 1 5.5 4.5Z"
    })
    implicitWidth: 18
    implicitHeight: 18

    Shape {
        width: 24
        height: 24
        scale: Math.min(glyph.width, glyph.height) / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            fillColor: "transparent"
            strokeColor: glyph.color
            strokeWidth: glyph.line * 24 / Math.max(1, Math.min(glyph.width, glyph.height))
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.paths[glyph.kind] || glyph.paths["command"] }
        }
    }
}
