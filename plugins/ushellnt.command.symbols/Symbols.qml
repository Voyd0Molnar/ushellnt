// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "symbols.js" as Symbols

// A command plugin (kind "command"): type the name of a character that the
// keyboard lacks - "em dash", "degree", "not equal" - and Enter copies it.
// The table is in symbols.js; nothing here goes online or keeps what is
// typed.
QtObject {
    id: symbols

    property string pluginId // set by the palette

    property var commands: []

    function search(query) {
        return Symbols.find(query, Qt.locale().name.slice(0, 2)).map(s => ({
            id: s.id,
            title: s.shown + "  " + s.name,
            subtitle: qsTr("Enter copies it"),
            remember: true,
            run: () => symbols.copy(s.character, s.shown)
        }))
    }

    // For copying: a TextEdit holds the text the clipboard gets (as the
    // calculator does).
    property TextEdit clip: TextEdit {
        visible: false
    }
    function copy(text, shown) {
        clip.text = text
        clip.selectAll()
        clip.copy()
        Shell.notify(qsTr("Copied"), shown, "done")
    }
}
