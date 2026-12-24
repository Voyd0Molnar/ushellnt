// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT.Theme
import "weather.js" as W

// The weather card: now (feels like, wind, humidity), the next hours and
// five days.
Popover {
    id: card
    required property Item weather
    readonly property var f: weather.forecast
    readonly property string unit: weather.imperial ? "°F" : "°C"

    padding: 14

    // The next 8 hours from the hourly forecast, starting at this hour.
    readonly property var hours: {
        if (!f || !f.hourly)
            return []
        const out = []
        const nowText = f.current.time.slice(0, 13) // "2026-12-03T09"
        let start = f.hourly.time.findIndex(t => t.slice(0, 13) >= nowText)
        if (start < 0)
            start = 0
        for (let i = start; i < Math.min(start + 8, f.hourly.time.length); ++i)
            out.push({ time: f.hourly.time[i].slice(11, 16), temp: Math.round(f.hourly.temperature_2m[i]),
                       code: f.hourly.weather_code[i], day: f.hourly.is_day ? f.hourly.is_day[i] === 1 : true })
        return out
    }

    content: Component { ColumnLayout {
        spacing: 10

        Label {
            text: card.weather.place ? card.weather.place.name : qsTr("Weather")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }
        Label {
            visible: !card.f
            Layout.preferredWidth: 260
            wrapMode: Text.Wrap
            text: card.weather.tip
            textFormat: Text.PlainText
            color: Theme.colors.text
            font.family: Theme.fonts.ui
        }

        RowLayout {
            visible: card.f !== null
            spacing: 12
            WeatherIcon {
                Layout.preferredWidth: 52
                Layout.preferredHeight: 52
                kind: card.weather.kind
                day: card.weather.day
            }
            ColumnLayout {
                spacing: 0
                Label {
                    objectName: "cardTemperature"
                    text: card.f ? Math.round(card.f.current.temperature_2m) + card.unit : ""
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(28 * Theme.textScale)
                    font.weight: Font.DemiBold
                }
                Label {
                    objectName: "cardDescription"
                    text: card.f ? W.describe(card.f.current.weather_code) : ""
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(13 * Theme.textScale)
                }
            }
        }
        Label {
            visible: card.f !== null
            text: card.f ? qsTr("Feels like %1 · wind %2 · humidity %3%")
                               .arg(Math.round(card.f.current.apparent_temperature) + "°")
                               .arg(Math.round(card.f.current.wind_speed_10m) + (card.weather.imperial ? " mph" : " km/h"))
                               .arg(Math.round(card.f.current.relative_humidity_2m)) : ""
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(12 * Theme.textScale)
        }

        // The next hours.
        Row {
            visible: card.hours.length > 0
            spacing: 6
            Repeater {
                model: card.hours
                delegate: Column {
                    required property var modelData
                    spacing: 2
                    width: 34
                    Label { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.time; color: Theme.colors.textSecondary; font.pixelSize: Math.round(10 * Theme.textScale); font.family: Theme.fonts.ui }
                    WeatherIcon { anchors.horizontalCenter: parent.horizontalCenter; width: 20; height: 20; kind: W.kind(modelData.code); day: modelData.day }
                    Label { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.temp + "°"; color: Theme.colors.text; font.pixelSize: Math.round(12 * Theme.textScale); font.family: Theme.fonts.ui }
                }
            }
        }

        // Five days.
        Repeater {
            model: card.f && card.f.daily ? card.f.daily.time.length : 0
            delegate: RowLayout {
                required property int index
                objectName: "day:" + index
                spacing: 8
                Label {
                    Layout.preferredWidth: 70
                    text: index === 0 ? qsTr("Today") : new Date(card.f.daily.time[index] + "T12:00:00").toLocaleDateString(Qt.locale(), "ddd d")
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                WeatherIcon { Layout.preferredWidth: 20; Layout.preferredHeight: 20; kind: W.kind(card.f.daily.weather_code[index]) }
                Label {
                    Layout.preferredWidth: 80
                    text: Math.round(card.f.daily.temperature_2m_min[index]) + "° – " + Math.round(card.f.daily.temperature_2m_max[index]) + "°"
                    color: Theme.colors.text
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(12 * Theme.textScale)
                }
                Label {
                    readonly property var p: card.f.daily.precipitation_probability_max ? card.f.daily.precipitation_probability_max[index] : null
                    visible: p !== null && p !== undefined && p > 0
                    text: p + "%"
                    color: Theme.highContrast ? Theme.colors.text : "#3b9ae1"
                    font.family: Theme.fonts.ui
                    font.pixelSize: Math.round(11 * Theme.textScale)
                }
            }
        }

        Label {
            visible: card.weather.stale
            text: qsTr("Not updated since %1").arg(Qt.formatTime(card.weather.updated, "hh:mm"))
            color: Theme.colors.error
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(11 * Theme.textScale)
        }
        Label {
            text: qsTr("Weather data by Open-Meteo.com")
            color: Theme.colors.textSecondary
            font.family: Theme.fonts.ui
            font.pixelSize: Math.round(10 * Theme.textScale)
        }
    } }
}
