// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Sums with dates. No Qt and no clock here: today comes from the caller, so
// tst_command_dates can fix it. All sums are on whole days counted from
// 1970-01-01, never on a local Date, so daylight saving cannot move a day.
//
//   2027-03-01 + 90 days    today + 6 weeks    today - 3 months
//   2027-03-01 - today      (days between, signed)
//   2027-03-01              (that date)
//
// answer(query, { y, m, d }) -> { ok: false } or { ok: true, kind: "date" |
// "days", y, m, d, week, weekday (1 = Monday), days }. For "date", days is
// counted from today; for "days", y m d are the first date typed.
.pragma library

var MAX_LENGTH = 80
var MAX_AMOUNT = 100000
var MIN_YEAR = 1900
var MAX_YEAR = 2200

var TODAY = "today|dziś|dzis|dzisiaj|heute|i dag|idag|сегодня"
var DATE = "\\d{4}-\\d{2}-\\d{2}|" + TODAY

// Spelled out: a guessed ending would answer half-typed words.
var UNITS = {
    day: "d day days dzień dzien dni dnia tag tage tagen dag dage день дня дней",
    week: "w week weeks tydzień tydzien tygodnie tygodni tygodnia woche wochen uge uger неделя неделю недели недель",
    month: "month months miesiąc miesiac miesiące miesiace miesięcy miesiecy miesiąca miesiaca "
         + "monat monate monaten monats måned måneder месяц месяца месяцев",
    year: "year years rok roku lata lat jahr jahre jahren jahres år год года лет"
}

var QUERY = new RegExp("^(" + DATE + ")(?:\\s*([+-])\\s*(?:(" + DATE + ")|(\\d+)\\s*([^\\d\\s+-]+)))?$")

function unitOf(word) {
    for (const unit in UNITS)
        if (UNITS[unit].split(" ").indexOf(word) >= 0)
            return unit
    return null
}

// Days since 1970-01-01 of a date in the Gregorian calendar, and back.
function daysFromCivil(y, m, d) {
    const yy = m <= 2 ? y - 1 : y
    const era = Math.floor(yy / 400)
    const yoe = yy - era * 400
    const doy = Math.floor((153 * (m > 2 ? m - 3 : m + 9) + 2) / 5) + d - 1
    const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy
    return era * 146097 + doe - 719468
}

function civilFromDays(days) {
    const z = days + 719468
    const era = Math.floor(z / 146097)
    const doe = z - era * 146097
    const yoe = Math.floor((doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365)
    const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100))
    const mp = Math.floor((5 * doy + 2) / 153)
    const m = mp < 10 ? mp + 3 : mp - 9
    return { y: yoe + era * 400 + (m <= 2 ? 1 : 0), m: m, d: doy - Math.floor((153 * mp + 2) / 5) + 1 }
}

function monthLength(y, m) {
    return daysFromCivil(m === 12 ? y + 1 : y, m === 12 ? 1 : m + 1, 1) - daysFromCivil(y, m, 1)
}

// The day number of a typed date, or null when there is no such date.
function dayOf(text, today) {
    const match = /^(\d{4})-(\d{2})-(\d{2})$/.exec(text)
    if (!match)
        return daysFromCivil(today.y, today.m, today.d)
    const y = Number(match[1])
    const m = Number(match[2])
    const d = Number(match[3])
    if (y < MIN_YEAR || y > MAX_YEAR || m < 1 || m > 12 || d < 1 || d > monthLength(y, m))
        return null
    return daysFromCivil(y, m, d)
}

// The same day of the target month, or its last day when it has none.
function addMonths(day, months) {
    const date = civilFromDays(day)
    const total = date.y * 12 + date.m - 1 + months
    const y = Math.floor(total / 12)
    const m = total - y * 12 + 1
    return daysFromCivil(y, m, Math.min(date.d, monthLength(y, m)))
}

// The fields of a result; ISO 8601: a week belongs to the year of its Thursday.
function result(kind, day, days) {
    const date = civilFromDays(day)
    if (date.y < MIN_YEAR || date.y > MAX_YEAR)
        return { ok: false }
    const weekday = ((day + 3) % 7 + 7) % 7 + 1 // 1970-01-01 was a Thursday
    const thursday = day - weekday + 4
    const week = Math.floor((thursday - daysFromCivil(civilFromDays(thursday).y, 1, 1)) / 7) + 1
    return { ok: true, kind: kind, y: date.y, m: date.m, d: date.d, week: week, weekday: weekday, days: days }
}

function answer(query, today) {
    const text = String(query).trim().toLowerCase()
    if (text.length > MAX_LENGTH)
        return { ok: false }
    const q = QUERY.exec(text)
    if (!q)
        return { ok: false }
    const first = dayOf(q[1], today)
    if (first === null)
        return { ok: false }
    const now = daysFromCivil(today.y, today.m, today.d)
    if (!q[2]) {
        // "today" alone: the clock says that.
        return /^\d/.test(q[1]) ? result("date", first, first - now) : { ok: false }
    }
    if (q[3]) {
        const second = dayOf(q[3], today)
        if (q[2] !== "-" || second === null)
            return { ok: false }
        return result("days", first, first - second)
    }
    const amount = Number(q[4])
    const unit = unitOf(q[5])
    if (!unit || amount > MAX_AMOUNT)
        return { ok: false }
    const n = q[2] === "-" ? -amount : amount
    const day = unit === "day" ? first + n
              : unit === "week" ? first + 7 * n
              : addMonths(first, unit === "year" ? 12 * n : n)
    return result("date", day, day - now)
}
