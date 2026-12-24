// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import UShellNT
import UShellNT.Theme
import "weather.js" as W

// The weather from Open-Meteo (no account, no key): the symbol and the
// temperature on the bar, a card with the details, the next hours and five
// days. Settings: city (looked up once with Open-Meteo's geocoding; or
// "latitude" and "longitude"), units. Every 15 minutes; when the network
// fails, the last forecast stays, marked as old. The only hosts it reaches
// are the two in its manifest - the core's net gate holds it to them.
Item {
    id: root

    property var settings: ({})
    property bool vertical: false
    property bool compact: false

    readonly property string apiBase: settings.apiBase || "https://api.open-meteo.com"
    readonly property string geoBase: settings.geoBase || "https://geocoding-api.open-meteo.com"
    readonly property bool imperial: settings.units === "imperial"
    readonly property string city: (settings.city || "").trim()

    property var place: null       // { name, latitude, longitude }
    property var forecast: null    // Open-Meteo's answer
    property string error: ""      // why there is nothing (new)
    property bool stale: false     // showing an old forecast
    property date updated

    readonly property var now: forecast ? forecast.current : null
    readonly property string temperature: now ? Math.round(now.temperature_2m) + "°" : "–"
    readonly property string kind: now ? W.kind(now.weather_code) : "none"
    readonly property bool day: now ? now.is_day === 1 : true
    readonly property string tip: {
        if (!place && !error)
            return city ? qsTr("Looking up %1…").arg(city) : qsTr("Set a city in the widget's settings")
        if (!now)
            return error || qsTr("Loading the weather…")
        return place.name + ": " + W.describe(now.weather_code) + ", " + Math.round(now.temperature_2m)
               + (imperial ? "°F" : "°C") + (stale ? " (" + qsTr("not updated since %1").arg(Qt.formatTime(updated, "hh:mm")) + ")" : "")
    }

    function get(url, done) {
        const xhr = new XMLHttpRequest()
        xhr.onreadystatechange = () => {
            if (xhr.readyState !== XMLHttpRequest.DONE)
                return
            if (xhr.status !== 200) {
                done(null, xhr.status ? "HTTP " + xhr.status : qsTr("No connection"))
                return
            }
            try {
                done(JSON.parse(xhr.responseText), "")
            } catch (e) {
                done(null, qsTr("Unreadable answer"))
            }
        }
        xhr.open("GET", url)
        xhr.send()
    }

    // Where: the coordinates given, else the city looked up (and kept).
    function locate() {
        if (settings.latitude !== undefined && settings.longitude !== undefined) {
            place = { name: settings.city || "", latitude: Number(settings.latitude), longitude: Number(settings.longitude) }
            refresh()
            return
        }
        if (!city) {
            place = null
            return
        }
        const kept = String(Shell.state("weather", "place:" + city.toLowerCase(), ""))
        if (kept) {
            try {
                place = JSON.parse(kept)
                refresh()
                return
            } catch (e) {}
        }
        get(geoBase + "/v1/search?count=1&format=json&name=" + encodeURIComponent(city), (answer, why) => {
            const hit = answer && answer.results && answer.results[0]
            if (!hit) {
                error = why || qsTr("No place called %1").arg(city)
                retry.start()
                return
            }
            place = { name: hit.name, latitude: hit.latitude, longitude: hit.longitude }
            Shell.setState("weather", "place:" + city.toLowerCase(), JSON.stringify(place))
            refresh()
        })
    }

    function refresh() {
        if (!place)
            return
        const url = apiBase + "/v1/forecast?latitude=" + place.latitude + "&longitude=" + place.longitude
            + "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day,wind_speed_10m"
            + "&hourly=temperature_2m,weather_code,is_day"
            + "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
            + "&forecast_days=5&timezone=auto"
            + (imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph" : "")
        get(url, (answer, why) => {
            if (answer && answer.current) {
                forecast = answer
                error = ""
                stale = false
                updated = new Date()
                Shell.setState("weather", "last:" + place.latitude + "," + place.longitude + (imperial ? "f" : "c"),
                               JSON.stringify({ at: updated.getTime(), forecast: answer }))
                return
            }
            error = why
            // The last one we had, marked old.
            const kept = String(Shell.state("weather", "last:" + place.latitude + "," + place.longitude + (imperial ? "f" : "c"), ""))
            if (!forecast && kept) {
                try {
                    const k = JSON.parse(kept)
                    forecast = k.forecast
                    updated = new Date(k.at)
                } catch (e) {}
            }
            stale = forecast !== null
            retry.start()
        })
    }

    // Game mode (Shell.quiet): no download meanwhile; one when it ends.
    property bool missed: false
    // Every 15 min, every 30 on battery (docs/power.md).
    Timer {
        objectName: "weatherRefresh"
        interval: (Shell.powerSaving ? 30 : 15) * 60 * 1000; running: root.place !== null; repeat: true
        onTriggered: Shell.quiet ? root.missed = true : root.refresh()
    }
    // Back from sleep: the forecast may be hours old.
    Connections {
        target: Shell
        function onWoke(reason) { if (reason === "resumed" && root.place) root.refresh() }
        function onModeChanged() {
            if (!Shell.quiet && root.missed) {
                root.missed = false
                root.place ? root.refresh() : root.locate()
            }
        }
    }
    Timer {
        id: retry; interval: 60 * 1000
        onTriggered: Shell.quiet ? root.missed = true : (root.place ? root.refresh() : root.locate())
    }
    onSettingsChanged: Qt.callLater(locate)

    implicitWidth: row.implicitWidth + 8
    implicitHeight: Math.max(row.implicitHeight, compact ? 18 : 24)

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        WeatherIcon {
            anchors.verticalCenter: parent.verticalCenter
            width: root.compact ? 18 : 26
            height: width
            kind: root.kind
            day: root.day
            opacity: root.stale ? 0.6 : 1
        }
        Text {
            objectName: "temperature"
            visible: !root.vertical || root.now !== null
            anchors.verticalCenter: parent.verticalCenter
            text: root.temperature
            color: root.stale ? Theme.colors.textSecondary : Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round((root.compact ? 13 : 15) * Theme.barTextScale)
            font.weight: Font.DemiBold
        }
    }

    function keyboardActivate(tile) { card.opened ? card.close() : card.openNear(root, tile || true) }
    TapHandler { onTapped: card.opened ? card.close() : card.openNear(root) }
    // Its own entries in the right-click menu (WidgetSlot).
    function menuActions(p) {
        return [{ text: qsTr("Refresh"), enabled: place !== null, run: () => root.refresh() }]
    }
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    BarTip {
        visible: hover.hovered && !card.opened
        text: root.tip
    }

    WeatherCard {
        id: card
        objectName: "weatherCard"
        weather: root
    }
}
