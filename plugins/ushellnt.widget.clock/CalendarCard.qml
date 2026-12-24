// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme
import "ical.js" as ICal

// The calendar card: a month (weeks start as the regional settings say,
// unless "weekStart" says otherwise; ISO week numbers if asked), a dot
// under days with events, and the selected day's events below.
Popover {
    id: card
    required property Item clock

    // The month shown and the day picked.
    property date month: new Date()
    property date selected: new Date()
    // the popover's own padding (16)

    // Monday 1 … Sunday 7 (Qt's numbering), from the regional settings.
    readonly property int firstDay: {
        switch (clock.settings.weekStart) {
        case "monday": return Qt.Monday
        case "sunday": return Qt.Sunday
        case "saturday": return Qt.Saturday
        default: return Qt.locale().firstDayOfWeek
        }
    }
    readonly property bool weekNumbers: clock.settings.showWeekNumbers === true

    // The 42 days of the grid, from the week holding the 1st.
    readonly property var days: {
        const first = new Date(month.getFullYear(), month.getMonth(), 1)
        const jsFirst = firstDay % 7 // Qt.Sunday (7) is JS's 0
        const back = (first.getDay() - jsFirst + 7) % 7
        const out = []
        for (let i = 0; i < 42; ++i)
            out.push(new Date(first.getFullYear(), first.getMonth(), 1 - back + i))
        return out
    }
    // Events of the six weeks shown: "y-m-d" -> count.
    readonly property var busy: {
        const map = {}
        if (days.length === 0)
            return map
        const from = days[0], to = new Date(days[41].getFullYear(), days[41].getMonth(), days[41].getDate() + 1)
        for (const o of ICal.occurrences(clock.events, from, to)) {
            // Every day it touches (a holiday over three days).
            for (let d = new Date(o.start.getFullYear(), o.start.getMonth(), o.start.getDate());
                 d < o.end || (o.end - o.start === 0 && d <= o.start); d = new Date(d.getFullYear(), d.getMonth(), d.getDate() + 1)) {
                const key = d.getFullYear() + "-" + d.getMonth() + "-" + d.getDate()
                map[key] = (map[key] || 0) + 1
            }
        }
        return map
    }
    readonly property var dayEvents: {
        const from = new Date(selected.getFullYear(), selected.getMonth(), selected.getDate())
        return ICal.occurrences(clock.events, from, new Date(from.getFullYear(), from.getMonth(), from.getDate() + 1))
    }

    function sameDay(a, b) {
        return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate()
    }
    // ISO 8601 week number.
    function isoWeek(d) {
        const t = new Date(Date.UTC(d.getFullYear(), d.getMonth(), d.getDate()))
        const day = t.getUTCDay() || 7
        t.setUTCDate(t.getUTCDate() + 4 - day)
        const yearStart = new Date(Date.UTC(t.getUTCFullYear(), 0, 1))
        return Math.ceil(((t - yearStart) / 86400000 + 1) / 7)
    }
    function showToday() {
        month = new Date()
        selected = new Date()
    }
    onAboutToShow: {
        showToday()
        if (card.clock.notices) {
            NotificationCenter.refresh() // what Windows has now, not at its next look
            NotificationCenter.seen() // looked at: the clock's badge goes
        }
    }
    function seenNow() { NotificationCenter.seen() }
    // One that comes while the calendar is open is seen as well.
    onLatestChanged: {
        if (card.clock.notices && card.opened)
            Qt.callLater(card.seenNow)
    }
    // The newest notifications (Notices' centre, newest first), at most three.
    readonly property var latest: card.clock.notices ? NotificationCenter.history.slice(0, 3) : []
    function when(t) {
        const d = new Date(t)
        return d.toDateString() === new Date().toDateString() ? Qt.formatTime(d, card.clock.shortTime)
                                                               : Qt.formatDateTime(d, "d MMM, " + card.clock.shortTime)
    }
    // The day picked from the keyboard: by `by` days (a month with "month").
    function moveDay(by, unit) {
        const d = card.selected
        // A month on: the same date, or that month's last day (31 Jan -> 28 Feb).
        const next = unit === "month"
            ? new Date(d.getFullYear(), d.getMonth() + by,
                       Math.min(d.getDate(), new Date(d.getFullYear(), d.getMonth() + by + 1, 0).getDate()))
            : new Date(d.getFullYear(), d.getMonth(), d.getDate() + by)
        card.selected = next
        if (next.getMonth() !== card.month.getMonth() || next.getFullYear() !== card.month.getFullYear())
            card.month = new Date(next.getFullYear(), next.getMonth(), 1)
    }
    // What a screen reader says for a day: the date and its events.
    function dayName(d) {
        const n = card.busy[d.getFullYear() + "-" + d.getMonth() + "-" + d.getDate()] || 0
        return d.toLocaleDateString(Qt.locale(), Locale.LongFormat) + (n > 0 ? ", " + qsTr("%n event(s)", "", n) : "")
    }
    // From the keyboard the days take it first: arrows move the day (set
    // by the grid itself: the card is built on its first opening).

    content: Component { ColumnLayout {
        spacing: 8

        // The date, big; the month with arrows.
        Label {
            text: new Date().toLocaleDateString(Qt.locale(), Locale.LongFormat)
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(14 * Theme.textScale)
            font.weight: Font.DemiBold
        }
        RowLayout {
            Label {
                objectName: "monthTitle"
                Layout.fillWidth: true
                // The month's own name ("grudzień", not "grudnia" as in a date).
                text: {
                    const name = Qt.locale().standaloneMonthName(card.month.getMonth(), Locale.LongFormat)
                    return name.charAt(0).toUpperCase() + name.slice(1) + " " + card.month.getFullYear()
                }
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(13 * Theme.textScale)
            }
            ToolButton {
                text: "‹"
                objectName: "previousMonth"
                onClicked: card.month = new Date(card.month.getFullYear(), card.month.getMonth() - 1, 1)
                Accessible.name: qsTr("Previous month")
            }
            ToolButton {
                text: qsTr("Today")
                onClicked: card.showToday()
            }
            ToolButton {
                text: "›"
                objectName: "nextMonth"
                onClicked: card.month = new Date(card.month.getFullYear(), card.month.getMonth() + 1, 1)
                Accessible.name: qsTr("Next month")
            }
        }

        // Keyboard: arrows a day and a week, Page Up and Page Down a
        // month, Home today; a ring on the day picked.
        GridLayout {
            id: dayGrid
            objectName: "dayGrid"
            Component.onCompleted: card.keyboardItem = dayGrid
            columns: card.weekNumbers ? 8 : 7
            Layout.alignment: Qt.AlignHCenter
            columnSpacing: 4
            rowSpacing: 0
            activeFocusOnTab: true
            Accessible.role: Accessible.Table
            Accessible.name: card.dayName(card.selected)
            Accessible.focusable: true
            Accessible.focused: activeFocus
            Keys.onPressed: event => {
                const rtl = Qt.application.layoutDirection === Qt.RightToLeft
                if (event.key === Qt.Key_Left)
                    card.moveDay(rtl ? 1 : -1)
                else if (event.key === Qt.Key_Right)
                    card.moveDay(rtl ? -1 : 1)
                else if (event.key === Qt.Key_Up)
                    card.moveDay(-7)
                else if (event.key === Qt.Key_Down)
                    card.moveDay(7)
                else if (event.key === Qt.Key_PageUp)
                    card.moveDay(-1, "month")
                else if (event.key === Qt.Key_PageDown)
                    card.moveDay(1, "month")
                else if (event.key === Qt.Key_Home)
                    card.showToday()
                else
                    return
                event.accepted = true
            }

            // Week days, starting where the region starts them.
            Item { visible: card.weekNumbers; implicitWidth: 22; implicitHeight: 24 }
            Repeater {
                model: 7
                delegate: Label {
                    required property int index
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 24
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: Qt.locale().dayName((card.firstDay + index) % 7, Locale.ShortFormat)
                    objectName: "weekday:" + index
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
            }
            Repeater {
                model: 6 * (card.weekNumbers ? 8 : 7)
                delegate: Item {
                    id: cell
                    required property int index
                    readonly property int column: card.weekNumbers ? index % 8 : index % 7
                    readonly property bool isWeek: card.weekNumbers && column === 0
                    readonly property int dayIndex: card.weekNumbers ? Math.floor(index / 8) * 7 + column - 1 : index
                    readonly property date day: card.days[Math.max(0, dayIndex)]
                    readonly property bool inMonth: day.getMonth() === card.month.getMonth()
                    readonly property bool today: card.sameDay(day, new Date())
                    readonly property bool picked: card.sameDay(day, card.selected)
                    readonly property int count: card.busy[day.getFullYear() + "-" + day.getMonth() + "-" + day.getDate()] || 0
                    objectName: isWeek ? "" : "day:" + day.getFullYear() + "-" + (day.getMonth() + 1) + "-" + day.getDate()
                    // Square 32 px days (docs/design/2026-12 spacing).
                    implicitWidth: isWeek ? 22 : 32
                    implicitHeight: 32
                    Accessible.role: isWeek ? Accessible.RowHeader : Accessible.Cell
                    Accessible.name: isWeek ? qsTr("Week %1").arg(card.isoWeek(card.days[Math.floor(cell.index / 8) * 7]))
                                            : card.dayName(day)
                    Accessible.selected: picked

                    Label {
                        visible: cell.isWeek
                        anchors.centerIn: parent
                        text: cell.isWeek ? card.isoWeek(card.days[Math.floor(cell.index / 8) * 7]) : ""
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(10 * Theme.textScale)
                    }
                    Rectangle {
                        visible: !cell.isWeek
                        anchors.centerIn: parent
                        width: 28
                        height: 28
                        radius: 14
                        color: cell.today ? Theme.colors.accent : dayHover.hovered ? Theme.colors.highlight : "transparent"
                        border.width: cell.picked && dayGrid.activeFocus ? 2 : cell.picked && !cell.today ? 1.5 : 0
                        border.color: cell.picked && dayGrid.activeFocus && cell.today ? Theme.colors.text : Theme.colors.accent
                        Label {
                            anchors.centerIn: parent
                            text: cell.day.getDate()
                            color: cell.today ? Theme.colors.onAccent : cell.inMonth ? Theme.colors.text : Theme.colors.textSecondary
                            opacity: cell.inMonth || cell.today ? 1 : 0.6
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(12 * Theme.textScale)
                            font.weight: cell.today ? Font.DemiBold : Font.Normal
                        }
                        // Events that day.
                        Rectangle {
                            visible: cell.count > 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 2
                            width: 4
                            height: 4
                            radius: 2
                            color: cell.today ? Theme.colors.onAccent : Theme.colors.accent
                        }
                    }
                    HoverHandler { id: dayHover; enabled: !cell.isWeek }
                    TapHandler {
                        enabled: !cell.isWeek
                        onTapped: {
                            card.selected = cell.day
                            if (!cell.inMonth)
                                card.month = new Date(cell.day.getFullYear(), cell.day.getMonth(), 1)
                        }
                    }
                }
            }
        }

        // The day's events.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.colors.surfaceBorder
            visible: card.clock.calendarCount > 0
        }
        Label {
            visible: card.clock.calendarCount > 0
            text: card.selected.toLocaleDateString(Qt.locale(), "dddd d MMMM")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
        Label {
            visible: card.clock.calendarCount > 0 && card.dayEvents.length === 0
            text: card.clock.calendarError || qsTr("No events")
            textFormat: Text.PlainText
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Repeater {
            model: card.dayEvents
            delegate: RowLayout {
                required property var modelData
                objectName: "event:" + modelData.summary
                Layout.maximumWidth: 280
                spacing: 8
                Rectangle { width: 3; Layout.fillHeight: true; radius: 1.5; color: Theme.colors.accent }
                ColumnLayout {
                    spacing: 0
                    Label {
                        Layout.maximumWidth: 260
                        text: modelData.summary || qsTr("(no title)")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(12 * Theme.textScale)
                    }
                    Label {
                        Layout.maximumWidth: 260
                        text: (modelData.allDay ? qsTr("All day")
                                                : Qt.formatTime(modelData.start, card.clock.shortTime) + " – " + Qt.formatTime(modelData.end, card.clock.shortTime))
                              + (modelData.location ? " · " + modelData.location.split("\n")[0] : "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.colors.textSecondary
                        font.family: Theme.fonts.ui
                        font.pixelSize: Math.round(11 * Theme.textScale)
                    }
                }
            }
        }

        // Notifications: the newest three, a click opens the app; all of
        // them, searchable, in the Control Center.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.colors.surfaceBorder
            visible: card.clock.notices
        }
        RowLayout {
            visible: card.clock.notices
            Layout.fillWidth: true
            Layout.topMargin: 8 // 16 under the line, 8 over what follows
            Label {
                Layout.fillWidth: true
                text: qsTr("Notifications")
                color: Theme.colors.text
                font.family: Theme.fonts.ui
                font.pixelSize: Math.round(14 * Theme.textScale)
                font.weight: Font.DemiBold
            }
            PopoverLink {
                objectName: "clearNotices"
                visible: card.latest.length > 0
                text: qsTr("Clear all")
                onClicked: NotificationCenter.clear()
            }
        }
        Label {
            objectName: "noNotices"
            visible: card.clock.notices && card.latest.length === 0
            text: NotificationCenter.access === "allowed" || NotificationCenter.access === "unsupported"
                  ? qsTr("No notifications") : qsTr("Windows' notifications show here once µShellNT may read them (Control Center).")
            Layout.maximumWidth: 280
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Repeater {
            model: card.latest
            delegate: ItemDelegate {
                required property var modelData
                objectName: "notice:" + modelData.id
                Layout.fillWidth: true
                Layout.maximumWidth: 280
                padding: 6
                Accessible.name: [modelData.appName, modelData.title, modelData.body].filter(s => s).join(", ")
                onClicked: {
                    if (NotificationCenter.openApp(modelData.appId || ""))
                        card.close()
                }
                contentItem: RowLayout {
                    spacing: 8
                    Image {
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        source: modelData.iconUrl || ""
                        sourceSize: Qt.size(20, 20)
                        visible: status === Image.Ready
                    }
                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true
                        RowLayout {
                            Label {
                                Layout.fillWidth: true
                                text: modelData.appName || ""
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(12 * Theme.textScale)
                                font.weight: Font.DemiBold
                            }
                            Label {
                                text: modelData.when ? card.when(modelData.when) : ""
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: Math.round(11 * Theme.textScale)
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: [modelData.title, modelData.body].filter(t => !!t).join(" · ")
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            maximumLineCount: 2
                            wrapMode: Text.WordWrap
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: Math.round(11 * Theme.textScale)
                        }
                    }
                }
            }
        }
        PopoverLink {
            objectName: "allNotices"
            visible: card.clock.notices
            text: qsTr("All notifications…")
            onClicked: {
                card.close()
                Shell.openPanel("ushellnt.panel.control")
            }
        }
    } }
}
