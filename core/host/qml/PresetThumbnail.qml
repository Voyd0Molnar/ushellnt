// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT.Theme

// A drawn picture of a preset (Shell.presetPreview): a small screen in its
// colours with its bars where they sit and in their shapes; dots in the
// accent for apps. The presets panel and the welcome use it.
Rectangle {
    id: thumb
    property var preview: ({ bars: [] })
    readonly property real scaleX: width / 192
    implicitWidth: 128
    implicitHeight: 80
    radius: 6
    clip: true
    border.color: Theme.colors.surfaceBorder
    gradient: Gradient {
        GradientStop { position: 0; color: Qt.lighter(thumb.preview.background || "#888888", thumb.preview.dark ? 1.6 : 0.92) }
        GradientStop { position: 1; color: Qt.darker(thumb.preview.background || "#888888", thumb.preview.dark ? 1.2 : 1.12) }
    }

    // One bar along an edge: its whole length (bar, menu bar), a
    // capsule in the middle (dock) or one per group (islands).
    Repeater {
        model: thumb.preview.bars || []
        delegate: Item {
            id: bar
            required property var modelData
            readonly property bool vertical: modelData.edge === "left" || modelData.edge === "right"
            readonly property bool slim: modelData.shape === "menubar"
            readonly property real thickness: slim ? 5 : 9
            readonly property int widgets: modelData.start + modelData.center + modelData.end
            anchors.fill: parent

            // Rectangles for the pieces: [x, y, w, h] in the 128 × 80 picture.
            readonly property var pieces: {
                const W = thumb.width, H = thumb.height, t = thickness, g = slim ? 0 : 3
                const along = vertical ? H : W
                const at = (pos, len) => vertical
                    ? [modelData.edge === "left" ? g : W - g - t, pos, t, len]
                    : [pos, modelData.edge === "top" ? g : H - g - t, len, t]
                if (modelData.shape === "bar" || slim)
                    return [at(g, along - 2 * g)]
                if (modelData.shape === "islands") {
                    const out = []
                    const len = n => Math.min(along * 0.3, 8 + n * 5)
                    if (modelData.start > 0) out.push(at(g + 2, len(modelData.start)))
                    if (modelData.center > 0) out.push(at((along - len(modelData.center) * 2) / 2, len(modelData.center) * 2))
                    if (modelData.end > 0) out.push(at(along - g - 2 - len(modelData.end), len(modelData.end)))
                    return out
                }
                const len = Math.min(along - 8, 18 + widgets * 7 + modelData.center * 10)
                return [at((along - len) / 2, len)]
            }
            Repeater {
                model: bar.pieces
                delegate: Rectangle {
                    required property var modelData
                    x: modelData[0]; y: modelData[1]; width: modelData[2]; height: modelData[3]
                    radius: bar.slim ? 0 : Math.min(width, height) / 2
                    color: thumb.preview.surface
                    border.color: thumb.preview.surfaceBorder
                    border.width: 0.5
                }
            }
            // The apps: a few dots in the accent in the bar's middle.
            Row {
                visible: !bar.vertical && bar.modelData.center > 0 && !bar.slim
                spacing: 2
                x: (thumb.width - width) / 2
                y: bar.modelData.edge === "top" ? 3 + (bar.thickness - 3) / 2 : thumb.height - 3 - bar.thickness + (bar.thickness - 3) / 2
                Repeater {
                    model: 4
                    Rectangle { width: 3; height: 3; radius: 1.5; color: thumb.preview.accent }
                }
            }
        }
    }
}
