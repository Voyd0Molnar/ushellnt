// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme

// What is playing (media/1): the cover, the title and the artist, a play /
// pause button and a thin progress line. A click opens the card (bigger
// cover, seeking, previous / next, other players); a middle click plays or
// pauses. Takes no room when nothing plays, unless "showIdle".
// Settings: showIdle, showNext (a next button beside play).
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property var media: Services.get("media", 1)
    readonly property bool ready: media !== null && media.available && media.hasSession
    readonly property bool playing: ready && media.status === 1
    readonly property string title: ready ? media.title : ""
    readonly property string artist: ready ? media.artist : ""
    readonly property string tip: !ready ? qsTr("Nothing is playing")
                                         : [title, artist, media.sourceAppName].filter(t => t).join(" · ")
    readonly property bool shown: ready || settings.showIdle === true

    // Where the song is, in ms: the provider gives a position and its time.
    property real now: Date.now()
    readonly property real position: {
        if (!ready || media.positionMs < 0)
            return -1
        const at = media.positionTime ? new Date(media.positionTime).getTime() : now
        // `now` may be older than the provider's time stamp: never backwards.
        const p = media.positionMs + (playing ? Math.max(0, now - at) * media.playbackRate : 0)
        return media.durationMs > 0 ? Math.min(p, media.durationMs) : p
    }
    readonly property real fraction: ready && media.durationMs > 0 && position >= 0 ? position / media.durationMs : -1
    Connections {
        target: root.ready ? root.media : null
        function onPositionTimeChanged() { root.now = Date.now() }
    }
    // The position moves on its own while playing; shown only while someone
    // can see it (not locked, the displays lit). Back, it reads the time at
    // once.
    Timer {
        running: root.playing && (root.visible || card.opened) && !Shell.unseen
        onRunningChanged: if (running) root.now = Date.now()
        // The position shows whole seconds: once a second is enough.
        interval: 1000
        repeat: true
        onTriggered: root.now = Date.now()
    }

    function format(ms) {
        if (ms < 0)
            return "-:--"
        const s = Math.floor(ms / 1000)
        const h = Math.floor(s / 3600)
        const m = Math.floor(s / 60) % 60
        const sec = String(s % 60).padStart(2, "0")
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + sec : m + ":" + sec
    }

    visible: shown
    implicitWidth: shown ? row.implicitWidth + 8 : 0
    implicitHeight: shown ? row.implicitHeight : 0
    opacity: ready ? 1 : 0.6

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 8

        // The cover, or a note when there is none.
        Rectangle {
            id: cover
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 18 : 30
            height: width
            radius: root.compact ? 3 : 6
            color: Theme.colors.highlight
            clip: true
            Text {
                visible: art.status !== Image.Ready
                anchors.centerIn: parent
                text: "♪"
                color: Theme.colors.textSecondary
                font.pixelSize: parent.height * 0.6
            }
            Image {
                id: art
                anchors.fill: parent
                source: root.ready ? root.media.artworkUrl : ""
                sourceSize: Qt.size(64, 64)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
            }
        }

        Column {
            visible: !root.vertical
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(Math.max(titleText.implicitWidth, artistText.implicitWidth), root.compact ? 220 : 160)
            spacing: 1
            Text {
                id: titleText
                objectName: "title"
                width: parent.width
                text: root.ready ? (root.compact && root.artist ? root.title + " – " + root.artist : root.title)
                                 : qsTr("Nothing is playing")
                elide: Text.ElideRight
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round((root.compact ? 12 : 12) * Theme.barTextScale)
                font.weight: Font.DemiBold
            }
            Text {
                id: artistText
                visible: !root.compact && text.length > 0
                width: parent.width
                text: root.artist
                elide: Text.ElideRight
                color: Theme.colors.textSecondary
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(11 * Theme.barTextScale)
            }
            // Progress.
            Rectangle {
                visible: !root.compact && root.fraction >= 0
                width: parent.width
                height: 2
                radius: 1
                color: Theme.colors.highlight
                Rectangle {
                    width: parent.width * Math.max(0, root.fraction)
                    height: parent.height
                    radius: 1
                    color: Theme.colors.accent
                }
            }
        }

        RoundButton {
            id: playButton
            objectName: "playPause"
            visible: root.ready
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 20 : 26
            height: width
            flat: true
            enabled: root.playing ? root.media.canPause : root.media.canPlay
            Accessible.name: root.playing ? qsTr("Pause") : qsTr("Play")
            onClicked: root.media.playPause()
            contentItem: Item { MediaGlyph { anchors.centerIn: parent; kind: root.playing ? "pause" : "play"
                width: playButton.width * 0.45
                height: width } }
        }
        RoundButton {
            visible: root.ready && root.settings.showNext === true
            anchors.verticalCenter: parent.verticalCenter
            width: playButton.width
            height: width
            flat: true
            enabled: root.ready && root.media.canNext
            Accessible.name: qsTr("Next")
            onClicked: root.media.next()
            contentItem: Item { MediaGlyph { anchors.centerIn: parent; kind: "next"; width: playButton.width * 0.45; height: width } }
        }
    }

    // Enter or Space on its tile: the card, the keyboard in it.
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }

    // A click: the card; a middle click: play / pause. Not on the buttons.
    TapHandler {
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        onTapped: (point, button) => {
            if (button === Qt.MiddleButton) {
                if (root.ready)
                    root.media.playPause()
            } else if (card.opened) {
                card.close()
            } else {
                card.openNear(root)
            }
        }
    }
    HoverHandler { id: hover }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }

    NowPlayingCard {
        id: card
        objectName: "nowPlayingCard"
        player: root
    }
}
