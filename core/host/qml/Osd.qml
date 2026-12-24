// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Shapes
import UShellNT
import UShellNT.Theme

// The on-screen display (Osd, osd.cpp): a small card with what changed -
// the volume or a display's brightness - and a bar; or the microphone
// muted or on for every app (its key, Osd::showMicrophone), without a bar. It watches audio/1 and
// brightness/1 itself and asks the host to show it with request(); the
// host places it, shows it without the focus and hides it again.
//
// The first values after the service (re)connects, and a change of the
// output device, show nothing: only a real change of the level does.
Rectangle {
    id: osd
    objectName: "osd"

    signal request(string kind, real value, bool muted, string label)

    // What shows, set by the host before it shows the window: "volume",
    // "brightness" or "microphone".
    property string kind: "volume"
    property real value: 0
    property bool muted: false
    property string label: ""

    // What Narrator says: "Volume 40%", "Brightness 70%", "Volume muted" -
    // once the keys rest (half a second), not on every step of a held key.
    // The card never takes the focus, so it is said as an announcement.
    readonly property string spoken: kind === "microphone" ? (muted ? qsTr("Microphone muted") : qsTr("Microphone on"))
                                     : (label !== "" ? label : kind === "brightness" ? qsTr("Brightness") : qsTr("Volume"))
                                       + " " + (muted ? qsTr("muted") : Math.round(value * 100) + "%")
    Accessible.role: Accessible.Indicator
    Accessible.name: spoken
    onSpokenChanged: speak.restart()
    // The host, each time it shows: said again even when the words are the
    // same as last time.
    function say() { speak.restart() }
    Timer {
        id: speak
        interval: 500
        onTriggered: {
            if (osd.Window.window && osd.Window.window.visible && typeof osd.Accessible.announce === "function")
                osd.Accessible.announce(osd.spoken)
        }
    }

    implicitWidth: 260
    implicitHeight: 64
    radius: Theme.metrics.radius !== undefined ? Theme.metrics.radius : 12
    color: Theme.colors.card
    border.color: Theme.colors.surfaceBorder
    border.width: 1

    // A fade in, unless the user asked for less motion.
    function appear() {
        if (Theme.reduceMotion) {
            osd.opacity = 1
        } else {
            osd.opacity = 0
            fadeIn.restart()
        }
    }
    NumberAnimation {
        id: fadeIn
        target: osd
        property: "opacity"
        to: 1
        duration: Theme.motion.fast !== undefined ? Theme.motion.fast : 120
    }

    // --- volume ---
    // Set by the host once something else uses the service.
    property bool watchAudio: false
    property bool watchBrightness: false

    readonly property var audio: watchAudio ? Services.get("audio", 1) : null
    property bool audioPrimed: false
    property string audioDevice: ""
    function audioState() {
        return audio !== null && audio.available && audio.hasDevice && audio.volume >= 0
    }
    function primeAudio() {
        audioPrimed = false
        if (audioState()) {
            audioDevice = audio.deviceName
            Qt.callLater(() => osd.audioPrimed = osd.audioState())
        }
    }
    function audioMoved() {
        if (!audioState())
            return primeAudio()
        if (!audioPrimed || audio.deviceName !== audioDevice)
            return primeAudio()
        osd.request("volume", audio.volume, audio.muted, audio.deviceName)
    }
    Connections {
        target: osd.audio
        ignoreUnknownSignals: true
        function onAvailableChanged() { osd.primeAudio() }
        function onHasDeviceChanged() { osd.primeAudio() }
        function onDeviceNameChanged() { osd.primeAudio() }
        function onVolumeChanged() { osd.audioMoved() }
        function onMutedChanged() { osd.audioMoved() }
    }

    // --- brightness ---
    readonly property var brightness: watchBrightness ? Services.get("brightness", 1) : null
    property var lastBrightness: null // id -> value, null until primed
    function readBrightness() {
        const map = {}
        const list = brightness !== null && brightness.available && brightness.displays ? brightness.displays : []
        for (let i = 0; i < list.length; ++i)
            map[list[i].id] = list[i]
        return map
    }
    function brightnessMoved() {
        const now = readBrightness()
        const before = lastBrightness
        lastBrightness = now
        if (before === null)
            return
        for (const id in now) {
            if (before[id] !== undefined && Math.abs(before[id].brightness - now[id].brightness) > 0.004) {
                osd.request("brightness", now[id].brightness, false, now[id].name)
                return
            }
        }
    }
    Connections {
        target: osd.brightness
        ignoreUnknownSignals: true
        function onAvailableChanged() { osd.lastBrightness = osd.brightness.available ? osd.readBrightness() : null }
        function onDisplaysChanged() { osd.brightnessMoved() }
    }

    onAudioChanged: primeAudio()
    onBrightnessChanged: lastBrightness = brightness !== null && brightness.available ? readBrightness() : null
    Component.onCompleted: {
        primeAudio()
        if (brightness !== null && brightness.available)
            lastBrightness = readBrightness()
    }

    Row {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12

        // A sun for the brightness; a speaker, crossed when muted.
        Item {
            objectName: "osdIcon"
            anchors.verticalCenter: parent.verticalCenter
            width: 24
            height: 24
            // Sun: a disc and eight rays.
            Item {
                anchors.fill: parent
                visible: osd.kind === "brightness"
                Rectangle {
                    anchors.centerIn: parent
                    width: 10; height: 10; radius: 5
                    color: Theme.colors.text
                }
                Repeater {
                    model: 8
                    delegate: Rectangle {
                        required property int index
                        x: parent.width / 2 - width / 2
                        y: 0
                        width: 2; height: 5; radius: 1
                        color: Theme.colors.text
                        transform: Rotation { origin.x: 1; origin.y: 12; angle: index * 45 }
                    }
                }
            }
            // Microphone: a capsule on its stand; a slash while muted.
            Item {
                objectName: "osdMicrophone"
                anchors.fill: parent
                visible: osd.kind === "microphone"
                Rectangle { x: 9; y: 3; width: 6; height: 11; radius: 3; color: Theme.colors.text }
                Rectangle { x: 11.25; y: 15; width: 1.5; height: 4; color: Theme.colors.text }
                Rectangle { x: 8; y: 19; width: 8; height: 1.5; radius: 0.75; color: Theme.colors.text }
                Rectangle {
                    visible: osd.muted
                    anchors.centerIn: parent
                    width: 2
                    height: 22
                    radius: 1
                    rotation: -45
                    color: Theme.colors.error
                }
            }
            // Speaker: a box and a cone, waves by loudness, a slash when muted.
            Shape {
                anchors.fill: parent
                visible: osd.kind === "volume"
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeWidth: 0
                    fillColor: Theme.colors.text
                    startX: 3; startY: 9
                    PathLine { x: 7; y: 9 }
                    PathLine { x: 12; y: 4 }
                    PathLine { x: 12; y: 20 }
                    PathLine { x: 7; y: 15 }
                    PathLine { x: 3; y: 15 }
                    PathLine { x: 3; y: 9 }
                }
                ShapePath {
                    strokeWidth: osd.muted || osd.value <= 0 ? 0 : 2
                    strokeColor: Theme.colors.text
                    fillColor: "transparent"
                    capStyle: ShapePath.RoundCap
                    startX: 15; startY: 9
                    PathArc { x: 15; y: 15; radiusX: 4; radiusY: 4 }
                }
                ShapePath {
                    strokeWidth: osd.muted || osd.value < 0.5 ? 0 : 2
                    strokeColor: Theme.colors.text
                    fillColor: "transparent"
                    capStyle: ShapePath.RoundCap
                    startX: 17; startY: 6
                    PathArc { x: 17; y: 18; radiusX: 7; radiusY: 7 }
                }
                ShapePath {
                    strokeWidth: osd.muted ? 2 : 0
                    strokeColor: Theme.colors.text
                    fillColor: "transparent"
                    capStyle: ShapePath.RoundCap
                    startX: 15; startY: 9
                    PathLine { x: 21; y: 15 }
                }
            }
        }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 24 - 12
            spacing: 6
            Row {
                width: parent.width
                Text {
                    objectName: "osdLabel"
                    width: parent.width - percent.width
                    text: osd.label !== "" ? osd.label
                          : osd.kind === "brightness" ? qsTr("Brightness") : osd.kind === "microphone" ? qsTr("Microphone") : qsTr("Volume")
                    elide: Text.ElideRight
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                Text {
                    id: percent
                    objectName: "osdValue"
                    text: osd.kind === "microphone" ? (osd.muted ? qsTr("Off", "microphone") : qsTr("On"))
                        : osd.muted ? qsTr("Muted") : Math.round(osd.value * 100) + "%"
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                    font.weight: Font.DemiBold
                    font.features: { "tnum": 1 }
                }
            }
            // The level (none for the microphone: on or muted is all there is).
            Rectangle {
                visible: osd.kind !== "microphone"
                width: parent.width
                height: 6
                radius: 3
                color: Theme.colors.highlight
                Rectangle {
                    objectName: "osdBar"
                    width: parent.width * Math.max(0, Math.min(1, osd.muted ? 0 : osd.value))
                    height: parent.height
                    radius: parent.radius
                    color: Theme.colors.accent
                    Behavior on width {
                        enabled: !Theme.reduceMotion
                        NumberAnimation { duration: 80 }
                    }
                }
            }
        }
    }
}
