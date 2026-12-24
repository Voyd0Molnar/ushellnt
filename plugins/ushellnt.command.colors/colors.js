// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A colour in one notation, offered in the others. Plain functions of their
// arguments (no Qt), so tst_command_colors runs them in a bare QJSEngine.
//
//   #rgb  #rrggbb  rgb(r, g, b)  rgb(r g b)  hsl(h, s%, l%)  hsl(h s% l%)
//
// The "#" is required: without it "add" or "facade" would be colours. No
// alpha and no names; anything else is refused rather than guessed at.
.pragma library

var HEX = /^#([0-9a-f]{3}|[0-9a-f]{6})$/
// Commas all the way or spaces all the way, never a mix.
var RGB_COMMAS = /^rgb\s*\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})\s*\)$/
var RGB_SPACES = /^rgb\s*\(\s*(\d{1,3})\s+(\d{1,3})\s+(\d{1,3})\s*\)$/
var HSL_COMMAS = /^hsl\s*\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*%\s*,\s*(\d{1,3})\s*%\s*\)$/
var HSL_SPACES = /^hsl\s*\(\s*(\d{1,3})\s+(\d{1,3})\s*%\s+(\d{1,3})\s*%\s*\)$/

function clean(query) {
    return String(query === undefined || query === null ? "" : query).trim().toLowerCase()
}

function fromHsl(h, s, l) {
    function channel(n) {
        const k = (n + h / 30) % 12
        const a = s * Math.min(l, 1 - l)
        return Math.round(255 * (l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1))))
    }
    return { ok: true, r: channel(0), g: channel(8), b: channel(4) }
}

function parse(query) {
    const text = clean(query)
    let m = HEX.exec(text)
    if (m) {
        let d = m[1]
        if (d.length === 3)
            d = d[0] + d[0] + d[1] + d[1] + d[2] + d[2]
        return { ok: true, r: parseInt(d.slice(0, 2), 16), g: parseInt(d.slice(2, 4), 16),
                 b: parseInt(d.slice(4, 6), 16) }
    }
    m = RGB_COMMAS.exec(text) || RGB_SPACES.exec(text)
    if (m) {
        const r = Number(m[1]), g = Number(m[2]), b = Number(m[3])
        return r > 255 || g > 255 || b > 255 ? { ok: false } : { ok: true, r: r, g: g, b: b }
    }
    m = HSL_COMMAS.exec(text) || HSL_SPACES.exec(text)
    if (m) {
        const h = Number(m[1]), s = Number(m[2]), l = Number(m[3])
        return h > 360 || s > 100 || l > 100 ? { ok: false } : fromHsl(h, s / 100, l / 100)
    }
    return { ok: false }
}

function hexOf(n) {
    return (n < 16 ? "0" : "") + n.toString(16)
}

function hslText(color) {
    const r = color.r / 255, g = color.g / 255, b = color.b / 255
    const max = Math.max(r, g, b), min = Math.min(r, g, b)
    const d = max - min
    const l = (max + min) / 2
    let h = 0, s = 0
    if (d > 0) {
        s = d / (1 - Math.abs(max + min - 1))
        if (max === r)
            h = (g - b) / d + 6
        else if (max === g)
            h = (b - r) / d + 2
        else
            h = (r - g) / d + 4
    }
    return "hsl(" + Math.round(h * 60) % 360 + ", " + Math.round(s * 100) + "%, " + Math.round(l * 100) + "%)"
}

function formats(color) {
    return [
        { id: "hex", text: "#" + hexOf(color.r) + hexOf(color.g) + hexOf(color.b) },
        { id: "rgb", text: "rgb(" + color.r + ", " + color.g + ", " + color.b + ")" },
        { id: "hsl", text: hslText(color) }
    ]
}

// What the palette shows: every notation but the one typed. A short "#rgb"
// is not the full hex, so that one is offered too.
function offers(query) {
    const color = parse(query)
    if (!color.ok)
        return []
    const text = clean(query)
    let typed = text.slice(0, 3)
    if (text[0] === "#")
        typed = text.length === 7 ? "hex" : ""
    return formats(color).filter(f => f.id !== typed)
}
