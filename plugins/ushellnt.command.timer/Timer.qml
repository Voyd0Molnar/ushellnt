// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "timer.js" as Timing

// A command plugin (kind "command"): a timer - "10 min tea", Enter starts
// it. It runs in the shell as a job that starts nothing (docs/plugin-api.md,
// `job: { timer }`): the palette shows it as "Stop: ..." while it runs, and
// a notification says when the time is up. timer.js reads what is typed.
QtObject {
    property string pluginId // set by the palette

    property var commands: []

    function search(query) {
        const t = Timing.read(query)
        if (!t.ok)
            return []
        const time = spoken(t.seconds)
        const end = new Date(Date.now() + t.seconds * 1000)
        return [{
            id: "start",
            title: t.label !== "" ? t.label + " · " + time : qsTr("Timer") + " · " + time,
            subtitle: qsTr("Enter starts it, it ends at %1").arg(end.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)),
            remember: false,
            job: { timer: t.seconds }
        }]
    }

    function spoken(seconds) {
        const p = Timing.parts(seconds)
        const out = []
        if (p.h > 0)
            out.push(qsTr("%1 h", "hours").arg(p.h))
        if (p.min > 0)
            out.push(qsTr("%1 min", "minutes").arg(p.min))
        if (p.s > 0)
            out.push(qsTr("%1 s", "seconds").arg(p.s))
        return out.join(" ")
    }
}
