// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "dates.js" as Dates

// A command plugin (kind "command"): sums with dates in the palette -
// "today + 6 weeks", "2027-03-01 - today", "2027-03-01" - and Enter copies
// the answer. dates.js does the work; nothing here goes online, runs a
// program or keeps what is typed.
QtObject {
    id: dates

    property string pluginId // set by the palette

    property var commands: []

    function search(query) {
        const now = new Date()
        const r = Dates.answer(query, { y: now.getFullYear(), m: now.getMonth() + 1, d: now.getDate() })
        if (!r.ok)
            return []
        const iso = r.y + "-" + pad(r.m) + "-" + pad(r.d)
        const hint = qsTr("Enter copies the answer")
        const isDate = r.kind === "date"
        const value = isDate ? iso : String(r.days)
        return [{
            id: "result",
            // Noon: no time zone rule can move it to another day.
            title: isDate ? new Date(r.y, r.m - 1, r.d, 12).toLocaleDateString(Qt.locale(), Locale.LongFormat)
                          : count(r.days),
            subtitle: isDate ? [iso, qsTr("week %1").arg(r.week), count(r.days), hint].join(" · ") : hint,
            remember: false,
            run: () => dates.copy(value)
        }]
    }

    function pad(n) {
        return n < 10 ? "0" + n : String(n)
    }

    // Qt fills %n only for counts from 0 up, so the sign goes in front.
    function count(n) {
        return (n < 0 ? "-" : "") + qsTr("%n day(s)", "", Math.abs(n))
    }

    // For copying: a TextEdit holds the text the clipboard gets.
    property TextEdit clip: TextEdit {
        visible: false
    }
    function copy(text) {
        clip.text = text
        clip.selectAll()
        clip.copy()
        Shell.notify(qsTr("Copied"), text, "done")
    }
}
