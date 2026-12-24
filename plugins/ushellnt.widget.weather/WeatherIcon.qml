// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT.Theme

// A weather symbol, drawn (no font has them everywhere): clear, partly,
// cloudy, fog, drizzle, rain, snow, storm, or "none" (a question mark);
// clear and partly show the moon at night.
Canvas {
    id: icon
    property string kind: "clear"
    property bool day: true
    // In high contrast every part in the text colour: the shapes tell them apart.
    readonly property color cloud: Theme.highContrast ? Theme.colors.text : Theme.darkGround ? "#dde3ea" : "#8b97a5"
    readonly property color rain: Theme.highContrast ? Theme.colors.text : "#3b9ae1"
    readonly property color sun: Theme.highContrast ? Theme.colors.text : "#f5b301"
    readonly property color moonColour: Theme.highContrast ? Theme.colors.text : "#e8d48a"
    readonly property color snow: Theme.highContrast ? Theme.colors.text : Theme.darkGround ? "#ffffff" : "#6aa6d6"

    implicitWidth: 24
    implicitHeight: 24
    onKindChanged: requestPaint()
    onDayChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onCloudChanged: requestPaint()
    onRainChanged: requestPaint()
    onSunChanged: requestPaint()
    onMoonColourChanged: requestPaint()
    onSnowChanged: requestPaint()

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const w = width, h = height, s = Math.min(w, h)
        const sun = (cx, cy, r) => {
            ctx.fillStyle = icon.sun
            ctx.strokeStyle = icon.sun
            ctx.lineWidth = Math.max(1, s * 0.07)
            ctx.lineCap = "round"
            for (let i = 0; i < 8; ++i) {
                const a = i * Math.PI / 4
                ctx.beginPath()
                ctx.moveTo(cx + Math.cos(a) * r * 1.45, cy + Math.sin(a) * r * 1.45)
                ctx.lineTo(cx + Math.cos(a) * r * 1.85, cy + Math.sin(a) * r * 1.85)
                ctx.stroke()
            }
            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, 2 * Math.PI)
            ctx.fill()
        }
        const moon = (cx, cy, r) => {
            ctx.fillStyle = icon.moonColour
            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, 2 * Math.PI)
            ctx.fill()
            ctx.globalCompositeOperation = "destination-out"
            ctx.beginPath()
            ctx.arc(cx + r * 0.55, cy - r * 0.35, r * 0.85, 0, 2 * Math.PI)
            ctx.fill()
            ctx.globalCompositeOperation = "source-over"
        }
        const cloudAt = (cx, cy, k, colour) => {
            ctx.fillStyle = colour
            ctx.beginPath()
            ctx.arc(cx - k * 0.42, cy + k * 0.08, k * 0.32, 0, 2 * Math.PI)
            ctx.arc(cx - k * 0.05, cy - k * 0.12, k * 0.42, 0, 2 * Math.PI)
            ctx.arc(cx + k * 0.4, cy + k * 0.06, k * 0.34, 0, 2 * Math.PI)
            ctx.fill()
            ctx.fillRect(cx - k * 0.42, cy + k * 0.05, k * 0.82, k * 0.35)
        }
        const lines = (colour, count, slant, top, len) => {
            ctx.strokeStyle = colour
            ctx.lineWidth = Math.max(1, s * 0.07)
            ctx.lineCap = "round"
            for (let i = 0; i < count; ++i) {
                const x = w * (0.32 + i * 0.36 / Math.max(1, count - 1))
                ctx.beginPath()
                ctx.moveTo(x, top)
                ctx.lineTo(x - slant, top + len)
                ctx.stroke()
            }
        }
        const sky = icon.day ? sun : moon
        switch (icon.kind) {
        case "clear":
            sky(w / 2, h / 2, s * 0.24)
            break
        case "partly":
            sky(w * 0.62, h * 0.38, s * 0.2)
            cloudAt(w * 0.45, h * 0.6, s * 0.62, icon.cloud)
            break
        case "cloudy":
            cloudAt(w * 0.5, h * 0.52, s * 0.78, icon.cloud)
            break
        case "fog":
            ctx.strokeStyle = icon.cloud
            ctx.lineWidth = Math.max(1, s * 0.08)
            ctx.lineCap = "round"
            for (let i = 0; i < 4; ++i) {
                ctx.beginPath()
                ctx.moveTo(w * (0.15 + (i % 2) * 0.1), h * (0.25 + i * 0.17))
                ctx.lineTo(w * (0.85 - (i % 2) * 0.1), h * (0.25 + i * 0.17))
                ctx.stroke()
            }
            break
        case "drizzle":
        case "rain":
            cloudAt(w * 0.5, h * 0.36, s * 0.68, icon.cloud)
            lines(icon.rain, icon.kind === "rain" ? 3 : 2, s * 0.08, h * 0.68, h * (icon.kind === "rain" ? 0.24 : 0.14))
            break
        case "snow":
            cloudAt(w * 0.5, h * 0.36, s * 0.68, icon.cloud)
            ctx.fillStyle = icon.snow
            for (let i = 0; i < 3; ++i) {
                ctx.beginPath()
                ctx.arc(w * (0.32 + i * 0.18), h * (0.78 + (i % 2) * 0.1), s * 0.06, 0, 2 * Math.PI)
                ctx.fill()
            }
            break
        case "storm":
            cloudAt(w * 0.5, h * 0.34, s * 0.7, icon.cloud)
            ctx.fillStyle = icon.sun
            ctx.beginPath()
            ctx.moveTo(w * 0.55, h * 0.55)
            ctx.lineTo(w * 0.38, h * 0.8)
            ctx.lineTo(w * 0.5, h * 0.8)
            ctx.lineTo(w * 0.42, h * 0.98)
            ctx.lineTo(w * 0.66, h * 0.7)
            ctx.lineTo(w * 0.53, h * 0.7)
            ctx.closePath()
            ctx.fill()
            break
        default:
            ctx.fillStyle = icon.cloud
            ctx.font = Math.round(s * 0.8) + "px sans-serif"
            ctx.textAlign = "center"
            ctx.textBaseline = "middle"
            ctx.fillText("?", w / 2, h / 2)
        }
    }
}
