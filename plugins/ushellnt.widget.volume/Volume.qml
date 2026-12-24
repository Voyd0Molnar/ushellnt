// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes
import UShellNT
import UShellNT.Theme

// The volume of the default output device (audio/1). The mouse wheel turns
// it up and down, a click shows a slider, a middle click mutes.
// Settings: step (percent per wheel notch), showPercent.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false

    readonly property var audio: Services.get("audio", 1)
    readonly property bool ready: audio !== null && audio.available && audio.hasDevice
    readonly property real volume: ready ? audio.volume : -1
    readonly property bool muted: ready && audio.muted
    readonly property real step: (settings.step > 0 ? settings.step : 5) / 100
    // What the speaker draws: 0 silent, 1..3 waves by loudness.
    readonly property int level: !ready || muted || volume <= 0 ? 0 : volume < 0.34 ? 1 : volume < 0.67 ? 2 : 3
    readonly property string percentText: volume < 0 ? "-" : Math.round(volume * 100) + "%"
    readonly property string tip: !ready ? qsTr("No sound output")
                                         : audio.deviceName + ": " + (muted ? qsTr("muted") : percentText)

    // audio/1.1: undefined from a 1.0 provider, so read with a fallback.
    readonly property var devices: ready && root.audio.devices ? root.audio.devices : []
    readonly property var apps: ready && root.audio.apps ? root.audio.apps : []

    function toggleMute() {
        if (ready)
            audio.requestMuted(!muted)
    }
    function openPopup() { popup.openNear(root) }
    // Enter or Space with the keyboard on its tile (WidgetSlot): the slider
    // has the keyboard (arrows, M mutes), Tab goes on inside, Esc back to the tile.
    function keyboardActivate(tile) { popup.opened ? popup.close() : popup.openNear(root, tile || true) }

    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: muted ? qsTr("Unmute") : qsTr("Mute"), enabled: ready, run: () => root.toggleMute() },
                { text: qsTr("Sound settings"), run: () => Qt.openUrlExternally("ms-settings:sound") }]
    }

    // The volume step ("audio-volume-change": Windows' Default Beep, as its
    // own volume flyout plays), once a burst of changes has settled - a
    // slider drag or a spin of the wheel is one sound, not dozens. Never
    // while muted, never in a mode (Cinema, Game and Presentation stay
    // silent); shell sounds off, no sound.
    function stepped() { stepSound.restart() }
    Timer {
        id: stepSound
        objectName: "volumeStepSound"
        interval: 250
        onTriggered: {
            if (root.ready && !root.muted && Shell.mode === "" && !Shell.quiet)
                Shell.playSound("audio-volume-change")
        }
    }

    implicitWidth: row.implicitWidth + 8
    implicitHeight: Math.max(row.implicitHeight, 24)
    opacity: ready ? 1 : 0.5

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Speaker {
            anchors.verticalCenter: parent.verticalCenter
            level: root.level
            crossed: root.muted || !root.ready
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.settings.showPercent === true && !root.vertical
            text: root.muted ? qsTr("Muted") : root.percentText
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            font.weight: Font.DemiBold
        }
    }

    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler {
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        onTapped: (point, button) => button === Qt.MiddleButton ? root.toggleMute() : root.openPopup()
    }
    // Notches add up, so a touchpad's small steps count too.
    WheelHandler {
        property real rest: 0
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            if (!root.ready)
                return
            rest += (event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x) / 120
            const notches = Math.trunc(rest)
            if (notches !== 0) {
                rest -= notches
                root.audio.stepVolume(notches * root.step)
                root.stepped()
            }
        }
    }

    BarTip {
        visible: hover.hovered && !popup.opened
        text: root.tip
    }

    // In its own window: the bar is too small to hold it.
    Popover {
        id: popup
        objectName: "volumePopup"
        card: ColumnLayout {
            id: volumeCard
            spacing: 8
            // Opened with the mouse the card holds the keyboard, not the
            // slider: the arrows and M still work, with no focus ring after a
            // click (from the keyboard the slider has it: keyboardItem).
            focus: true
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Up || event.key === Qt.Key_Right) {
                    slider.increase()
                    slider.moved()
                } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Left) {
                    slider.decrease()
                    slider.moved()
                } else if (event.key === Qt.Key_M) {
                    root.toggleMute()
                } else {
                    return
                }
                event.accepted = true
            }
            // The output: a list to switch when there are several devices
            // (audio/1.1), else just its name.
            Text {
                visible: !deviceBox.visible
                Layout.preferredWidth: 328
                text: root.ready ? root.audio.deviceName : qsTr("No sound output")
                elide: Text.ElideRight
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            ComboBox {
                id: deviceBox
                objectName: "deviceBox"
                Accessible.name: qsTr("Output device")
                visible: root.devices.length > 1
                Layout.preferredWidth: 328
                model: root.devices
                textRole: "name"
                currentIndex: root.devices.findIndex(d => d.isDefault)
                onActivated: index => root.audio.setDefaultDevice(root.devices[index].id)
            }
            RowLayout {
                spacing: 8
                Layout.preferredHeight: 40
                ToolButton {
                    objectName: "muteButton"
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                    enabled: root.ready
                    Accessible.name: root.muted ? qsTr("Unmute") : qsTr("Mute")
                    onClicked: root.toggleMute()
                    contentItem: Speaker { level: root.level; crossed: root.muted || !root.ready }
                    ToolTip.text: root.muted ? qsTr("Unmute") : qsTr("Mute")
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                }
                Slider {
                    id: slider
                    objectName: "volumeSlider"
                    Layout.fillWidth: true
                    enabled: root.ready
                    from: 0
                    to: 1
                    // No stepSize: the Fluent style draws a tick for every step.
                    focusPolicy: Qt.TabFocus
                    Accessible.name: qsTr("Volume")
                    Accessible.description: root.muted ? qsTr("Muted") : root.percentText
                    onMoved: {
                        root.audio.requestVolume(Math.round(value * 100) / 100)
                        root.stepped()
                    }
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_M) { root.toggleMute(); event.accepted = true }
                    }
                }
                Text {
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignRight
                    text: root.percentText
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                    font.features: { "tnum": 1 }
                }
            }
            // The mixer (audio/1.1): every app playing sound, with its own
            // volume on top of the device's.
            Rectangle {
                visible: root.apps.length > 0
                Layout.fillWidth: true
                implicitHeight: 1
                color: Theme.colors.surfaceBorder
            }
            // By index: a new list (once a second from Core Audio) must not
            // rebuild the rows - that would drop a slider being dragged.
            Repeater {
                model: root.apps.length
                delegate: GridLayout {
                    id: appRow
                    required property int index
                    readonly property var modelData: root.apps[index] || ({ sessionId: "", name: "", volume: 0, muted: false, active: false })
                    // "System sounds", "App 1234": the provider's code in our language.
                    readonly property string appName: Shell.providerText(modelData, "name", "audio")
                    objectName: "app:" + modelData.sessionId
                    // The device's columns: a 32 px icon that mutes, the slider,
                    // the level - so every slider in the card is in one line.
                    // The name sits over the slider.
                    columns: 3
                    columnSpacing: 8
                    rowSpacing: 0
                    Layout.fillWidth: true
                    ToolButton {
                        objectName: "appMute"
                        Layout.rowSpan: 2
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        Accessible.name: appRow.modelData.muted ? qsTr("Unmute %1").arg(appRow.appName)
                                                                : qsTr("Mute %1").arg(appRow.appName)
                        onClicked: root.audio.requestAppMuted(appRow.modelData.sessionId, !appRow.modelData.muted)
                        // The app's icon, or its first letter; muted: the crossed speaker.
                        contentItem: Item {
                            Speaker {
                                anchors.centerIn: parent
                                visible: appRow.modelData.muted
                                crossed: true
                                color: Theme.colors.textSecondary
                            }
                            Rectangle {
                                objectName: "appIcon"
                                anchors.centerIn: parent
                                visible: !appRow.modelData.muted
                                width: 20
                                height: 20
                                radius: 5
                                color: appIcon.status === Image.Ready ? "transparent" : Theme.colors.highlight
                                Image {
                                    id: appIcon
                                    anchors.fill: parent
                                    source: appRow.modelData.iconUrl || ""
                                    sourceSize: Qt.size(44, 44)
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: true
                                }
                                Text {
                                    visible: appIcon.status !== Image.Ready
                                    anchors.centerIn: parent
                                    text: (appRow.appName || "?").charAt(0).toUpperCase()
                                    color: Theme.colors.text
                                    font.family: Theme.fonts.ui
                                    font.pixelSize: Math.round(11 * Theme.textScale)
                                    font.weight: Font.DemiBold
                                }
                            }
                        }
                        ToolTip.text: Accessible.name
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                    }
                    Text {
                        objectName: "appName"
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        // Over the slider's track, which starts half a knob in.
                        Layout.leftMargin: Math.round(appSlider.leftPadding + (appSlider.handle ? appSlider.handle.width / 2 : 0))
                        Layout.preferredWidth: 1 // a long name is cut, it never widens the card
                        text: appRow.appName
                        elide: Text.ElideRight
                        color: appRow.modelData.active ? Theme.colors.text : Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    Slider {
                        id: appSlider
                        objectName: "appSlider"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 24
                        Accessible.name: qsTr("Volume of %1").arg(appRow.appName)
                        Accessible.description: Math.round(appRow.modelData.volume * 100) + "%"
                        from: 0
                        to: 1
                        // Follows the app, except while it is dragged (a binding
                        // that read its own value made a binding loop).
                        Binding on value {
                            value: appRow.modelData.volume
                            when: !appSlider.pressed
                            restoreMode: Binding.RestoreNone
                        }
                        onMoved: root.audio.requestAppVolume(appRow.modelData.sessionId, Math.round(value * 100) / 100)
                    }
                    Text {
                        Layout.preferredWidth: 44
                        horizontalAlignment: Text.AlignRight
                        text: Math.round(appRow.modelData.volume * 100) + "%"
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(13 * Theme.textScale)
                        font.features: { "tnum": 1 }
                    }
                }
            }
            PopoverLink {
                text: qsTr("Sound settings")
                visible: Qt.platform.os === "windows" && !Shell.kiosk
                onClicked: { popup.close(); Qt.openUrlExternally("ms-settings:sound") }
            }
        }
        onOpened: if (!popup.fromKeyboard) volumeCard.forceActiveFocus()
        keyboardItem: slider
    }
    // The slider follows the device, except while it is dragged.
    Binding {
        target: slider
        property: "value"
        value: Math.max(0, root.volume)
        when: !slider.pressed
        restoreMode: Binding.RestoreNone
    }

    // A speaker with three waves (quiet, middle, loud), or a cross when muted
    // (docs/design/2026-12/5-sound-icon.svg, C). A wave the volume does not
    // reach is pale, so the icon is as wide at every volume; with high
    // contrast, which has no pale colour, it is left out. Drawn, so it looks
    // the same with every font and theme.
    component Speaker: Item {
        id: icon
        objectName: "speaker"
        property int level: 0
        property bool crossed: false
        property color color: Theme.colors.text
        readonly property int waves: crossed ? 0 : level
        readonly property color missing: Theme.highContrast ? "transparent" : Qt.alpha(color, 0.32 * color.a)
        implicitWidth: 22
        implicitHeight: 18

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: 1.6
                strokeColor: icon.color
                fillColor: icon.color
                joinStyle: ShapePath.RoundJoin
                startX: 2.6; startY: 6.9
                PathLine { x: 5.2; y: 6.9 }
                PathLine { x: 9.2; y: 3.6 }
                PathLine { x: 9.2; y: 14.4 }
                PathLine { x: 5.2; y: 11.1 }
                PathLine { x: 2.6; y: 11.1 }
                PathLine { x: 2.6; y: 6.9 }
            }
            ShapePath {
                strokeWidth: 1.6
                strokeColor: icon.crossed ? "transparent" : icon.waves >= 1 ? icon.color : icon.missing
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc { centerX: 10.1; centerY: 9; radiusX: 3.4; radiusY: 3.4; startAngle: -42; sweepAngle: 84 }
            }
            ShapePath {
                strokeWidth: 1.6
                strokeColor: icon.crossed ? "transparent" : icon.waves >= 2 ? icon.color : icon.missing
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc { centerX: 10.1; centerY: 9; radiusX: 6.6; radiusY: 6.6; startAngle: -46; sweepAngle: 92 }
            }
            ShapePath {
                strokeWidth: 1.6
                strokeColor: icon.crossed ? "transparent" : icon.waves >= 3 ? icon.color : icon.missing
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc { centerX: 10.1; centerY: 9; radiusX: 9.8; radiusY: 9.8; startAngle: -44; sweepAngle: 88 }
            }
            ShapePath {
                strokeWidth: 1.6
                strokeColor: icon.crossed ? icon.color : "transparent"
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                startX: 13; startY: 6.6
                PathLine { x: 17.8; y: 11.4 }
                PathMove { x: 17.8; y: 6.6 }
                PathLine { x: 13; y: 11.4 }
            }
        }
    }
}
