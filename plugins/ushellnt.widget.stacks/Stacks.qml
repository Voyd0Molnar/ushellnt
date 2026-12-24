// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// The dock's last part (the accepted design, 2026-12-19): Downloads and the
// Recycle Bin, drawn as fanned stacks so they read as folders, not apps,
// after a thin line. A click opens the folder in File Explorer (the
// shell: addresses Windows knows them by).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property int barIconSize: 0
    property string edge: "bottom"
    // The dock's wave (IconWave): the stacks grow with the icons beside
    // them, by about half as much - they are places, not apps.
    property real magnify: 1
    property real wavePoint: 0
    property real waveAmount: 0
    readonly property bool magnifying: magnify > 1 && waveAmount > 0
    IconWave {
        id: iconWave
        point: root.wavePoint
        amount: root.waveAmount
        magnify: root.magnify
        iconSize: root.size
        pitch: root.size + 14
        strength: 0.55
    }
    // Where stack `i` stands along the bar: after the line, 8 px apart.
    readonly property real firstStack: (vertical ? row.y + line.height : row.x + line.width) + row.spacing
    readonly property var wave: magnifying ? iconWave.lay(places.map((p, i) => [firstStack + i * (size + row.spacing), size]))
                                           : iconWave.none
    readonly property real waveBefore: wave.before
    readonly property real waveAfter: wave.after
    readonly property int growFrom: edge === "top" ? Item.Top : edge === "left" ? Item.Left
                                  : edge === "right" ? Item.Right : Item.Bottom

    readonly property int size: barIconSize > 0 ? barIconSize : Theme.metrics.iconSize
    readonly property var places: [
        { id: "downloads", name: qsTr("Downloads"), url: "shell:Downloads",
          tint: Qt.tint(Theme.colors.surface, Qt.alpha(Theme.colors.accent, 0.22)), edge: Qt.alpha(Theme.colors.accent, 0.45),
          ink: Theme.colors.accent, shown: settings.downloads !== false },
        { id: "recycleBin", name: qsTr("Recycle Bin"), url: "shell:RecycleBinFolder",
          tint: Qt.tint(Theme.colors.surface, Qt.alpha(Theme.colors.text, 0.08)), edge: Theme.colors.surfaceBorder,
          ink: Theme.colors.textSecondary, shown: settings.recycleBin !== false }
    ].filter(p => p.shown)

    // Not in kiosk mode: no folders there, only the kiosk's apps.
    visible: !Shell.kiosk
    implicitWidth: !visible ? 0 : vertical ? size + 8 : line.width + 8 + places.length * (size + 8)
    implicitHeight: !visible ? 0 : vertical ? line.height + 8 + places.length * (size + 8) : size + 8

    Grid {
        id: row
        anchors.centerIn: parent
        flow: root.vertical ? Grid.TopToBottom : Grid.LeftToRight
        columns: root.vertical ? 1 : -1
        rows: root.vertical ? -1 : 1
        spacing: 8
        verticalItemAlignment: Grid.AlignVCenter
        horizontalItemAlignment: Grid.AlignHCenter

        Rectangle {
            id: line
            width: root.vertical ? root.size * 0.6 : 1
            height: root.vertical ? 1 : root.size * 0.8
            color: Theme.colors.text
            opacity: 0.25
            transform: Translate {
                x: root.vertical ? 0 : -root.waveBefore
                y: root.vertical ? -root.waveBefore : 0
            }
        }
        Repeater {
            model: root.places
            delegate: AbstractButton {
                id: stack
                required property var modelData
                required property int index
                readonly property real grown: root.wave.grown[index] || 1
                readonly property real waveShift: root.wave.shift[index] || 0
                objectName: "stack:" + modelData.id
                width: root.size
                height: root.size
                Accessible.name: modelData.name
                BarTip {
                    objectName: "stackTip"
                    parent: root
                    middle: (root.vertical ? row.y + stack.y : row.x + stack.x) + root.size / 2 + stack.waveShift
                    // As high as over the apps' icons, all along the dock.
                    reach: root.magnify > 1 ? 7 + root.size * root.magnify : 0
                    visible: over.hovered && !stack.pressed
                    text: stack.modelData.name
                }
                onClicked: Qt.openUrlExternally(modelData.url)
                property real press: pressed ? 0.94 : 1
                Behavior on press { NumberAnimation { duration: Theme.motion.fast } }
                transformOrigin: grown > 1 ? root.growFrom : Item.Center
                scale: press * grown
                transform: Translate {
                    x: root.vertical ? 0 : stack.waveShift
                    y: root.vertical ? stack.waveShift : 0
                }
                contentItem: Item {
                    // In here, not in the button: an item with a handler takes
                    // every mouse button, and the right click never came to
                    // the widget's menu (WidgetSlot).
                    HoverHandler { id: over }
                    // The sheets behind, fanned.
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: root.size * 0.06
                        radius: root.size * 0.18
                        rotation: -8
                        color: stack.modelData.edge
                        opacity: 0.6
                    }
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: root.size * 0.04
                        radius: root.size * 0.18
                        rotation: 5
                        color: stack.modelData.tint
                        opacity: 0.9
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: root.size * 0.2
                        color: stack.modelData.tint
                        border.width: 1
                        border.color: stack.modelData.edge
                    }
                    // The mark: an arrow down into a tray, or a bin.
                    Canvas {
                        id: mark
                        anchors.centerIn: parent
                        width: root.size * 0.5
                        height: root.size * 0.5
                        onPaint: {
                            const c = getContext("2d")
                            const w = width, h = height
                            c.reset()
                            c.strokeStyle = stack.modelData.ink
                            c.lineWidth = Math.max(1.4, w / 12)
                            c.lineCap = "round"
                            c.lineJoin = "round"
                            c.beginPath()
                            if (stack.modelData.id === "downloads") {
                                c.moveTo(w / 2, h * 0.08); c.lineTo(w / 2, h * 0.66)
                                c.moveTo(w * 0.24, h * 0.42); c.lineTo(w / 2, h * 0.68); c.lineTo(w * 0.76, h * 0.42)
                                c.moveTo(w * 0.12, h * 0.92); c.lineTo(w * 0.88, h * 0.92)
                            } else {
                                c.moveTo(w * 0.1, h * 0.2); c.lineTo(w * 0.9, h * 0.2)
                                c.moveTo(w * 0.38, h * 0.2); c.lineTo(w * 0.42, h * 0.06); c.lineTo(w * 0.58, h * 0.06); c.lineTo(w * 0.62, h * 0.2)
                                c.moveTo(w * 0.2, h * 0.2); c.lineTo(w * 0.28, h * 0.94); c.lineTo(w * 0.72, h * 0.94); c.lineTo(w * 0.8, h * 0.2)
                            }
                            c.stroke()
                        }
                        Component.onCompleted: requestPaint()
                    }
                }
                background: null
            }
        }
    }
}
