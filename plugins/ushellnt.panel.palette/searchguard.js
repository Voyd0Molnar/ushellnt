// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// A command plugin's search(query) runs on each keystroke, on the palette's
// own thread: one slow or broken plugin must not make typing lag. Each
// answer is timed; an answer later than BUDGET_MS is dropped for that
// keystroke (the palette asks again a moment later, up to three times per query),
// and a plugin that is late or throws STRIKES times in a row is
// not asked again until the shell starts again. A good answer clears its
// strikes. A plugin's first answer has FIRST_BUDGET_MS: the first call pays
// for compiling its code, and a slow machine took longer than BUDGET_MS for
// that alone (VM run 24: the test plugin's first answer was dropped, and
// with the query unchanged it was never asked again). Plain functions of their arguments (no Qt), so tst_palette2 runs
// them in a bare QJSEngine too.
.pragma library

var BUDGET_MS = 50
var FIRST_BUDGET_MS = 1000
var STRIKES = 5
var MAX_ITEMS = 10 // what one plugin may add for one keystroke

function newState() {
    return { strikes: {}, paused: {}, asked: {} }
}

// Asks plugin `id` through `call` (a function giving its answer), timed by
// `clock` (a function giving milliseconds). Returns { items, took, late,
// failed, pausedNow, skipped }: items is what may be shown (an array,
// possibly empty); pausedNow is true on the strike that pauses the plugin.
function ask(state, id, call, clock) {
    if (state.paused[id])
        return { items: [], skipped: true }
    const start = clock()
    let answer = []
    let failed = ""
    try {
        answer = call()
    } catch (e) {
        failed = String(e)
    }
    const took = clock() - start
    const first = !state.asked[id]
    state.asked[id] = true
    const late = !failed && took > (first ? FIRST_BUDGET_MS : BUDGET_MS)
    if (failed || late) {
        const strikes = (state.strikes[id] || 0) + 1
        state.strikes[id] = strikes
        const pausedNow = strikes >= STRIKES
        if (pausedNow)
            state.paused[id] = true
        return { items: [], took: took, late: late, failed: failed, pausedNow: pausedNow }
    }
    state.strikes[id] = 0
    const items = Array.isArray(answer) ? answer.slice(0, MAX_ITEMS) : []
    return { items: items, took: took }
}

function isPaused(state, id) {
    return !!state.paused[id]
}
