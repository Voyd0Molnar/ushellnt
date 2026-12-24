// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme

// The Control Center's "Now playing" card (media/1): the cover, the title
// and artist, previous / play-pause / next. Left out while nothing plays.
Item {
    id: card
    objectName: "nowPlayingCard"
    implicitHeight: row.implicitHeight

    readonly property var media: Services.get("media", 1)
    readonly property bool has: media !== null && media.available && media.hasSession
    readonly property bool playing: has && media.status === 1 // Playing
    // Nothing is playing: the Control Center leaves the card out.
    readonly property bool empty: !has

    RowLayout {
        id: row
        width: card.width
        spacing: 10
        Rectangle {
            implicitWidth: 40
            implicitHeight: 40
            radius: 7
            color: Theme.colors.highlight
            visible: card.has
            Image {
                anchors.fill: parent
                source: card.has ? card.media.artworkUrl : ""
                sourceSize: Qt.size(80, 80)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Text {
                objectName: "title"
                Layout.fillWidth: true
                text: card.has ? card.media.title : qsTr("Nothing is playing")
                elide: Text.ElideRight
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                visible: card.has
                text: card.has ? (card.media.artist || card.media.sourceAppName) : ""
                elide: Text.ElideRight
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
        }
        ToolButton {
            objectName: "previous"
            visible: card.has
            enabled: card.has && card.media.canPrevious
            // Drawn: the signs of the font are Windows' coloured emoji.
            contentItem: Item { opacity: enabled ? 1 : 0.4; MediaGlyph { anchors.centerIn: parent; kind: "previous"; width: 14; height: 14 } }
            onClicked: card.media.previous()
            Accessible.name: qsTr("Previous")
        }
        ToolButton {
            objectName: "playPause"
            visible: card.has
            focus: true
            enabled: card.has && (card.media.canPlay || card.media.canPause)
            contentItem: Item { opacity: enabled ? 1 : 0.4; MediaGlyph { anchors.centerIn: parent; kind: card.playing ? "pause" : "play"; width: 14; height: 14 } }
            onClicked: card.media.playPause()
            Accessible.name: card.playing ? qsTr("Pause") : qsTr("Play")
        }
        ToolButton {
            objectName: "next"
            visible: card.has
            enabled: card.has && card.media.canNext
            contentItem: Item { opacity: enabled ? 1 : 0.4; MediaGlyph { anchors.centerIn: parent; kind: "next"; width: 14; height: 14 } }
            onClicked: card.media.next()
            Accessible.name: qsTr("Next")
        }
    }
}
