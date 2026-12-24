// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "calc.js" as Calc

// A command plugin (kind "command"): type a sum or a conversion into the
// palette - "2 + 3 * 4", "15% * 80", "10 km in mi", "72 f to c" - and the
// answer is the first entry; Enter copies it. calc.js parses it (no eval);
// nothing here goes online, runs a program or keeps what is typed.
QtObject {
    id: calc

    property string pluginId // set by the palette

    property var commands: []

    function search(query) {
        const r = Calc.answer(query)
        if (!r.ok)
            return []
        return [{
            id: "result",
            title: "= " + r.text,
            subtitle: qsTr("Enter copies the answer"),
            remember: false,
            run: () => calc.copy(r.text)
        }]
    }

    // For copying: a TextEdit holds the text the clipboard gets (as the
    // clock's "Copy" does).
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
