// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

.pragma library

// The calendars read once for every clock and meeting widget. A bar on
// each screen has a clock on each, and they show the same addresses: one
// read (by whichever widget asks first) feeds them all, rather than one per
// screen and per widget. A library script is one instance per QML engine,
// and all the shell's bars share one engine. The meeting widget imports it
// from here, as it does the clock's ical.js.
//
//   Calendars.load(urls, () => new XMLHttpRequest(), ICal.parse,
//                  (events, failed) => { ... }, force, maxAge)
//
// `failed`: how many of the addresses could not be read. `maxAge` (ms,
// optional): how old a read may be and still be handed out. The clock reads
// every 30 minutes and keeps the default; the meeting widget reads every 15
// and passes its own, shorter age.
//
// The request is made through the caller's function, so it is the
// clock's own (the net gate sees the same request as before).

// Younger than this is fresh enough for another clock: just under the
// clocks' 30-minute timer, so the first clock to wake reads and the rest
// get what it read.
const freshFor = 28 * 60 * 1000

// addresses (one per line) -> { time, events, failed, waiting, busy, started }
const store = {}

function load(urls, makeRequest, parse, done, force, maxAge) {
    if (urls.length === 0) {
        done([], 0)
        return
    }
    const key = urls.join("\n")
    let entry = store[key]
    if (!entry)
        entry = store[key] = { time: 0, events: [], failed: 0, waiting: [], busy: false, started: 0 }
    if (!force && entry.time > 0 && Date.now() - entry.time < (maxAge > 0 ? maxAge : freshFor)) {
        done(entry.events, entry.failed)
        return
    }
    entry.waiting.push(done)
    // The read under way answers this clock too - unless it never came
    // back (the clock that made it went away and took its requests along).
    if (entry.busy && Date.now() - entry.started < 60 * 1000)
        return
    entry.busy = true
    entry.started = Date.now()
    const round = entry.started

    const parts = []
    let pending = urls.length
    let failed = 0
    for (const url of urls) {
        const xhr = makeRequest()
        xhr.onreadystatechange = () => {
            if (xhr.readyState !== 4) // DONE
                return
            // parse() caps what it reads (ical.js); a file it cannot read,
            // or one that throws, counts as failed - and the others still
            // come through.
            let read = null
            if (xhr.status === 200 && xhr.responseText.indexOf("BEGIN:VCALENDAR") >= 0) {
                try {
                    read = parse(xhr.responseText)
                } catch (e) {
                    read = null
                }
            }
            if (read && (read.length > 0 || xhr.responseText.indexOf("BEGIN:VEVENT") < 0))
                for (const ev of read)
                    parts.push(ev)
            else
                ++failed
            if (--pending > 0 || entry.started !== round)
                return // more to come, or an older read that was given up
            entry.time = Date.now()
            entry.events = parts
            entry.failed = failed
            entry.busy = false
            const waiting = entry.waiting
            entry.waiting = []
            for (const callback of waiting) {
                // A clock whose bar went away meanwhile has nothing to show it on.
                try {
                    callback(entry.events, entry.failed)
                } catch (e) {
                }
            }
        }
        xhr.open("GET", url)
        xhr.send()
    }
}

