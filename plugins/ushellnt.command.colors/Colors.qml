// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "colors.js" as Colors

// A command plugin (kind "command"): type or paste a colour - "#0a84ff",
// "rgb(10, 132, 255)", "hsl(210, 100%, 52%)" - and the other notations are
// entries; Enter copies one. Nothing here goes online, runs a program or
// keeps what is typed.
QtObject {
    id: colors

    property string pluginId // set by the palette

    property var commands: []

    function search(query) {
        return Colors.offers(query).map(f => ({
            id: "color:" + f.id,
            title: f.text,
            subtitle: qsTr("Enter copies it"),
            remember: false,
            run: () => colors.copy(f.text)
        }))
    }

    // For copying: a TextEdit holds the text the clipboard gets (as the
    // calculator does).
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
