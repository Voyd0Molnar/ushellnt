// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center's sound card (audio/1): the output, a slider and mute.
// Keys on the slider: arrows step, M mutes.
Item {
    id: card
    objectName: "volumeCard"
    implicitHeight: column.implicitHeight

    readonly property var audio: Services.get("audio", 1)
    readonly property bool ready: audio !== null && audio.available && audio.hasDevice
    readonly property real volume: ready ? audio.volume : -1
    readonly property bool muted: ready && audio.muted
    readonly property string percentText: volume < 0 ? "-" : Math.round(volume * 100) + "%"

    function toggleMute() {
        if (ready)
            audio.requestMuted(!muted)
    }

    // The volume step sound once a drag has settled, as on the widget.
    Timer {
        id: stepSound
        interval: 250
        onTriggered: {
            if (card.ready && !card.muted && Shell.mode === "" && !Shell.quiet)
                Shell.playSound("audio-volume-change")
        }
    }

    // The speaker (a click mutes), the slider and the level on one row;
    // the device it plays on under the slider.
    ColumnLayout {
        id: column
        width: card.width
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            spacing: 8
            ToolButton {
                id: muteButton
                objectName: "mute"
                enabled: card.ready
                text: card.muted ? "" : ""
                font.family: Theme.fonts.ui // the glyphs fall back to the bundled Symbols Nerd Font
                font.pixelSize: Math.round(16 * Theme.textScale)
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                Accessible.name: card.muted ? qsTr("Unmute") : qsTr("Mute")
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: Accessible.name
                onClicked: card.toggleMute()
            }
            Slider {
                id: cardSlider
                objectName: "slider"
                Layout.fillWidth: true
                focus: true
                enabled: card.ready
                from: 0
                to: 1
                // Follows the device, except while it is dragged: the device's
                // answers to the drag would pull the handle back.
                Binding on value {
                    value: Math.max(0, card.volume)
                    when: !cardSlider.pressed
                    restoreMode: Binding.RestoreNone
                }
                onMoved: {
                    card.audio.requestVolume(Math.round(value * 100) / 100)
                    stepSound.restart()
                }
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_M) { card.toggleMute(); event.accepted = true }
                }
                Accessible.name: qsTr("Volume")
                Accessible.description: card.muted ? qsTr("Muted") : card.percentText
            }
            Text {
                objectName: "percent"
                Layout.preferredWidth: 44
                horizontalAlignment: Text.AlignRight
                text: card.muted ? qsTr("Muted") : card.percentText
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
                font.features: { "tnum": 1 }
            }
        }
        Text {
            objectName: "device"
            Layout.fillWidth: true
            // Under the slider's track, which starts half a knob in, and on
            // to the card's end: a device's name is long.
            Layout.leftMargin: 32 + 8 + Math.round(cardSlider.leftPadding + (cardSlider.handle ? cardSlider.handle.width / 2 : 0))
            text: card.ready ? card.audio.deviceName : qsTr("No sound output")
            elide: Text.ElideRight
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
    }
}
