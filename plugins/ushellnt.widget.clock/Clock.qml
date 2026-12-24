// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme
import "ical.js" as ICal
import "calendars.js" as Calendars

// Time and date; a click opens the calendar card. Settings: format
// (system, 24h, 12h), showSeconds, timeZone (an IANA id, a Windows name or
// "UTC+05:30": the clock shows that place's time and its city instead of
// the date - a second clock for another city; the calendar card stays
// local), otherZones (more places for the tooltip, one per line, "Name=zone"
// or just the zone), weekStart, showWeekNumbers, and "calendars": iCalendar
// (.ics) addresses, one per line - Google's, Outlook's or iCloud's
// "secret address" - read every 30 minutes (the hosts are in the
// manifest; the net gate keeps it to them), once for the clocks on all
// screens (calendars.js). On a slim bar
// (`compact`, the menu bar) both on one line: "Thu 3 Dec  7:43".
// Under the pointer: the whole date and the week, the other places' time,
// and a mode that ends by itself, with its end. Right click: Windows'
// date and time settings, copy the date or the time (not in kiosk mode).
Item {
    id: clock

    property var settings: ({})
    property bool vertical: false
    property date now: new Date()
    property bool compact: false

    // Events from the calendars (parsed VEVENTs of all of them).
    property var events: []
    property string calendarError: ""
    readonly property var calendarUrls: String(settings.calendars || "").split(/[\s,]+/).filter(u => u.length > 0)
        .map(u => u.replace(/^webcal:/i, "https:"))
    readonly property int calendarCount: calendarUrls.length
    readonly property string shortTime: settings.format === "12h" ? "h:mm AP" : settings.format === "24h" ? "HH:mm"
                                        : Qt.locale().timeFormat(Locale.ShortFormat).replace(/\s*t+$/, "")

    // Read through Calendars, shared by the clocks on every screen: one
    // read feeds them all. `force` reads again even if another clock just did.
    // A calendar's text -> events, its TZIDs read through the shell's time
    // zone database (ical.js has none of its own).
    function readCalendar(text) {
        return ICal.parse(text, (tzid, wall) => Shell.zoneOffset(tzid, wall))
    }
    function loadCalendars(force) {
        Calendars.load(calendarUrls, () => new XMLHttpRequest(), clock.readCalendar, (list, failed) => {
            clock.events = list
            clock.calendarError = failed > 0 ? qsTr("%n calendar(s) could not be read", "", failed) : ""
        }, force === true)
    }
    onCalendarUrlsChanged: Qt.callLater(loadCalendars)
    // Game mode (Shell.quiet): no calendar download meanwhile; one when it ends.
    property bool missedCalendars: false
    // Every half hour, every hour on battery (docs/power.md).
    Timer {
        objectName: "calendarRefresh"
        interval: (Shell.powerSaving ? 60 : 30) * 60 * 1000; running: clock.calendarCount > 0; repeat: true
        onTriggered: Shell.quiet ? clock.missedCalendars = true : clock.loadCalendars()
    }
    Connections {
        target: Shell
        function onModeChanged() {
            if (!Shell.quiet && clock.missedCalendars) {
                clock.missedCalendars = false
                clock.loadCalendars()
            }
        }
    }

    TapHandler { onTapped: card.opened ? card.close() : card.openNear(clock) }
    // Enter or Space with the keyboard on its tile (WidgetSlot): the same as
    // a click, with the keyboard in the calendar and back on the tile after.
    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(clock, tile || true) }
    // Shift+F10 or the menu key on its tile: the menu at the clock, not at
    // the pointer; closed, the keyboard is on the tile again.
    function keyboardMenu(tile) {
        if (Shell.kiosk)
            return
        const menu = menuComponent.createObject(clock)
        const back = tile || null
        if (back)
            menu.closed.connect(() => { if (back.visible) back.forceActiveFocus(Qt.PopupFocusReason) })
        // Away from the bar, flush with the clock: below or beside it when
        // that fits on its monitor, else above or before it. Qt flips a menu
        // that does not fit around the point it was given, which leaves it
        // over the clock (VM run 18, Qt 6.8: keyboardIntoThePopover).
        const off = clock.menuOffset(menu.implicitWidth, menu.implicitHeight)
        menu.popup(clock, off.x, off.y)
        // Its size is only sure once it is open and laid out (VM run 23: 80
        // px measured, 120 open, and the menu over the clock): placed again
        // whenever its size changes while open. Made for this opening and
        // destroyed after it: the connections go with it.
        const again = () => {
            if (!menu || !menu.visible)
                return
            const at = clock.menuOffset(menu.width, menu.height)
            if (menu.x !== at.x)
                menu.x = at.x
            if (menu.y !== at.y)
                menu.y = at.y
        }
        menu.widthChanged.connect(again)
        menu.heightChanged.connect(again)
        again()
        Qt.callLater(again)
    }
    // Where a menu of w x h goes beside the clock (see keyboardMenu).
    function menuOffset(w, h) {
        const near = Qt.point(clock.vertical ? clock.width : 0, clock.vertical ? 0 : clock.height)
        const at = clock.mapToGlobal(0, 0)
        const area = Theme.screenArea(Qt.point(at.x + clock.width / 2, at.y + clock.height / 2))
        if (!area || area.width <= 0 || area.height <= 0 || w <= 0 || h <= 0)
            return near
        if (clock.vertical)
            return at.x + clock.width + w <= area.x + area.width + 0.5 ? near : Qt.point(-w, 0)
        return at.y + clock.height + h <= area.y + area.height + 0.5 ? near : Qt.point(0, -h)
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen
        enabled: !Shell.kiosk
        onTapped: menuComponent.createObject(clock).popup()
    }
    HoverHandler { id: hover }
    // Another place's time (Shell.timeZone, read each tick: daylight saving
    // moves the offset). A Date whose local fields show that place's time.
    readonly property var zone: String(settings.timeZone || "").trim() !== ""
                                ? Shell.timeZone(String(settings.timeZone).trim(), now) : null
    readonly property bool zoned: zone !== null && zone.valid === true
    function shifted(date, z) {
        if (!z || !z.valid)
            return date
        return new Date(date.getTime() + (z.offset + date.getTimezoneOffset() * 60) * 1000)
    }
    readonly property date shown: zoned ? shifted(now, zone) : now
    // otherZones: [{ name, zone }] from "Name=zone" or "zone" lines.
    readonly property var otherZones: String(settings.otherZones || "").split(/\r?\n/)
        .map(l => l.trim()).filter(l => l.length > 0)
        .map(l => { const eq = l.indexOf("="); return eq > 0 ? { name: l.slice(0, eq).trim(), zone: l.slice(eq + 1).trim() }
                                                             : { name: "", zone: l } })
    // "Tokyo  21:43 (+8 h)", against this computer's time; "tomorrow" or
    // "yesterday" when the day is not the same.
    function zoneLine(entry) {
        const z = Shell.timeZone(entry.zone, clock.now)
        if (!z.valid)
            return qsTr("%1: unknown time zone").arg(entry.zone)
        const there = shifted(clock.now, z)
        const diff = z.offset + clock.now.getTimezoneOffset() * 60 // seconds ahead of here
        const sign = diff < 0 ? "−" : "+"
        const h = Math.floor(Math.abs(diff) / 3600)
        const m = Math.round((Math.abs(diff) % 3600) / 60)
        const offset = sign + h + (m > 0 ? ":" + String(m).padStart(2, "0") : "") + " h"
        const day = there.getDate() !== clock.now.getDate()
                    ? " " + (there > clock.now ? qsTr("tomorrow") : qsTr("yesterday")) : ""
        return (entry.name || z.city) + "  " + Qt.formatTime(there, clock.shortTime) + " (" + offset + ")" + day
    }
    readonly property var modeNames: ({ cinema: qsTr("Cinema"), game: qsTr("Game"),
                                        presentation: qsTr("Presentation"), dnd: qsTr("Do not disturb") })
    readonly property string modeLine: Shell.mode !== "" && Shell.modeUntil && !isNaN(Shell.modeUntil.getTime())
        ? qsTr("%1 until %2").arg(modeNames[Shell.mode] || Shell.mode)
              .arg(Qt.formatTime(Shell.modeUntil, clock.shortTime)
                   + (Shell.modeUntil.getDate() !== clock.now.getDate() ? " " + qsTr("tomorrow") : ""))
        : ""
    readonly property string fullDate: clock.shown.toLocaleDateString(Qt.locale(), Locale.LongFormat)
    readonly property string tip: [fullDate + (zoned ? "  (" + zone.city + ")" : ""),
                                   qsTr("Week %1").arg(card.isoWeek(clock.shown))]
        .concat(otherZones.map(e => zoneLine(e)))
        .concat(modeLine !== "" ? [modeLine] : [])
        .join("\n")
    BarTip {
        objectName: "clockTip"
        visible: hover.hovered && !card.opened && !clock.menuUp
        text: clock.tip
    }
    // For "Copy": a TextEdit holds the text the clipboard gets.
    TextEdit { id: clip; visible: false }
    function copy(text) {
        clip.text = text
        clip.selectAll()
        clip.copy()
    }
    // Adds what every widget's menu ends with (settings, edit, remove) to a
    // menu; the bar's slot fills it in.
    property var addBarEntries: null
    // Its menu is open: the tip goes, both stand in the same place.
    property bool menuUp: false
    Component {
        id: menuComponent
        Menu {
            id: clockMenu
            popupType: Popup.Window
            onAboutToShow: clock.menuUp = true
            onAboutToHide: clock.menuUp = false
            onClosed: destroy(1000)
            Component.onCompleted: if (clock.addBarEntries) clock.addBarEntries(clockMenu)
            MenuItem {
                objectName: "dateTimeSettings"
                readonly property bool shown: Qt.platform.os === "windows"
                visible: shown
                height: shown ? implicitHeight : 0 // not `visible`: false while the menu is closed
                text: qsTr("Adjust date and time…")
                onTriggered: Shell.openSystemSettings("dateandtime")
            }
            MenuItem {
                objectName: "copyDate"
                text: qsTr("Copy the date")
                onTriggered: clock.copy(clock.fullDate)
            }
            MenuItem {
                objectName: "copyTime"
                text: qsTr("Copy the time")
                onTriggered: clock.copy(Qt.formatTime(clock.zoned ? clock.shifted(new Date(), clock.zone) : new Date(),
                                                      clock.timeFormat))
            }
        }
    }
    CalendarCard {
        id: card
        objectName: "calendarCard"
        clock: clock
    }

    readonly property string timeFormat: {
        const seconds = settings.showSeconds === true
        switch (settings.format) {
        case "24h": return seconds ? "HH:mm:ss" : "HH:mm"
        case "12h": return seconds ? "h:mm:ss AP" : "h:mm AP"
        default: return Qt.locale().timeFormat(seconds ? Locale.LongFormat : Locale.ShortFormat)
                        .replace(/\s*t+$/, "") // drop the time zone name
        }
    }

    // Notifications under the clock (the accepted design, 2026-12-19): a
    // badge with how many came since they were last looked at, and the
    // newest in the calendar card. Not on a clock of another time zone.
    readonly property bool notices: settings.showNotifications !== false && !zoned && !Shell.kiosk
    readonly property int unseenCount: notices ? NotificationCenter.unseen : 0

    implicitWidth: (compact ? date.implicitWidth + time.implicitWidth + 8 : Math.max(time.implicitWidth, dateBelow.implicitWidth)) + 8
                   + (badge.visible ? badge.width + 4 : 0)
    implicitHeight: compact ? Math.max(time.implicitHeight, date.implicitHeight) : time.implicitHeight + dateBelow.implicitHeight

    Rectangle {
        id: badge
        objectName: "noticesBadge"
        visible: clock.unseenCount > 0
        anchors.verticalCenter: parent.verticalCenter
        anchors.right: parent.right
        anchors.rightMargin: 2
        height: Math.round(14 * Theme.barTextScale)
        width: Math.max(height, count.implicitWidth + 8)
        radius: height / 2
        color: Theme.colors.text
        Text {
            id: count
            anchors.centerIn: parent
            text: clock.unseenCount > 9 ? "9+" : String(clock.unseenCount)
            color: Theme.colors.background
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(9.5 * Theme.barTextScale)
            font.weight: Font.Bold
        }
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("%n new notification(s)", "", clock.unseenCount)
    }
    Grid {
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: badge.visible ? -(badge.width + 4) / 2 : 0
        // One line on a slim bar: date first, as in a menu bar.
        flow: Grid.LeftToRight
        columns: clock.compact ? 2 : 1
        columnSpacing: 8
        horizontalItemAlignment: Grid.AlignHCenter
        verticalItemAlignment: Grid.AlignVCenter
        layoutDirection: Qt.LeftToRight
        Text {
            id: date
            visible: clock.compact
            text: clock.zoned ? clock.zone.city : clock.shown.toLocaleDateString(Qt.locale(), "ddd d MMM")
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(13 * Theme.barTextScale)
        }
        Text {
            id: time
            objectName: "time"
            text: Qt.formatTime(clock.shown, clock.timeFormat)
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((clock.compact ? 13 : 15) * Theme.barTextScale)
            font.weight: Font.DemiBold
        }
        Text {
            id: dateBelow
            visible: !clock.compact
            text: clock.zoned ? clock.zone.city
                              : clock.shown.toLocaleDateString(Qt.locale(), clock.vertical ? "d.MM" : "ddd d MMM")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.barTextScale)
        }
    }

    // Wake up on the next second or minute, not more often; not at all
    // while nobody sees the bars (Shell.unseen), the time read again when
    // they are seen (docs/power.md).
    Timer {
        id: tick
        objectName: "clockTick"
        running: !Shell.unseen
        onRunningChanged: if (running) clock.now = new Date()
        repeat: false
        interval: {
            const n = clock.now
            return clock.settings.showSeconds ? 1000 - n.getMilliseconds()
                                              : 60000 - n.getSeconds() * 1000 - n.getMilliseconds()
        }
        onTriggered: { clock.now = new Date(); restart() }
    }

    // Back from sleep, unlocked, the clock set: a timer that slept shows the
    // old minute until it fires, so read the time now and the calendars if
    // their half hour went by meanwhile (Calendars keeps the last read).
    Connections {
        target: Shell
        function onWoke() {
            clock.now = new Date()
            tick.restart()
            if (clock.calendarCount > 0)
                clock.loadCalendars()
        }
    }
}
