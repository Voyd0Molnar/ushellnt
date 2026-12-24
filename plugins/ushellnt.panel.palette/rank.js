// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The search's ranking: how well a typed text matches an item's
// words, and how much the user uses it ("frecency": often and lately).
// Plain functions of their arguments (no Qt), so tst_palette runs them in
// a bare QJSEngine too.
.pragma library

// What is kept of the uses (key -> { n, t }: how many, the last one in ms).
var HALF_LIFE_DAYS = 30   // a use counts half after a month...
var FLOOR = 0.05          // ...and never quite nothing while it is kept
var MAX_AGE_DAYS = 180    // not used for half a year: forgotten
var MAX_TOTAL = 1000      // more uses than this together: all of them age
var AGING = 0.9           // ...by this much, and what falls under 1 goes
var MAX_ENTRIES = 250     // never more remembered than this

// Longer than this, a query is cut before it is matched: a pasted page
// matches nothing anyway, and the palette must not stall on it.
var MAX_QUERY = 128

// Letters that do not come apart into a base letter and a mark (NFD), or
// whose plain spelling is two letters: [the one letter, the spelled-out
// form]. ü is u and also ue (German), å is a and also aa (Danish), ø is o
// and oe, ł is l, ß is ss, ё is е, and the µ of µShellNT is u.
var LETTERS = {
    "ä": ["a", "ae"], "ö": ["o", "oe"], "ü": ["u", "ue"], "ß": ["ss", "ss"], "ẞ": ["ss", "ss"],
    "æ": ["ae", "ae"], "ø": ["o", "oe"], "å": ["a", "aa"],
    "ł": ["l", "l"], "đ": ["d", "d"], "œ": ["oe", "oe"], "ı": ["i", "i"],
    "ё": ["е", "е"], "й": ["и", "й"],
    "µ": ["u", "u"]
}
var MARKS = /[\u0300-\u036f]/g
var HAS_NORMALIZE = typeof "".normalize === "function"

// `text` as it is compared: lower case, without accents and marks (Żółw ->
// zolw), the letters above replaced by their one letter - or, with
// `spelled`, by their spelled-out form (Müller -> mueller, Århus ->
// aarhus). Polish, German, Danish and Russian typed without their own
// keyboard still find what they mean.
function fold(text, spelled) {
    const lower = String(text).toLowerCase()
    let out = ""
    for (const ch of lower) {
        const known = LETTERS[ch]
        if (known)
            out += known[spelled ? 1 : 0]
        else if (ch.charCodeAt(0) < 128)
            out += ch
        else
            out += HAS_NORMALIZE ? ch.normalize("NFD").replace(MARKS, "") : ch
    }
    return out
}

// A folded text ready to be matched: the text, where its words start
// (after the first) and its initials - worked out once, not per letter
// typed.
function folded(text) {
    const starts = []
    let ini = text.length && WORD_BREAKS.indexOf(text[0]) < 0 ? text[0] : ""
    for (let i = 1; i < text.length; ++i) {
        if (WORD_BREAKS.indexOf(text[i - 1]) >= 0 && WORD_BREAKS.indexOf(text[i]) < 0) {
            starts.push(i)
            ini += text[i]
        }
    }
    return { t: text, starts: starts, ini: ini }
}

// The folded forms of an item's title and keywords, made once and kept on
// the item (a rebuild makes new items): [title, title spelled, keywords,
// keywords spelled]. Typing then compares plain strings only.
function keysOf(item) {
    if (!item._folded) {
        const kw = item.keywords || ""
        const title = fold(item.title), spelled = fold(item.title, true)
        const kwTitle = fold(kw), kwSpelled = fold(kw, true)
        item._folded = [folded(title), spelled === title ? null : folded(spelled),
                        folded(kwTitle), kwSpelled === kwTitle ? null : folded(kwSpelled)]
    }
    return item._folded
}
// Every item's folded forms at once (after a rebuild, before any typing).
function prepare(items) {
    for (const item of items)
        keysOf(item)
    return items
}

// The query as it is compared: folded, at most MAX_QUERY long, its spaces
// one each ("item 39" is the start of "Item 39", not of "Item 139").
function foldQuery(query) {
    return fold(String(query).slice(0, MAX_QUERY)).replace(/\s+/g, " ").trim()
}

var WORD_BREAKS = " :-_./()[]\\+&,"

// How well the folded query `q` matches the folded text `t`: a score > 0,
// or -1. In tiers, each above all of the next: the start of the text
// (100+), the start of a word (80+), the words' initials (70+: "vsc" for
// Visual Studio Code), anywhere (60+), and last the letters in order with
// gaps (at most 50; at word starts and in one run counts most). `tight`
// is `q` without its spaces, for the letters with gaps ("note pad" finds
// Notepad); the caller makes it once per query.
function matchFolded(q, f, tight) {
    if (!q)
        return 0
    if (!f)
        return -1
    const t = f.t
    const letters = tight === undefined ? q.replace(/ /g, "") : tight
    if (letters.length > t.length || t.indexOf(letters[0]) < 0)
        return -1 // longer than the text, or its first letter is not there
    if (t.startsWith(q))
        return 100 + q.length
    for (const i of f.starts)
        if (t.startsWith(q, i))
            return 80 + q.length
    if (q.length >= 2 && f.ini.startsWith(q))
        return 70 + q.length
    const at = t.indexOf(q)
    if (at >= 0)
        return 60 + q.length - Math.min(at, 50) * 0.1
    let score = 0, ti = 0, run = 0
    for (let qi = 0; qi < letters.length; ++qi) {
        const found = t.indexOf(letters[qi], ti)
        if (found < 0)
            return -1
        const atWord = found === 0 || WORD_BREAKS.indexOf(t[found - 1]) >= 0
        run = found === ti ? run + 1 : 0
        score += 1 + (atWord ? 3 : 0) + run * 2 - Math.min(found - ti, 5) * 0.2
        ti = found + 1
    }
    return Math.min(50, Math.max(1, score))
}

// The letters of `query` in `text`, whatever their case and accents.
function match(query, text) {
    const q = foldQuery(query)
    return Math.max(matchFolded(q, folded(fold(text))), matchFolded(q, folded(fold(text, true))))
}

// How much an item is used: its uses, fading smoothly with the time since
// the last one (half after HALF_LIFE_DAYS), never below FLOOR of them.
function frecency(use, now) {
    if (!use || !(use.n > 0))
        return 0
    const days = Math.max(0, (now - use.t) / 86400000)
    return use.n * Math.max(FLOOR, Math.pow(0.5, days / HALF_LIFE_DAYS))
}

// The uses after `key` was picked at `now`: a new object (the old one is
// left as it was). Kept small: what was not used for MAX_AGE_DAYS goes;
// when all the uses together pass MAX_TOTAL they all age (x AGING, under
// 1 goes), so an old habit gives way to a new one; past MAX_ENTRIES the
// least used go. The item just picked always stays.
function record(uses, key, now) {
    const out = {}
    for (const k in uses) {
        const u = uses[k]
        if (u && u.n > 0 && (now - u.t) / 86400000 <= MAX_AGE_DAYS)
            out[k] = { n: u.n, t: u.t }
    }
    const was = out[key] || { n: 0, t: now }
    out[key] = { n: was.n + 1, t: now }

    let total = 0
    for (const k in out)
        total += out[k].n
    if (total > MAX_TOTAL) {
        for (const k in out) {
            const n = Math.round(out[k].n * AGING * 100) / 100
            if (n < 1 && k !== key)
                delete out[k]
            else
                out[k].n = Math.max(n, 1)
        }
    }
    const keys = Object.keys(out)
    if (keys.length > MAX_ENTRIES) {
        keys.sort((a, b) => (b === key) - (a === key) || frecency(out[b], now) - frecency(out[a], now))
        for (const k of keys.slice(MAX_ENTRIES))
            delete out[k]
    }
    return out
}

// The uses read from their saved text: an object, never null.
function parse(text) {
    try {
        const u = JSON.parse(text)
        return u && typeof u === "object" && !Array.isArray(u) ? u : {}
    } catch (e) {
        return {}
    }
}

// The items for `query`, best first: { item, score }. Equal scores keep
// one order: by the folded title (quick; a locale's order only between
// titles that fold the same), then by key.
function rank(items, query, uses, now, limit) {
    const q = query ? foldQuery(query) : ""
    const tight = q.replace(/ /g, "")
    const out = []
    for (const item of items) {
        let m = 0
        if (q) {
            // Missed for the start of this query: misses for all of it too
            // (whatever matches "edit" matches "ed"), so typing on skips it
            // at once.
            if (item._missed && tight.startsWith(item._missed) && !item.found)
                continue
            const k = keysOf(item)
            m = Math.max(matchFolded(q, k[0], tight), matchFolded(q, k[1], tight),
                         matchFolded(q, k[2], tight) - 10, matchFolded(q, k[3], tight) - 10)
            if (m < 0)
                item._missed = tight
            // A command plugin's answer to what was typed (search()) matches
            // whatever its letters.
            if (item.found)
                m = Math.max(m, 90)
            if (m < 0)
                continue
        }
        const f = item.remember === false ? 0 : frecency(uses[item.key], now)
        // Without a query: only what was used, most used first (and what
        // asks to be there, like a running job).
        if (!q && f <= 0 && !item.always)
            continue
        out.push({ item: item, score: m + 8 * Math.log(1 + f) + (item.boost || 0), match: m })
    }
    const order = (x, y) => x < y ? -1 : x > y ? 1 : 0
    const before = (a, b) => b.score - a.score || order(keysOf(a.item)[0].t, keysOf(b.item)[0].t)
                             || a.item.title.localeCompare(b.item.title) || order(a.item.key, b.item.key)
    if (!(limit > 0) || out.length <= limit) {
        out.sort(before)
        return out.slice(0, limit)
    }
    // Thousands of matches (every app has an "e"): only the first `limit`
    // are kept in order as the others pass by, not all of them sorted.
    const top = []
    for (const r of out) {
        if (top.length === limit && before(r, top[limit - 1]) >= 0)
            continue
        let lo = 0, hi = top.length
        while (lo < hi) {
            const mid = (lo + hi) >> 1
            if (before(r, top[mid]) < 0)
                hi = mid
            else
                lo = mid + 1
        }
        top.splice(lo, 0, r)
        if (top.length > limit)
            top.pop()
    }
    return top
}

// --- the list as it is shown -----------------------------------------------

// The groups under the best result, in this order always: a group does not
// change places while one types. Each shows its first few; past those only
// what matches clearly, so "theme" still lists every theme and "pa" is no
// page of chance hits. Letters with gaps ("Performance Monitor" for "pa")
// are not shown at all once something answers properly.
var SECTIONS = ["apps", "windows", "files", "settings", "remotes", "commands"]
var CAPS = { apps: 5, windows: 4, files: 5, settings: 3, remotes: 3, commands: 5 }
var GOOD_MATCH = 60 // the query as it is, somewhere in the text
var CLEAR_MATCH = 75 // past a group's few: the start of a word, by more than a few letters

// `ranked` (rank()'s answer) and the found `files` as the list's rows:
// { item, score, match, section, head }. The first is the best result,
// under no heading; then the groups, the first row of each with `head`, the
// group's name. The files never take the first place from another result:
// they come a moment later, and what Enter runs must not change then.
function arrange(ranked, files) {
    const out = []
    const row = (r, section, head) => ({ item: r.item, score: r.score, match: r.match, section: section, head: head })
    if (ranked.length > 0)
        out.push(row(ranked[0], "best", ""))
    const groups = {}
    const enough = Math.min(GOOD_MATCH, ranked.reduce((most, r) => Math.max(most, r.match), 0)) * 0.75
    for (const r of ranked.slice(1)) {
        if (r.match < enough)
            continue
        const s = r.item.section || "commands"
        if (!groups[s])
            groups[s] = []
        if (groups[s].length < CAPS[s] || (r.match >= CLEAR_MATCH && s === "commands"))
            groups[s].push(r)
    }
    groups.files = files.slice(0, CAPS.files)
    for (const s of SECTIONS)
        for (let i = 0; i < (groups[s] || []).length; ++i)
            out.push(row(groups[s][i], s, i === 0 ? s : ""))
    return out
}

// Nothing typed: what asks to be there (a running job), then what was used
// last, the latest first.
function recent(items, uses, limit) {
    const used = []
    const always = []
    for (const item of items) {
        const u = item.remember === false ? null : uses[item.key]
        if (item.always)
            always.push({ item: item, score: 0, t: 0 })
        else if (u && u.n > 0)
            used.push({ item: item, score: 0, t: u.t })
    }
    used.sort((a, b) => b.t - a.t || (a.item.key < b.item.key ? -1 : 1))
    return always.concat(used.slice(0, limit))
                 .map((r, i) => ({ item: r.item, score: 0, match: 0, section: "recent", head: i === always.length ? "recent" : "" }))
}

// Every item of a kind, for a first sign with nothing after it (">"): the
// most used first, then by name.
function every(items, uses, now) {
    const f = item => item.remember === false ? 0 : frecency(uses[item.key], now)
    return items.map(item => ({ item: item, score: f(item), match: 0 }))
                .sort((a, b) => b.score - a.score || a.item.title.localeCompare(b.item.title))
}

// What parts a file's name into words.
var NAME_BREAKS = /[\s\-_.,;:()\[\]{}+&'"!#%=@~^$\/\\]+/

// Whether a file's name answers `query` still: the start of the name, or
// every word of it the start of one of the name's words. The same rule the
// index is asked with, so what was found for "pa" can stay, narrowed, while
// the answer for "par" is on its way.
function nameMatches(name, query) {
    const q = foldQuery(query)
    if (!q)
        return false
    for (const spelled of [false, true]) {
        const n = fold(name, spelled)
        if (n.startsWith(q))
            return true
        const words = n.split(NAME_BREAKS).filter(w => w)
        const asked = q.split(NAME_BREAKS).filter(w => w)
        if (asked.length > 0 && asked.every(a => words.some(w => w.startsWith(a))))
            return true
    }
    return false
}

// Files by how their name starts, then by use; the provider's order (the
// newest first) between equals.
function orderFiles(files, query, uses, now) {
    const q = foldQuery(query)
    const tier = item => {
        const m = Math.max(matchFolded(q, keysOf(item)[0]), matchFolded(q, keysOf(item)[1]))
        return (m >= 100 ? 2 : m >= 80 ? 1 : 0) * 100 + 8 * Math.log(1 + frecency(uses[item.key], now))
    }
    return files.map((item, i) => ({ item: item, score: tier(item), match: GOOD_MATCH, i: i }))
                .sort((a, b) => b.score - a.score || a.i - b.i)
}

// --- the letters that matched ----------------------------------------------

// Where `query` is in `text`: [[from, to], ...] in the text's own letters,
// the way matchFolded() finds it - the start, a word's start, the words'
// initials, anywhere, the letters with gaps; for several words each at a
// word's start. Empty when it matched something else (a keyword).
function marks(text, query) {
    const q = foldQuery(query)
    text = String(text)
    if (!q || !text)
        return []
    for (const spelled of [false, true]) {
        // The folded text, and for each of its letters the one it came from.
        let t = ""
        const from = [], to = []
        let at = 0
        for (const ch of text) {
            const f = fold(ch, spelled)
            for (let k = 0; k < f.length; ++k) {
                from.push(at)
                to.push(at + ch.length)
            }
            t += f
            at += ch.length
        }
        const span = (i, n) => [from[i], to[i + n - 1]]
        const f = folded(t)
        const wordAt = w => t.startsWith(w) ? 0 : f.starts.find(i => t.startsWith(w, i))
        const whole = wordAt(q)
        if (whole !== undefined)
            return [span(whole, q.length)]
        const words = q.split(" ")
        const places = words.map(wordAt)
        if (words.length > 1 && places.every(p => p !== undefined))
            return join(places.map((p, i) => span(p, words[i].length)))
        const tight = q.replace(/ /g, "")
        const heads = (t.length && WORD_BREAKS.indexOf(t[0]) < 0 ? [0] : []).concat(f.starts)
        const ini = f.ini.indexOf(tight)
        if (tight.length > 1 && ini >= 0)
            return join(heads.slice(ini, ini + tight.length).map(i => span(i, 1)))
        const inside = t.indexOf(q)
        if (inside >= 0)
            return [span(inside, q.length)]
        const gaps = []
        let i = 0
        for (const letter of tight) {
            const found = t.indexOf(letter, i)
            if (found < 0)
                break
            gaps.push(span(found, 1))
            i = found + 1
        }
        if (gaps.length === tight.length)
            return join(gaps)
    }
    return []
}

// Ranges in order, those that touch made one.
function join(ranges) {
    const out = []
    for (const r of ranges.slice().sort((a, b) => a[0] - b[0])) {
        const last = out[out.length - 1]
        if (last && r[0] <= last[1])
            last[1] = Math.max(last[1], r[1])
        else
            out.push([r[0], r[1]])
    }
    return out
}

// `text` for a StyledText label, what matched in bold. A file or a window
// may be called anything: nothing in it is read as markup.
function marked(text, query) {
    const plain = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
    text = String(text)
    let out = "", at = 0
    for (const [a, b] of marks(text, query)) {
        out += plain(text.slice(at, a)) + "<b>" + plain(text.slice(a, b)) + "</b>"
        at = b
    }
    return out + plain(text.slice(at))
}
