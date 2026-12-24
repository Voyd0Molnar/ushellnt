// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The brightness of this screen's display (brightness/1): a drawn sun, the
// wheel turns it up and down ("step" %, notches add up so touchpads work),
// a click shows a slider for every display. A display the provider cannot
// place on a screen (a laptop's own panel through WMI) counts for every
// screen. No room taken when nothing can be dimmed (a desktop whose
// monitors do not answer DDC/CI, or a virtual machine).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var service: Services.get("brightness", 1)
    readonly property bool ready: service !== null && service.available
    readonly property var displays: ready && service.displays ? service.displays : []
    // This screen's display, else one with no screen (the laptop's panel), else the first.
    readonly property var display: {
        const own = displays.find(d => d.screen && d.screen === root.screen)
        return own || displays.find(d => !d.screen) || displays[0] || null
    }
    readonly property real level: display ? display.brightness : -1
    readonly property string percentText: level < 0 ? "–" : Math.round(level * 100) + "%"
    readonly property string tip: display ? Shell.providerText(display, "name", "brightness") + ": " + percentText : qsTr("No display to dim")
    readonly property real step: Math.max(1, Number(settings.step) || 5) / 100

    visible: display !== null
    implicitWidth: visible ? row.implicitWidth + 8 : 0
    implicitHeight: visible ? Math.max(row.implicitHeight, 22) : 0

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Sun {
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 16 : 20
            height: width
            level: Math.max(0, root.level)
        }
        Text {
            objectName: "brightnessPercent"
            visible: root.settings.showPercent === true
            anchors.verticalCenter: parent.verticalCenter
            text: root.percentText
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 12 : 13) * Theme.barTextScale)
        }
    }

    // The wheel: notches (120 units) add up, so a touchpad's small steps count too.
    property real wheelRest: 0
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (!root.display)
                return
            root.wheelRest += event.angleDelta.y
            const notches = Math.trunc(root.wheelRest / 120)
            if (notches !== 0) {
                root.wheelRest -= notches * 120
                root.service.stepBrightness(root.display.id, notches * root.step)
            }
        }
    }
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }
    TapHandler { onTapped: card.opened ? card.close() : card.openNear(root) }
    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }

    Popover {
        id: card
        objectName: "brightnessCard"
        content: Component { ColumnLayout {
            spacing: 10
            Repeater {
                // By index: a new list must not drop a slider being dragged.
                model: root.displays.length
                delegate: ColumnLayout {
                    id: entry
                    required property int index
                    readonly property var d: root.displays[index] || ({ id: "", name: "", brightness: 0 })
                    objectName: "display:" + d.id
                    spacing: 2
                    Label {
                        text: Shell.providerText(entry.d, "name", "brightness") + (entry.d.screen === root.screen ? "  ·  " + qsTr("this screen") : "")
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    RowLayout {
                        Sun { implicitWidth: 18; implicitHeight: 18; level: entry.d.brightness }
                        Slider {
                            objectName: "brightnessSlider"
                            Accessible.name: qsTr("Brightness of %1").arg(Shell.providerText(entry.d, "name", "brightness"))
                            Layout.preferredWidth: 220
                            from: 0
                            to: 1
                            value: pressed ? value : entry.d.brightness
                            onMoved: root.service.setBrightness(entry.d.id, Math.round(value * 100) / 100)
                        }
                        Label {
                            Layout.preferredWidth: 36
                            horizontalAlignment: Text.AlignRight
                            text: Math.round(entry.d.brightness * 100) + "%"
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                        }
                    }
                }
            }
        } }
    }

    // A sun: a disc, and rays that grow with the brightness.
    component Sun: Canvas {
        id: sun
        property real level: 1
        onLevelChanged: requestPaint()
        onWidthChanged: requestPaint()
        readonly property color ink: Theme.colors.text
        onInkChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const c = width / 2, r = width * 0.2
            ctx.fillStyle = ink
            ctx.strokeStyle = ink
            ctx.lineCap = "round"
            ctx.lineWidth = Math.max(1, width * 0.08)
            ctx.beginPath()
            ctx.arc(c, c, r, 0, 2 * Math.PI)
            ctx.fill()
            const len = width * (0.08 + 0.16 * Math.max(0, Math.min(1, level)))
            for (let i = 0; i < 8; ++i) {
                const a = i * Math.PI / 4
                ctx.beginPath()
                ctx.moveTo(c + Math.cos(a) * r * 1.6, c + Math.sin(a) * r * 1.6)
                ctx.lineTo(c + Math.cos(a) * (r * 1.6 + len), c + Math.sin(a) * (r * 1.6 + len))
                ctx.stroke()
            }
        }
    }
}
