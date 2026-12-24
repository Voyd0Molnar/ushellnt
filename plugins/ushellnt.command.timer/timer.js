// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Reads a timer out of what is typed: "10 min tea", "tea 10 min",
// "1h 30 min", "90 s". No Qt and no clock here (tst_command_timer).
//
// read(query) -> { ok: false } or { ok: true, seconds, label }.
.pragma library

var MAX_LENGTH = 80
var LONGEST = 24 * 60 * 60

// Spelled out: a guessed ending would answer half-typed words. No bare "m":
// that is metres.
var UNITS = {
    1: "s sec secs second seconds sek sekunda sekundy sekund sekunde sekunden sekunder с сек секунда секунды секунд секунду",
    60: "min mins minute minutes minuta minuty minut minutę minuten minutter мин минута минуты минут минуту",
    3600: "h hr hrs hour hours godz godzina godziny godzin godzinę std stunde stunden time timer ч час часа часов"
}
// Said before a timer, not a name for it.
var CALLED = /^(?:timer|minutnik|kurzzeitwecker|nedtælling|таймер)(?=\s|$)\s*/
// "10 min to s", "10 min in h": a conversion, the calculator's, also while
// its unit is still to come. "10 min na jajka" is a timer for the eggs.
var CONVERSION = /^(?:to|in|into|as|na|w|do|zu|nach|til|i|в|на)(?:\s+(\S+))?$/
var OTHER_UNITS = "ms d day days week weeks dni dzień tydzień tygodnie tygodni tag tage tagen woche wochen dag dage uge uger день дня дней неделя недели недель"

function secondsIn(word) {
    for (const seconds in UNITS)
        if (UNITS[seconds].split(" ").indexOf(word) >= 0)
            return Number(seconds)
    return 0
}

// The time at the start of `text`: { seconds, rest }, or null.
function timeAtStart(text) {
    let seconds = 0
    let rest = text
    let last = Infinity
    for (;;) {
        const m = /^(\d{1,4}(?:[.,]\d{1,2})?)\s*([^\s\d.,;:+*\/()=-]+)\.?(?=[\s\d]|$)\s*/.exec(rest)
        const unit = m ? secondsIn(m[2].toLowerCase()) : 0
        if (!unit || unit >= last) // hours, then minutes, then seconds
            break
        seconds += Number(m[1].replace(",", ".")) * unit
        last = unit
        rest = rest.slice(m[0].length)
    }
    return last === Infinity ? null : { seconds: Math.round(seconds), rest: rest.trim() }
}

function read(query) {
    const no = { ok: false }
    const text = String(query || "").trim().replace(/\s+/g, " ")
    if (text === "" || text.length > MAX_LENGTH)
        return no
    const called = CALLED.exec(text.toLowerCase())
    // "timer 10 min", but "2 timer" (Danish: two hours) has its number first.
    const body = called ? text.slice(called[0].length) : text
    let time = timeAtStart(body)
    let label = time ? time.rest : ""
    if (!time) {
        // The name first: the time is the last thing typed.
        const at = body.search(/\s\d[\d.,]*\s*[^\s\d]+(?:\s*\d+\s*[^\s\d]+){0,2}$/)
        if (at <= 0)
            return no
        time = timeAtStart(body.slice(at + 1))
        label = body.slice(0, at).trim()
        if (!time || time.rest !== "")
            return no
    }
    if (time.seconds < 1 || time.seconds > LONGEST || isConversion(label))
        return no
    // A name has a letter in it; "10 min 5" or "3 + 10 min" is something else.
    if (label !== "" && !/[A-Za-z\u00c0-\u024f\u0400-\u04ff]/.test(label))
        return no
    if (/[=*\/^]|^[+-]/.test(label))
        return no
    return { ok: true, seconds: time.seconds, label: label }
}

function isConversion(label) {
    const m = CONVERSION.exec(label.toLowerCase())
    return m !== null && (m[1] === undefined || secondsIn(m[1]) > 0 || OTHER_UNITS.split(" ").indexOf(m[1]) >= 0)
}

function parts(seconds) {
    return { h: Math.floor(seconds / 3600), min: Math.floor(seconds / 60) % 60, s: seconds % 60 }
}
