// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// The wave a dock's icons make under the pointer: the nearest grows most,
// its neighbours less, and all of them move aside, so none covers another
// (docs/design/2026-12/8-dock-hover.svg). Only what is drawn moves - every
// icon keeps its place and size in the bar's layout.
//
// The point under the pointer never moves: what is before it goes one way,
// what is after it the other. So the icon pointed at stays pointed at, and
// the wave can be worked out from the layout alone, without asking where
// anything is drawn.
//
// A widget gives lay() its icons' places and draws what comes back; the
// slot moves the widgets beside it by `before` and `after` (WidgetSlot).
QtObject {
    property real point: 0   // the pointer along the bar, in the coordinates of the places
    property real amount: 0  // 0: at rest .. 1: the whole wave (animated as it comes and goes)
    property real magnify: 1 // how much the icon under the pointer grows
    property real iconSize: 44
    property real pitch: 58  // from one icon to the next
    property real strength: 1 // of the growth; less for what is not an app
    readonly property bool still: amount <= 0 || magnify <= 1
    readonly property var none: ({ grown: [], extra: [], shift: [], before: 0, after: 0 })

    // places: [start, length] of each icon along the bar, in order. Back:
    // `grown` (its scale), `extra` (the room it takes more) and `shift` (how
    // far it moves) of each, and how far the wave pushes what is before and
    // after these icons.
    function lay(places) {
        const out = { grown: [], extra: [], shift: [], before: 0, after: 0 }
        const reach = pitch * 2.5
        let total = 0
        for (const [start, length] of places) {
            const d = Math.abs(start + length / 2 - point)
            const near = still || length <= 0 || d >= reach ? 0 : Math.pow(Math.cos(d / reach * Math.PI / 2), 2)
            const g = 1 + (magnify - 1) * strength * amount * near
            const e = iconSize * (g - 1)
            out.grown.push(g)
            out.extra.push(e)
            out.shift.push(total + e / 2)
            out.before += length > 0 ? e * Math.max(0, Math.min(1, (point - start) / length)) : 0
            total += e
        }
        out.shift = out.shift.map(s => s - out.before)
        out.after = total - out.before
        return out
    }
}
