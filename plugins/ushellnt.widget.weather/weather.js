// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// WMO weather codes (Open-Meteo's weather_code) to a symbol and words.
.pragma library

function kind(code) {
    if (code === 0 || code === 1) return "clear"
    if (code === 2) return "partly"
    if (code === 3) return "cloudy"
    if (code === 45 || code === 48) return "fog"
    if (code >= 51 && code <= 57) return "drizzle"
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "rain"
    if ((code >= 71 && code <= 77) || code === 85 || code === 86) return "snow"
    if (code >= 95) return "storm"
    return "none"
}

function describe(code) {
    const words = {
        0: qsTr("Clear"), 1: qsTr("Mainly clear"), 2: qsTr("Partly cloudy"), 3: qsTr("Overcast"),
        45: qsTr("Fog"), 48: qsTr("Icy fog"),
        51: qsTr("Light drizzle"), 53: qsTr("Drizzle"), 55: qsTr("Heavy drizzle"), 56: qsTr("Freezing drizzle"), 57: qsTr("Freezing drizzle"),
        61: qsTr("Light rain"), 63: qsTr("Rain"), 65: qsTr("Heavy rain"), 66: qsTr("Freezing rain"), 67: qsTr("Freezing rain"),
        71: qsTr("Light snow"), 73: qsTr("Snow"), 75: qsTr("Heavy snow"), 77: qsTr("Snow grains"),
        80: qsTr("Showers"), 81: qsTr("Showers"), 82: qsTr("Heavy showers"), 85: qsTr("Snow showers"), 86: qsTr("Snow showers"),
        95: qsTr("Thunderstorm"), 96: qsTr("Thunderstorm with hail"), 99: qsTr("Thunderstorm with hail")
    }
    return words[code] || qsTr("Unknown")
}
