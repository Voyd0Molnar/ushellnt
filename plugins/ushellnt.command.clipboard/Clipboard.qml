// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import UShellNT
import "text.js" as Changes

// A command plugin (kind "command"): the text in the clipboard, changed in
// place - without its formatting, in capitals or small letters, without
// accents - or its words counted. The clipboard is read only when one of
// these is chosen; nothing is kept, logged or sent.
QtObject {
    id: clipboard

    property string pluginId // set by the palette

    readonly property int longest: 100000

    property var commands: [
        { id: "plain", title: qsTr("Clipboard: plain text"), subtitle: qsTr("Takes the formatting away, so it pastes like typed text"),
          keywords: "clipboard paste unformatted plain text", run: () => clipboard.apply("plain") },
        { id: "capitals", title: qsTr("Clipboard: CAPITALS"), keywords: "clipboard upper case uppercase capitals", run: () => clipboard.apply("capitals") },
        { id: "small", title: qsTr("Clipboard: small letters"), keywords: "clipboard lower case lowercase", run: () => clipboard.apply("small") },
        { id: "accents", title: qsTr("Clipboard: without accents"), subtitle: qsTr("Zażółć becomes Zazolc"),
          keywords: "clipboard diacritics ascii accents", run: () => clipboard.apply("accents") },
        { id: "count", title: qsTr("Clipboard: count the words"), keywords: "clipboard words characters letters count length", run: () => clipboard.count() }
    ]

    // A TextInput, not a TextEdit: it reads and gives plain text only, a
    // TextEdit would put its own formatting back beside it.
    property TextInput field: TextInput {
        visible: false
        maximumLength: clipboard.longest + 1
    }

    // The clipboard's text, or "" after saying why there is none.
    function read() {
        field.clear()
        field.paste()
        const text = field.text
        field.clear()
        if (text === "")
            Shell.notify(qsTr("Clipboard"), qsTr("There is no text in the clipboard."), "info")
        else if (text.length > longest)
            Shell.notify(qsTr("Clipboard"), qsTr("This text is too long: %1 characters at most.").arg(longest.toLocaleString(Qt.locale(), "f", 0)), "failed")
        else
            return text
        return ""
    }
    function apply(how) {
        const text = read()
        if (text === "")
            return
        field.text = Changes.change(how, text)
        field.selectAll()
        field.copy()
        field.clear()
        Shell.notify(qsTr("Clipboard"), qsTr("The changed text is in the clipboard."), "done")
    }
    function count() {
        const text = read()
        if (text === "")
            return
        const n = Changes.count(text)
        Shell.notify(qsTr("Clipboard"), qsTr("%n word(s)", "", n.words) + " · " + qsTr("%n character(s)", "", n.characters), "info")
    }
}
