// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT.Theme

// The Now Playing card: the cover, the song, a seek bar with the times,
// previous / play / next, and the other players to switch to.
Popover {
    id: card
    required property Item player
    readonly property var media: player.media


    content: Component { ColumnLayout {
        spacing: 10

        RowLayout {
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 96
                Layout.preferredHeight: 96
                radius: 8
                color: Theme.colors.highlight
                clip: true
                Text {
                    visible: bigArt.status !== Image.Ready
                    anchors.centerIn: parent
                    text: "♪"
                    color: Theme.colors.textSecondary
                    font.pixelSize: 44
                }
                Image {
                    id: bigArt
                    anchors.fill: parent
                    source: card.player.ready ? card.media.artworkUrl : ""
                    sourceSize: Qt.size(192, 192)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }
            }
            ColumnLayout {
                Layout.preferredWidth: 200
                spacing: 2
                Label {
                    objectName: "cardTitle"
                    Layout.fillWidth: true
                    text: card.player.ready ? card.player.title : qsTr("Nothing is playing")
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(15 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: card.player.ready ? [card.media.artist, card.media.album].filter(t => t).join(" · ") : ""
                    elide: Text.ElideRight
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                Label {
                    Layout.fillWidth: true
                    visible: card.player.ready
                    text: card.player.ready ? card.media.sourceAppName : ""
                    elide: Text.ElideRight
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
            }
        }

        // Seeking (when the player allows it) and the times.
        ColumnLayout {
            visible: card.player.fraction >= 0
            spacing: 0
            Slider {
                id: seek
                objectName: "seek"
                Accessible.name: qsTr("Position in the track")
                Layout.fillWidth: true
                from: 0
                to: 1
                enabled: card.player.ready && card.media.canSeek
                value: pressed ? value : Math.max(0, card.player.fraction)
                onMoved: if (!pressed) card.media.seek(Math.round(value * card.media.durationMs))
                onPressedChanged: if (!pressed) card.media.seek(Math.round(value * card.media.durationMs))
            }
            RowLayout {
                Label {
                    text: card.player.format(seek.pressed ? seek.value * card.media.durationMs : card.player.position)
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: card.player.format(card.player.ready ? card.media.durationMs : -1)
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 12
            RoundButton {
                objectName: "previous"
                enabled: card.player.ready && card.media.canPrevious
                Accessible.name: qsTr("Previous")
                onClicked: card.media.previous()
                contentItem: Item { MediaGlyph { anchors.centerIn: parent; kind: "previous"; width: 14; height: 14 } }
            }
            RoundButton {
                objectName: "cardPlayPause"
                implicitWidth: 44
                implicitHeight: 44
                highlighted: true
                enabled: card.player.ready && (card.player.playing ? card.media.canPause : card.media.canPlay)
                Accessible.name: card.player.playing ? qsTr("Pause") : qsTr("Play")
                onClicked: card.media.playPause()
                contentItem: Item { MediaGlyph { anchors.centerIn: parent; kind: card.player.playing ? "pause" : "play"; color: Theme.colors.onAccent; width: 16; height: 16 } }
            }
            RoundButton {
                objectName: "next"
                enabled: card.player.ready && card.media.canNext
                Accessible.name: qsTr("Next")
                onClicked: card.media.next()
                contentItem: Item { MediaGlyph { anchors.centerIn: parent; kind: "next"; width: 14; height: 14 } }
            }
        }

        // Other players (a browser and a music app at once).
        Repeater {
            model: card.player.ready ? card.media.sessions : null
            delegate: ItemDelegate {
                required property string sourceAppId
                required property string sourceAppName
                required property string title
                required property bool current
                visible: !current
                Layout.fillWidth: true
                text: sourceAppName + (title ? " · " + title : "")
                onClicked: card.media.selectSession(sourceAppId)
            }
        }
    } }
}
