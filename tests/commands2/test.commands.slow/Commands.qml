// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick

// tst_palette2's command plugin: "slow ..." answers after 200 ms of busy
// waiting (far over the palette's 50 ms), "fast ..." at once; `calls`
// counts how often the palette asked.
QtObject {
    property string pluginId
    property int calls: 0

    property var commands: []

    function search(query) {
        ++calls
        if (query.startsWith("slow")) {
            const until = Date.now() + 200
            while (Date.now() < until) {}
            return [{ id: "late", title: "Late answer", remember: false, run: () => {} }]
        }
        if (query.startsWith("fast"))
            return [{ id: "quick", title: "Quick answer", remember: false, run: () => {} }]
        return []
    }
}
