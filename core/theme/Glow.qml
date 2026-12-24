// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes

// The light under the pointer, as on Gloss's taskbar: a soft radial glow
// rising from the lower edge of a button. Only in themes with
// glass.glow > 0 (Gloss); invisible elsewhere and in high contrast.
//
//   Glow { anchors.fill: parent; on: hover.hovered }
Item {
    id: glow

    property bool on: false
    property color color: Theme.colors.highlight
    property real radius: Theme.metrics.radiusSmall
    readonly property real strength: Theme.glass.glow || 0

    visible: strength > 0 && opacity > 0
    opacity: on ? strength : 0
    Behavior on opacity { NumberAnimation { duration: Theme.motion.fast } }

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeWidth: -1
            fillGradient: RadialGradient {
                centerX: glow.width / 2
                centerY: glow.height
                centerRadius: Math.max(glow.width * 0.7, glow.height)
                focalX: centerX
                focalY: centerY
                GradientStop { position: 0; color: Qt.rgba(glow.color.r, glow.color.g, glow.color.b, 0.85) }
                GradientStop { position: 0.55; color: Qt.rgba(glow.color.r, glow.color.g, glow.color.b, 0.25) }
                GradientStop { position: 1; color: Qt.rgba(glow.color.r, glow.color.g, glow.color.b, 0) }
            }
            PathRectangle {
                width: glow.width
                height: glow.height
                radius: glow.radius
            }
        }
    }
}
