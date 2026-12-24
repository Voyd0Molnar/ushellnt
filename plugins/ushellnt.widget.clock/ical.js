// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// iCalendar (RFC 5545) for the calendar card: VEVENTs and their repeats.
//
//   parse(text, zone)           -> [event] (start/end as Date, allDay, rrule,
//                                  exdates, recurrenceId, uid, summary, location,
//                                  description, url, conference, zone)
//   occurrences(events, from, to) -> [{ summary, location, start, end, allDay,
//                                  description, url, conference }]
//                                  every occurrence touching [from, to), sorted
//   joinLink(occurrence)        -> the Teams, Zoom, Meet or Webex address in it,
//                                  or "" (also used by the next-meeting widget)
//
// Time zones. QML's JavaScript has no time zone database, so parse() takes
// `zone(tzid, "2026-03-08T09:00:00")` -> seconds east of UTC at that wall
// time, or undefined for a zone it does not know (the widgets pass
// Shell.zoneOffset: IANA ids, Windows' names, vendor-prefixed ids - see
// core/host/timezones.h). A TZID it does not know is read with the file's
// own VTIMEZONE (its STANDARD / DAYLIGHT offsets and their yearly switch
// rules); one neither knows is local time, said once in the log. Without
// `zone` (the tests' plain engine) only the VTIMEZONE is tried. UTC ("Z")
// and floating times are exact; all-day dates float.
//
// A repeat is worked out in its event's own zone: a 9:00 weekly meeting in
// New York stays at 9:00 New York, so in Warsaw it moves for the weeks
// between the two countries' clock changes. A UTC start repeats in UTC.
//
// RRULE: DAILY, WEEKLY, MONTHLY, YEARLY with INTERVAL, COUNT, UNTIL, BYDAY
// (also "1MO", "-1FR" in a month), BYMONTHDAY, WKST (the day weeks begin
// on, Monday unless said: Outlook writes WKST=SU, which moves a fortnightly
// Sunday-and-Monday meeting); EXDATE (a date alone on a timed repeat takes
// out that day's occurrence, as some calendars write it); RECURRENCE-ID
// replaces one. A component inside an event (VALARM) does not touch the
// event's fields.
//
// The text comes from a server (and an invitation's from whoever sent it):
// everything is capped so one file cannot hold the bars up. A file over
// MAX_TEXT reads as nothing, a line over MAX_LINE is skipped, at most
// MAX_EVENTS events are kept, and occurrences() stops after MAX_STEPS
// repeat steps in all (a rule that repeats daily for a billion times from
// 1970 costs no more than that: a COUNT rule jumps whole periods to the
// shown range, counting what it jumped over).
.pragma library

const MAX_TEXT = 8 * 1024 * 1024
const MAX_LINE = 256 * 1024
const MAX_EVENTS = 20000
const MAX_STEPS = 100000
const MAX_LIST = 64 // BYDAY / BYMONTHDAY entries kept
const MAX_ZONES = 64 // TZIDs and VTIMEZONEs of one file
const DAY = 86400000

const DAYS = { SU: 0, MO: 1, TU: 2, WE: 3, TH: 4, FR: 5, SA: 6 }

function warn(text) {
    if (typeof console !== "undefined")
        console.log(text)
}

function unescapeText(s) {
    return s.replace(/\\\\/g, "\u0000").replace(/\\n/gi, "\n").replace(/\\([,;])/g, "$1").replace(/\u0000/g, "\\")
}

// Wall-clock times are kept as Dates whose UTC fields hold the time on the
// wall ("wall" Dates, read with getUTC...). A zone turns them into real
// instants and back.
const LOCAL = {
    toReal: w => {
        const d = new Date(w)
        return new Date(d.getUTCFullYear(), d.getUTCMonth(), d.getUTCDate(),
                        d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds()).getTime()
    },
    toWall: r => {
        const d = new Date(r)
        return Date.UTC(d.getFullYear(), d.getMonth(), d.getDate(), d.getHours(), d.getMinutes(), d.getSeconds())
    }
}
const UTC = { toReal: w => w, toWall: r => r }

// offsetOf(wallMs) -> seconds east of UTC at that wall time.
function offsetZone(offsetOf) {
    return {
        toReal: w => w - offsetOf(w) * 1000,
        // Near enough for where a repeat starts looking (it starts a period early).
        toWall: r => r + offsetOf(r + offsetOf(r) * 1000) * 1000
    }
}

function usableOffset(v) {
    return typeof v === "number" && isFinite(v) && Math.abs(v) <= 18 * 3600
}

// A zone answered by the caller's zone(): null when it does not know the id.
function askedZone(tzid, zone) {
    const cache = new Map()
    const ask = w => {
        if (!isFinite(w) || Math.abs(w) > 8.64e15)
            return NaN
        let v
        try {
            v = zone(tzid, new Date(w).toISOString().slice(0, 19))
        } catch (e) {
            v = undefined
        }
        return usableOffset(v) ? v : NaN
    }
    const probe = ask(Date.now())
    if (!usableOffset(probe))
        return null
    return offsetZone(w => {
        let v = cache.get(w)
        if (v === undefined) {
            v = ask(w)
            if (!usableOffset(v))
                v = probe // a time it cannot read: the zone's offset now
            if (cache.size >= 4096)
                cache.clear()
            cache.set(w, v)
        }
        return v
    })
}

// When observance `o` of a VTIMEZONE switches in `year`: [] or [wall ms].
function onsets(o, year) {
    if (!isFinite(o.start))
        return []
    const s = new Date(o.start)
    if (s.getUTCFullYear() > year)
        return []
    const r = o.rule
    if (!r || r.freq !== "YEARLY")
        return s.getUTCFullYear() === year ? [o.start] : []
    if (r.until && r.until.getTime() < Date.UTC(year, 0, 1))
        return []
    const month = r.byMonth && r.byMonth.length ? r.byMonth[0] - 1 : s.getUTCMonth()
    let day
    if (r.byDay && r.byDay.length) {
        const b = r.byDay[0]
        const last = new Date(Date.UTC(year, month + 1, 0)).getUTCDate()
        const all = []
        for (let d = 1; d <= last; ++d)
            if (new Date(Date.UTC(year, month, d)).getUTCDay() === b.day)
                all.push(d)
        if (r.byMonthDay && r.byMonthDay.length) // "the Sunday on or after the 8th"
            day = all.find(d => r.byMonthDay.indexOf(d) >= 0)
        else
            day = b.n > 0 ? all[b.n - 1] : b.n < 0 ? all[all.length + b.n] : all[0]
    } else {
        day = r.byMonthDay && r.byMonthDay.length ? r.byMonthDay[0] : s.getUTCDate()
    }
    if (!day)
        return []
    const t = Date.UTC(year, month, day, s.getUTCHours(), s.getUTCMinutes(), s.getUTCSeconds())
    return t >= o.start ? [t] : []
}

// A VTIMEZONE's observances -> offsetOf(wallMs): the offset of the last
// switch at or before that time.
function vtimezone(list) {
    return w => {
        const y = new Date(w).getUTCFullYear()
        let best = -Infinity, off = NaN
        for (const o of list)
            for (const t of onsets(o, y - 1).concat(onsets(o, y)))
                if (t <= w && t > best) {
                    best = t
                    off = o.to
                }
        if (!usableOffset(off)) { // before every switch: the oldest one's "from"
            let oldest = Infinity
            for (const o of list)
                if (isFinite(o.start) && o.start < oldest) {
                    oldest = o.start
                    off = usableOffset(o.from) ? o.from : o.to
                }
        }
        return usableOffset(off) ? off : 0
    }
}

// "+0100", "-0500", "+053000" -> seconds east of UTC
function parseOffset(v) {
    const m = /^([+-])(\d{2})(\d{2})(\d{2})?$/.exec(v.trim())
    if (!m)
        return NaN
    const s = +m[2] * 3600 + +m[3] * 60 + (m[4] ? +m[4] : 0)
    return m[1] === "-" ? -s : s
}

// "20261203T090000Z", "20261203T090000", "20261203" -> one of
//   { date, allDay: true }                 a floating date
//   { date, allDay: false[, utc: true] }   a floating or a UTC time
//   { wall, tzid, allDay: false }          a time in a named zone (wall ms)
function parseDate(value, params) {
    const v = value.trim()
    const m = /^(\d{4})(\d{2})(\d{2})(?:T(\d{2})(\d{2})(\d{2})?(Z)?)?$/.exec(v)
    if (!m)
        return null
    const y = +m[1], mo = +m[2] - 1, d = +m[3]
    if (m[4] === undefined || (params && params.VALUE === "DATE"))
        return { date: new Date(y, mo, d), allDay: true }
    const h = +m[4], mi = +m[5], s = m[6] ? +m[6] : 0
    if (m[7])
        return { date: new Date(Date.UTC(y, mo, d, h, mi, s)), allDay: false, utc: true }
    const tzid = params && params.TZID ? params.TZID.trim() : ""
    if (tzid)
        return { wall: Date.UTC(y, mo, d, h, mi, s), tzid: tzid, allDay: false }
    return { date: new Date(y, mo, d, h, mi, s), allDay: false }
}

// A VTIMEZONE's DTSTART (always a wall time) -> wall ms
function parseWall(value) {
    const m = /^(\d{4})(\d{2})(\d{2})(?:T(\d{2})(\d{2})(\d{2})?)?/.exec(value.trim())
    return m ? Date.UTC(+m[1], +m[2] - 1, +m[3], +(m[4] || 0), +(m[5] || 0), +(m[6] || 0)) : NaN
}

function parseDuration(v) {
    const m = /^([+-])?P(?:(\d+)W)?(?:(\d+)D)?(?:T(?:(\d+)H)?(?:(\d+)M)?(?:(\d+)S)?)?$/.exec(v.trim())
    if (!m)
        return 0
    const ms = ((+m[2] || 0) * 7 * 86400 + (+m[3] || 0) * 86400 + (+m[4] || 0) * 3600 + (+m[5] || 0) * 60 + (+m[6] || 0)) * 1000
    return m[1] === "-" ? -ms : ms
}

function parseRule(v) {
    const rule = {}
    for (const part of v.split(";")) {
        const [k, val] = part.split("=")
        if (k && val !== undefined)
            rule[k.toUpperCase()] = val
    }
    const out = { freq: (rule.FREQ || "").toUpperCase(), interval: Math.min(10000, Math.max(1, Math.floor(+rule.INTERVAL) || 1)) }
    if (rule.COUNT && +rule.COUNT >= 0)
        out.count = Math.floor(+rule.COUNT)
    if (rule.UNTIL) {
        // A date alone is that whole day. A floating UNTIL is read again in
        // the event's zone once the file is read (parse()).
        const u = parseDate(rule.UNTIL)
        if (u) {
            out.untilRead = u
            out.until = u.allDay ? new Date(u.date.getFullYear(), u.date.getMonth(), u.date.getDate(), 23, 59, 59) : u.date
        }
    }
    if (rule.BYDAY)
        out.byDay = rule.BYDAY.split(",").slice(0, MAX_LIST).map(s => {
            const mm = /^([+-]?\d+)?(SU|MO|TU|WE|TH|FR|SA)$/.exec(s.trim())
            return mm && Math.abs(+(mm[1] || 0)) <= 5 ? { n: mm[1] ? +mm[1] : 0, day: DAYS[mm[2]] } : null
        }).filter((x, i, all) => x && all.findIndex(y => y && y.n === x.n && y.day === x.day) === i)
    if (rule.BYMONTHDAY)
        out.byMonthDay = rule.BYMONTHDAY.split(",").slice(0, MAX_LIST).map(Number)
                         .filter((n, i, all) => n >= 1 && n <= 31 && all.indexOf(n) === i)
    const wkst = (rule.WKST || "").trim().toUpperCase()
    out.wkst = DAYS.hasOwnProperty(wkst) ? DAYS[wkst] : DAYS.MO
    if (rule.BYMONTH) // read for a VTIMEZONE's switch rule
        out.byMonth = rule.BYMONTH.split(",").slice(0, 12).map(Number)
                      .filter((n, i, all) => n >= 1 && n <= 12 && all.indexOf(n) === i)
    return out
}

// "NAME;P=v;Q=\"a:b\":value" -> { name, params, value }, or null. A colon
// or a semicolon inside a quoted parameter (a TZID like "(UTC+01:00)
// Amsterdam") does not end it. A date's value never holds a colon, so for
// the date properties the last colon ends the parameters: a TZID written
// with its colon bare ("TZID=tzone://Microsoft/Utc:2026...") still reads.
const DATE_PROPERTY = /^(DTSTART|DTEND|DUE|EXDATE|RDATE|RECURRENCE-ID)[;:]/i
function property(line) {
    const last = DATE_PROPERTY.test(line)
    let colon = -1, quoted = false
    for (let i = 0; i < line.length; ++i) {
        const c = line.charCodeAt(i)
        if (c === 34) // "
            quoted = !quoted
        else if (c === 58 && !quoted) { // :
            colon = i
            if (!last)
                break
        }
    }
    if (colon < 0)
        return null
    const head = []
    let part = "", inQuotes = false
    for (const ch of line.slice(0, colon)) {
        if (ch === "\"")
            inQuotes = !inQuotes
        if (ch === ";" && !inQuotes) {
            head.push(part)
            part = ""
        } else {
            part += ch
        }
    }
    head.push(part)
    const params = {}
    for (const p of head.slice(1)) {
        const eq = p.indexOf("=")
        if (eq > 0)
            params[p.slice(0, eq).toUpperCase()] = p.slice(eq + 1).replace(/^"|"$/g, "")
    }
    return { name: head[0].toUpperCase(), params: params, value: line.slice(colon + 1) }
}

function parse(text, zone) {
    if (typeof text !== "string" || text.length > MAX_TEXT)
        return []
    // Unfold: a line starting with a space or tab continues the previous one.
    const lines = text.replace(/\r\n?/g, "\n").replace(/\n[ \t]/g, "").split("\n")
    const read = []      // events as written; their times are read at the end,
                         // when every VTIMEZONE (before or after them) is known
    const vzones = {}    // VTIMEZONE: TZID -> [{ start, from, to, rule }]
    let vcount = 0
    let ev = null, depth = 0, tz = null, obs = null
    for (const line of lines) {
        if (line.length > MAX_LINE)
            continue
        if (ev) {
            if (line === "END:VEVENT") {
                if (ev.dtstart)
                    read.push(ev)
                ev = null
                continue
            }
            // A component inside the event (VALARM): its DESCRIPTION is the
            // alarm's, not the event's.
            if (/^BEGIN:/i.test(line)) { ++depth; continue }
            if (/^END:/i.test(line)) { if (depth > 0) --depth; continue }
            if (depth > 0)
                continue
            const p = property(line)
            if (!p)
                continue
            const value = p.value, params = p.params
            switch (p.name) {
            case "UID": ev.uid = value; break
            case "SUMMARY": ev.summary = unescapeText(value); break
            case "LOCATION": ev.location = unescapeText(value); break
            case "DESCRIPTION": ev.description = unescapeText(value); break
            case "URL": ev.url = value; break
            // Where the services put the meeting itself.
            case "X-GOOGLE-CONFERENCE":
            case "X-MICROSOFT-SKYPETEAMSMEETINGURL":
            case "X-MICROSOFT-ONLINEMEETINGEXTERNALLINK":
                ev.conference = value
                break
            case "CONFERENCE": ev.conference = ev.conference || value; break
            case "DTSTART": {
                const d = parseDate(value, params)
                if (d) ev.dtstart = d
                break
            }
            case "DTEND": {
                const d = parseDate(value, params)
                if (d) ev.dtend = d
                break
            }
            case "DURATION": ev.duration = parseDuration(value); break
            case "RRULE": ev.rrule = parseRule(value); break
            case "EXDATE":
                for (const v of value.split(",")) {
                    if (ev.exdatesRead.length >= 50 * MAX_LIST)
                        break
                    const d = parseDate(v, params)
                    if (d) ev.exdatesRead.push(d)
                }
                break
            case "RECURRENCE-ID": {
                const d = parseDate(value, params)
                if (d) ev.recurrenceRead = d
                break
            }
            case "STATUS": ev.cancelled = value.toUpperCase() === "CANCELLED"; break
            }
            continue
        }
        if (tz) {
            if (line === "END:VTIMEZONE") {
                if (tz.id && tz.list.length && vcount < MAX_ZONES && !vzones.hasOwnProperty(tz.id)) {
                    vzones[tz.id] = tz.list
                    ++vcount
                }
                tz = null
                continue
            }
            if (line === "BEGIN:STANDARD" || line === "BEGIN:DAYLIGHT") {
                obs = { start: NaN, from: NaN, to: NaN, rule: null }
                continue
            }
            if (line === "END:STANDARD" || line === "END:DAYLIGHT") {
                if (obs && usableOffset(obs.to) && tz.list.length < 32)
                    tz.list.push(obs)
                obs = null
                continue
            }
            const p = property(line)
            if (!p)
                continue
            if (!obs) {
                if (p.name === "TZID")
                    tz.id = p.value.trim()
                continue
            }
            switch (p.name) {
            case "DTSTART": obs.start = parseWall(p.value); break
            case "TZOFFSETFROM": obs.from = parseOffset(p.value); break
            case "TZOFFSETTO": obs.to = parseOffset(p.value); break
            case "RRULE": obs.rule = parseRule(p.value); break
            }
            continue
        }
        if (line === "BEGIN:VEVENT") {
            if (read.length >= MAX_EVENTS)
                break
            ev = { summary: "", location: "", description: "", url: "", conference: "", exdatesRead: [] }
            depth = 0
            continue
        }
        if (line === "BEGIN:VTIMEZONE") {
            tz = { id: "", list: [] }
            obs = null
        }
    }

    // The zones the events name, each worked out once.
    const zones = {}
    let zoneCount = 0
    const zoneOf = tzid => {
        if (zones.hasOwnProperty(tzid))
            return zones[tzid]
        let z = null
        if (zoneCount < MAX_ZONES) {
            if (typeof zone === "function")
                z = askedZone(tzid, zone)
            if (!z && vzones.hasOwnProperty(tzid))
                z = offsetZone(vtimezone(vzones[tzid]))
        }
        if (!z) {
            warn("Calendar: time zone \"" + tzid.slice(0, 80) + "\" is unknown - its times are read as local time")
            z = LOCAL
        }
        ++zoneCount
        zones[tzid] = z
        return z
    }
    const zoneFor = d => d.tzid ? zoneOf(d.tzid) : d.utc ? UTC : LOCAL
    const instant = d => d.tzid ? new Date(zoneOf(d.tzid).toReal(d.wall)) : d.date

    const events = []
    for (const r of read) {
        const start = instant(r.dtstart)
        if (isNaN(start.getTime()))
            continue
        const ev = {
            uid: r.uid, summary: r.summary, location: r.location, description: r.description,
            url: r.url, conference: r.conference, allDay: r.dtstart.allDay, start: start,
            zone: zoneFor(r.dtstart), exdates: r.exdatesRead.map(d => instant(d).getTime())
        }
        // A date alone on a timed event: that whole day, on the event's own
        // wall clock ("y-m-d", months from 0).
        if (!r.dtstart.allDay) {
            const days = r.exdatesRead.filter(d => d.allDay).map(d => dayKey(d.date.getFullYear(), d.date.getMonth(), d.date.getDate()))
            if (days.length)
                ev.exdays = days
        }
        if (r.cancelled)
            ev.cancelled = true
        if (r.recurrenceRead)
            ev.recurrenceId = instant(r.recurrenceRead).getTime()
        if (r.rrule) {
            ev.rrule = r.rrule
            const u = r.rrule.untilRead
            // A floating UNTIL is a wall time in the event's zone.
            if (u && !u.utc && ev.zone !== LOCAL) {
                const day = u.date
                const wall = u.allDay ? Date.UTC(day.getFullYear(), day.getMonth(), day.getDate(), 23, 59, 59)
                                      : Date.UTC(day.getFullYear(), day.getMonth(), day.getDate(),
                                                 day.getHours(), day.getMinutes(), day.getSeconds())
                ev.rrule.until = new Date(ev.zone.toReal(wall))
            }
            delete ev.rrule.untilRead
        }
        let end = r.dtend ? instant(r.dtend) : null
        if (!end || isNaN(end.getTime()) || end < start)
            end = r.duration ? new Date(start.getTime() + r.duration)
                             : ev.allDay ? new Date(start.getFullYear(), start.getMonth(), start.getDate() + 1)
                                         : start
        ev.end = end
        events.push(ev)
    }
    return events
}

function dayKey(y, m, d) {
    return y + "-" + m + "-" + d
}

// Is start `s` (a real instant) on one of the days a timed event's
// date-only EXDATEs take out?
function excludedDay(ev, s) {
    if (!ev.exdays)
        return false
    const w = new Date((ev.zone || LOCAL).toWall(s.getTime()))
    return ev.exdays.indexOf(dayKey(w.getUTCFullYear(), w.getUTCMonth(), w.getUTCDate())) >= 0
}

function sameDay(a, b) {
    return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate()
}

// The starts of a repeating event, up to `to`: at most 5000 steps, fewer
// when `budget.left` runs out (one budget for all the events of one
// occurrences() call). Worked out on the event's own wall clock (ev.zone).
// Where the occurrences can be counted without stepping - a daily or a
// weekly rule, a monthly one on one day of the month, a yearly one - the
// rule begins just before `from`: one that started years ago reaches today
// in a few steps instead of running out of them on the way, and with a
// COUNT it counts what it jumped over.
function starts(ev, to, budget, from) {
    const r = ev.rrule
    const zone = ev.zone || LOCAL
    const first = ev.start
    const fw = new Date(zone.toWall(first.getTime())) // the first start, on the wall
    const out = []
    const limit = r.until && r.until < to ? r.until : to
    const wallFrom = from ? new Date(zone.toWall(from.getTime())) : null
    let counted = 0
    const past = w => zone.toReal(w.getTime()) > limit.getTime()
    const keep = w => {
        const d = new Date(zone.toReal(w.getTime()))
        if (d < first || d > limit)
            return d <= limit
        if (r.count !== undefined && counted >= r.count)
            return false
        ++counted
        out.push(d)
        return true
    }
    const at = (y, m, day) => new Date(Date.UTC(y, m, day, fw.getUTCHours(), fw.getUTCMinutes(), fw.getUTCSeconds()))
    // Whole periods to jump from `start`: one fewer than fit before `from`.
    const jump = (start, period) => {
        if (!wallFrom)
            return 0
        const n = Math.floor((wallFrom - start) / period / r.interval) - 1
        return n > 0 ? n : 0
    }
    let guard = 0
    const step = () => guard++ < 5000 && (!budget || budget.left-- > 0)
    if (r.freq === "DAILY") {
        const k = jump(fw, DAY)
        if (r.count !== undefined) {
            if (k >= r.count)
                return out
            counted = k
        }
        for (let w = at(fw.getUTCFullYear(), fw.getUTCMonth(), fw.getUTCDate() + k * r.interval); !past(w) && step();
             w = at(w.getUTCFullYear(), w.getUTCMonth(), w.getUTCDate() + r.interval))
            if (!keep(w)) break
    } else if (r.freq === "WEEKLY") {
        const wkst = r.wkst !== undefined ? r.wkst : DAYS.MO
        const mon = d => (d - wkst + 7) % 7 // days since the week began (WKST, Monday unless said)
        const days = (r.byDay && r.byDay.length ? r.byDay.map(b => b.day) : [fw.getUTCDay()])
            .filter((d, i, all) => all.indexOf(d) === i).sort((a, b) => mon(a) - mon(b))
        const week0 = at(fw.getUTCFullYear(), fw.getUTCMonth(), fw.getUTCDate() - mon(fw.getUTCDay()))
        const weeks = jump(week0, 7 * DAY)
        if (weeks > 0 && r.count !== undefined) {
            // The first week has its days from the first start on, each later one all of them.
            const consumed = days.filter(d => mon(d) >= mon(fw.getUTCDay())).length + (weeks - 1) * days.length
            if (consumed >= r.count)
                return out
            counted = consumed
        }
        let weekStart = at(week0.getUTCFullYear(), week0.getUTCMonth(), week0.getUTCDate() + 7 * r.interval * weeks)
        outer:
        while (!past(weekStart) && step()) {
            for (const wd of days) {
                const w = at(weekStart.getUTCFullYear(), weekStart.getUTCMonth(), weekStart.getUTCDate() + mon(wd))
                if (w < fw)
                    continue
                if (!keep(w))
                    break outer
            }
            weekStart = at(weekStart.getUTCFullYear(), weekStart.getUTCMonth(), weekStart.getUTCDate() + 7 * r.interval)
        }
    } else if (r.freq === "MONTHLY") {
        // One start a month on the first start's day can be counted (the
        // 29th - 31st skip short months, BYDAY lists vary: those cannot).
        const plain = !(r.byDay && r.byDay.length) && !r.byMonthDay && fw.getUTCDate() <= 28
        const months = wallFrom && (r.count === undefined || plain)
            ? (wallFrom.getUTCFullYear() - fw.getUTCFullYear()) * 12 + wallFrom.getUTCMonth() - fw.getUTCMonth() : 0
        const startAt = months > r.interval ? (Math.floor(months / r.interval) - 1) * r.interval : 0
        if (r.count !== undefined && startAt > 0) {
            if (startAt / r.interval >= r.count)
                return out
            counted = startAt / r.interval
        }
        for (let i = startAt; step(); i += r.interval) {
            const monthStart = at(fw.getUTCFullYear(), fw.getUTCMonth() + i, 1)
            if (past(monthStart))
                break
            const y = monthStart.getUTCFullYear(), m = monthStart.getUTCMonth()
            let days = []
            if (r.byDay && r.byDay.length) {
                const last = new Date(Date.UTC(y, m + 1, 0)).getUTCDate()
                for (const b of r.byDay) {
                    const all = []
                    for (let d = 1; d <= last; ++d)
                        if (new Date(Date.UTC(y, m, d)).getUTCDay() === b.day)
                            all.push(d)
                    if (b.n > 0 && all[b.n - 1]) days.push(all[b.n - 1])
                    else if (b.n < 0 && all[all.length + b.n]) days.push(all[all.length + b.n])
                    else if (b.n === 0) days = days.concat(all)
                }
            } else {
                days = r.byMonthDay ? r.byMonthDay.slice() : [fw.getUTCDate()]
            }
            if (budget)
                budget.left -= days.length // each day of the month tried is a step too
            let stop = false
            for (const d of days.sort((a, b) => a - b)) {
                const w = at(y, m, d)
                if (w.getUTCMonth() !== m)
                    continue // the 31st in a short month
                if (!keep(w)) { stop = true; break }
            }
            if (stop)
                break
        }
    } else if (r.freq === "YEARLY") {
        const plain = !(fw.getUTCMonth() === 1 && fw.getUTCDate() === 29) // 29 February skips years
        const years = wallFrom && (r.count === undefined || plain) ? wallFrom.getUTCFullYear() - fw.getUTCFullYear() : 0
        const startYear = years > r.interval ? (Math.floor(years / r.interval) - 1) * r.interval : 0
        if (r.count !== undefined && startYear > 0) {
            if (startYear / r.interval >= r.count)
                return out
            counted = startYear / r.interval
        }
        for (let i = startYear; step(); i += r.interval) {
            const w = at(fw.getUTCFullYear() + i, fw.getUTCMonth(), fw.getUTCDate())
            if (past(w))
                break
            if (w.getUTCMonth() !== fw.getUTCMonth())
                continue // 29 February
            if (!keep(w))
                break
        }
    } else {
        out.push(first)
    }
    return out
}

function occurrences(events, from, to) {
    const result = []
    const budget = { left: MAX_STEPS }
    // Moved or changed single occurrences, by uid and original start.
    const overrides = {}
    for (const ev of events)
        if (ev.recurrenceId !== undefined && ev.uid)
            overrides[ev.uid + "@" + ev.recurrenceId] = true
    for (const ev of events) {
        if (ev.cancelled)
            continue
        const length = Math.max(0, ev.end.getTime() - ev.start.getTime())
        const list = ev.rrule && ev.recurrenceId === undefined ? starts(ev, to, budget, from) : [ev.start]
        for (const s of list) {
            if (ev.rrule && ev.recurrenceId === undefined) {
                if (ev.exdates.indexOf(s.getTime()) >= 0 || excludedDay(ev, s) || overrides[ev.uid + "@" + s.getTime()])
                    continue
            }
            const e = new Date(s.getTime() + length)
            // Touching the range (an all-day event ends at the next midnight).
            if (e > from && s < to || (length === 0 && s >= from && s < to))
                result.push({ summary: ev.summary, location: ev.location, start: s, end: e, allDay: ev.allDay,
                              description: ev.description || "", url: ev.url || "", conference: ev.conference || "" })
        }
    }
    result.sort((a, b) => (b.allDay - a.allDay) || (a.start - b.start) || a.summary.localeCompare(b.summary))
    return result
}

// The address to join an online meeting: the event's conference field
// first, then its URL, location and description - the first link to Teams,
// Zoom, Google Meet or Webex. "" when there is none.
const JOIN = /https:\/\/(?:teams\.microsoft\.com\/l\/meetup-join\/|teams\.live\.com\/meet\/|[\w.-]*zoom\.us\/(?:j|my|w)\/|meet\.google\.com\/[a-z]|[\w.-]*webex\.com\/)[^\s<>"')\]]*/i
function joinLink(o) {
    for (const text of [o.conference, o.url, o.location, o.description]) {
        const m = JOIN.exec(String(text || ""))
        if (m)
            return m[0].replace(/[.,;]+$/, "")
    }
    return ""
}
