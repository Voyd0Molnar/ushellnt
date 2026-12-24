// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// What the clipboard commands make of a text. No Qt here
// (tst_command_clipboard).
.pragma library

// Letters that are not a plain one with a mark on it.
var PLAIN = { "ł": "l", "Ł": "L", "ø": "o", "Ø": "O", "đ": "d", "Đ": "D", "ð": "d", "Ð": "D", "ı": "i",
              "ß": "ss", "ẞ": "SS", "æ": "ae", "Æ": "AE", "œ": "oe", "Œ": "OE", "þ": "th", "Þ": "Th" }

// Latin letters only: Cyrillic й and ё are letters of their own.
function withoutAccents(text) {
    return text.normalize("NFD")
        .replace(/([A-Za-z])[\u0300-\u036f]+/g, "$1")
        .normalize("NFC")
        .replace(/[łŁøØđĐðÐıßẞæÆœŒþÞ]/g, c => PLAIN[c])
}

// Characters as people count them: an emoji beyond the first plane is one
// (two in length, and in the QML engine's Array.from too).
function count(text) {
    const words = text.trim() === "" ? 0 : text.trim().split(/\s+/).length
    return { words: words, characters: text.replace(/[\ud800-\udbff][\udc00-\udfff]/g, "x").length }
}

function change(how, text) {
    switch (how) {
    case "capitals": return text.toUpperCase()
    case "small": return text.toLowerCase()
    case "accents": return withoutAccents(text)
    }
    return text // "plain": only the formatting goes
}
