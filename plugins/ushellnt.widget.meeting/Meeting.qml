// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme
// The clock's iCalendar reader: the official plugins sit side by side.
import "../ushellnt.widget.clock/ical.js" as ICal
// One read of the calendars for every clock and meeting widget.
import "../ushellnt.widget.clock/calendars.js" as Calendars

// The next meeting from the user's calendars (.ics addresses, as the clock
// widget takes them): "Standup · in 12 min", "Standup · 20 min left" while
// it runs, "Planning · at 14:00" later on; a Join button from `joinBefore`
// minutes before the start when the event holds a Teams, Zoom, Meet or Webex
// link. A click lists the rest of the look-ahead with their Join buttons.
//
// The microphone (audio/1.2): while a call holds it (privacy/1) or a
// meeting runs, a button mutes the default recording device - every app at
// once - and shows red while it is muted.
//
// No room without a meeting ahead and nothing to mute.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false
    property string screen

    readonly property var audio: Services.get("audio", 1)
    readonly property var privacy: Services.get("privacy", 1)

    // The calendars, read every 15 minutes through the clock's shared read
    // (calendars.js): when a clock or another meeting widget with the same
    // addresses read them less than 14 minutes ago, that read is used. The
    // request is still this widget's own XMLHttpRequest (the net gate sees
    // the same request as before).
    property var events: []
    property string calendarError: ""
    readonly property var calendarUrls: String(settings.calendars || "").split(/[\s,]+/).filter(u => u.length > 0)
        .map(u => u.replace(/^webcal:/i, "https:"))
    // As the clock reads them: TZIDs through the shell's time zone database.
    function readCalendar(text) {
        return ICal.parse(text, (tzid, wall) => Shell.zoneOffset(tzid, wall))
    }
    function loadCalendars(force) {
        Calendars.load(calendarUrls, () => new XMLHttpRequest(), readCalendar, (list, failed) => {
            events = list
            calendarError = failed > 0 ? qsTr("%n calendar(s) could not be read", "", failed) : ""
        }, force === true, 14 * 60 * 1000)
    }
    onCalendarUrlsChanged: Qt.callLater(loadCalendars)
    // Game mode (Shell.quiet): the countdown goes on from what was read;
    // no download meanwhile, one when it ends.
    property bool missedCalendars: false
    // Every 15 min, every 30 on battery (docs/power.md).
    Timer {
        objectName: "calendarRefresh"
        interval: (Shell.powerSaving ? 30 : 15) * 60 * 1000; running: root.calendarUrls.length > 0; repeat: true
        onTriggered: Shell.quiet ? root.missedCalendars = true : root.loadCalendars()
    }
    Connections {
        target: Shell
        function onModeChanged() {
            if (!Shell.quiet && root.missedCalendars) {
                root.missedCalendars = false
                root.loadCalendars()
            }
        }
    }

    // Now, to the minute: woken on the next minute, only with calendars to
    // count down to (a widget without any costs nothing at rest).
    property real now: Date.now()
    Timer {
        id: minuteTick
        objectName: "minuteTick"
        // Not while nobody sees the countdown (docs/power.md).
        running: root.calendarUrls.length > 0 && !Shell.unseen
        onRunningChanged: if (running) root.now = Date.now()
        repeat: false
        interval: 60000 - (root.now % 60000) + 50
        onTriggered: { root.now = Date.now(); restart() }
    }
    Connections {
        target: Shell
        function onWoke() { root.now = Date.now(); minuteTick.restart() }
    }

    readonly property int joinBefore: settings.joinBefore >= 0 ? settings.joinBefore : 10
    readonly property int horizon: settings.horizon > 0 ? settings.horizon : 12
    // Timed meetings that have not ended, within the look-ahead, soonest first.
    readonly property var upcoming: {
        const from = new Date(now)
        const to = new Date(now + horizon * 3600000)
        return ICal.occurrences(events, from, to).filter(o => !o.allDay && o.end.getTime() > now)
            .sort((a, b) => a.start - b.start)
    }
    readonly property var next: upcoming.length > 0 ? upcoming[0] : null
    readonly property string link: next ? ICal.joinLink(next) : ""
    readonly property bool ongoing: next !== null && next.start.getTime() <= now
    readonly property bool joinable: link !== "" && (ongoing || next.start.getTime() - now <= joinBefore * 60000)

    function when(o) {
        const start = o.start.getTime(), end = o.end.getTime()
        if (start <= now)
            return qsTr("%n min left", "", Math.max(1, Math.ceil((end - now) / 60000)))
        const minutes = Math.ceil((start - now) / 60000)
        if (minutes < 60)
            return qsTr("in %n min", "", minutes)
        return qsTr("at %1").arg(o.start.toLocaleTimeString(Qt.locale(), Locale.ShortFormat))
    }
    readonly property string label: next ? (next.summary || qsTr("Meeting")) + "  ·  " + when(next) : ""

    // The microphone.
    readonly property bool micReady: audio !== null && audio.available && audio.hasMicrophone === true
    readonly property bool micInUse: privacy !== null && privacy.available
                                     && (privacy.inUse || []).some(r => r.kind === "microphone")
    readonly property bool micMuted: micReady && audio.microphoneMuted === true
    readonly property bool micShown: settings.microphone !== false && micReady && (micInUse || ongoing || micMuted)

    readonly property bool hasContent: next !== null || micShown

    // Said on its tile by Narrator: the meeting, and the microphone muted.
    readonly property string accessibleDescription: [label, micShown && micMuted ? qsTr("Microphone muted for every app") : ""]
        .filter(t => t !== "").join(", ")

    // Enter or Space on its tile: the card, with the meetings and the
    // microphone's switch - the keyboard's way to both.
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }
    visible: hasContent
    implicitWidth: hasContent ? row.implicitWidth + 10 : 0
    implicitHeight: hasContent ? Math.max(row.implicitHeight, 24) : 0

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Text {
            objectName: "meetingLabel"
            visible: root.next !== null && !root.vertical
            text: root.label
            textFormat: Text.PlainText
            color: root.ongoing ? Theme.colors.accent : Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 12 : 13) * Theme.barTextScale)
            elide: Text.ElideRight
            Layout.maximumWidth: 260
            Accessible.role: Accessible.Button
            Accessible.name: root.label
            Accessible.description: qsTr("Lists the meetings ahead")
            Accessible.onPressAction: card.opened ? card.close() : card.openNear(root)
            TapHandler { onTapped: card.opened ? card.close() : card.openNear(root) }
        }
        Button {
            objectName: "join"
            visible: root.joinable
            text: qsTr("Join")
            highlighted: true
            padding: 4
            leftPadding: 10
            rightPadding: 10
            font.pixelSize: Math.round(12 * Theme.barTextScale)
            onClicked: Qt.openUrlExternally(root.link)
        }
        // The microphone: a capsule and its stand; a slash while muted.
        Item {
            id: mic
            objectName: "microphone"
            visible: root.micShown
            implicitWidth: 22
            implicitHeight: 22
            readonly property color tone: root.micMuted ? Theme.colors.error : Theme.colors.text
            // A switch to Narrator: on while muted (the slash says it too).
            Accessible.role: Accessible.CheckBox
            Accessible.checkable: true
            Accessible.checked: root.micMuted
            Accessible.name: qsTr("Mute the microphone for every app")
            Accessible.description: root.micReady ? root.audio.microphoneName : ""
            Accessible.onToggleAction: root.audio.requestMicrophoneMuted(!root.micMuted)
            Accessible.onPressAction: root.audio.requestMicrophoneMuted(!root.micMuted)
            Rectangle {
                anchors.fill: parent
                radius: width / 2
                color: root.micMuted ? Qt.alpha(Theme.colors.error, 0.18) : micHover.hovered ? Qt.alpha(Theme.colors.text, 0.1) : "transparent"
            }
            Rectangle { x: 8; y: 4; width: 6; height: 10; radius: 3; color: mic.tone }
            Rectangle { x: 10.25; y: 15; width: 1.5; height: 3; color: mic.tone }
            Rectangle { x: 7.5; y: 18; width: 7; height: 1.5; radius: 0.75; color: mic.tone }
            Rectangle {
                visible: root.micMuted
                anchors.centerIn: parent
                width: 2
                height: 20
                radius: 1
                rotation: -45
                color: Theme.colors.error
            }
            HoverHandler { id: micHover }
            // In its own window: inside the low bar it would cover the button.
            BarTip {
                visible: micHover.hovered
                text: (root.micMuted ? qsTr("Microphone muted for every app - click to unmute")
                                     : qsTr("Mute the microphone for every app")) + "\n" + (root.micReady ? root.audio.microphoneName : "")
            }
            TapHandler { onTapped: root.audio.requestMicrophoneMuted(!root.micMuted) }
        }
    }

    Popover {
        id: card
        objectName: "meetingCard"
        content: Component { ColumnLayout {
            spacing: 8
            Label {
                visible: root.calendarError !== ""
                text: root.calendarError
                textFormat: Text.PlainText
                color: Theme.colors.error
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(12 * Theme.textScale)
            }
            Switch {
                objectName: "microphoneSwitch"
                visible: root.micShown
                text: qsTr("Mute the microphone for every app")
                checked: root.micMuted
                onToggled: root.audio.requestMicrophoneMuted(checked)
            }
            Repeater {
                model: Math.min(root.upcoming.length, 8)
                delegate: RowLayout {
                    id: entry
                    required property int index
                    readonly property var o: root.upcoming[index]
                    readonly property string link: o ? ICal.joinLink(o) : ""
                    spacing: 12
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        Layout.minimumWidth: 200
                        Label {
                            text: entry.o ? entry.o.summary || qsTr("Meeting") : ""
                            textFormat: Text.PlainText
                            color: Theme.colors.text
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(13 * Theme.textScale)
                            font.bold: entry.index === 0
                        }
                        Label {
                            text: entry.o ? entry.o.start.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) + " – "
                                            + entry.o.end.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) + "  ·  " + root.when(entry.o) : ""
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                    Button {
                        visible: entry.link !== ""
                        text: qsTr("Join")
                        onClicked: { Qt.openUrlExternally(entry.link); card.close() }
                    }
                }
            }
        } }
    }
}
