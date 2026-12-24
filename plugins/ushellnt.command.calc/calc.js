// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The palette's calculator: arithmetic and unit conversion, parsed here by
// a small recursive-descent parser - never eval, never Function(), so what
// is typed can only ever be numbers. Plain functions of their arguments (no
// Qt), so tst_palette2 runs them in a bare QJSEngine too.
//
//   2 + 3 * 4        precedence: ^ (right), then unary minus, * / and
//   -(2 + 3)^2       modulo, then + -; × ÷ and x between numbers work too
//   7 % 3            % between two values is the remainder...
//   50%   200 * 15%  ...after a value with nothing to its right, percent
//   sqrt(2), pi, e   a few functions and constants
//   10 km in mi      a conversion: <number> <unit> in|to <unit>
//   72 f to c        temperatures (c, f, k)
//
// answer(text) -> { ok: true, value, text } or { ok: false, error }; it
// never throws. Text that is only a number, or not arithmetic at all, is
// { ok: false }: the palette shows nothing for it.
.pragma library

var MAX_LENGTH = 200

// Units by kind: factor to the kind's base unit (temperatures are special).
var UNITS = {
    length: { mm: 0.001, cm: 0.01, m: 1, km: 1000, "in": 0.0254, ft: 0.3048, yd: 0.9144, mi: 1609.344 },
    mass: { mg: 1e-6, g: 0.001, kg: 1, t: 1000, oz: 0.028349523125, lb: 0.45359237 },
    data: { b: 1, kb: 1e3, mb: 1e6, gb: 1e9, tb: 1e12, kib: 1024, mib: 1048576, gib: 1073741824, tib: 1099511627776 },
    time: { ms: 0.001, s: 1, min: 60, h: 3600, d: 86400, wk: 604800 },
    volume: { ml: 0.001, l: 1, gal: 3.785411784, qt: 0.946352946, cup: 0.2365882365 },
    speed: { "m/s": 1, "km/h": 1 / 3.6, mph: 0.44704, kn: 0.514444444 },
    temperature: { c: 1, f: 1, k: 1 }
}
var ALIASES = {
    meter: "m", meters: "m", metre: "m", metres: "m", kilometer: "km", kilometers: "km", kilometre: "km",
    mile: "mi", miles: "mi", inch: "in", inches: "in", foot: "ft", feet: "ft", yard: "yd", yards: "yd",
    gram: "g", grams: "g", kilogram: "kg", kilograms: "kg", kilo: "kg", kilos: "kg", pound: "lb", pounds: "lb",
    lbs: "lb", ounce: "oz", ounces: "oz", tonne: "t", tonnes: "t",
    byte: "b", bytes: "b", sec: "s", secs: "s", second: "s", seconds: "s", minute: "min", minutes: "min",
    mins: "min", hour: "h", hours: "h", hr: "h", day: "d", days: "d", week: "wk", weeks: "wk",
    liter: "l", liters: "l", litre: "l", litres: "l", gallon: "gal", gallons: "gal", cups: "cup",
    kmh: "km/h", kph: "km/h", knots: "kn", knot: "kn",
    "°c": "c", "°f": "f", celsius: "c", fahrenheit: "f", kelvin: "k"
}

function unitOf(word) {
    const w = String(word).toLowerCase()
    const name = own(ALIASES, w) || w
    for (const kind in UNITS)
        if (Object.prototype.hasOwnProperty.call(UNITS[kind], name))
            return { kind: kind, name: name }
    return null
}

function toBase(kind, name, v) {
    if (kind !== "temperature")
        return v * UNITS[kind][name]
    if (name === "c")
        return v + 273.15
    if (name === "f")
        return (v - 32) * 5 / 9 + 273.15
    return v // k
}
function fromBase(kind, name, v) {
    if (kind !== "temperature")
        return v / UNITS[kind][name]
    if (name === "c")
        return v - 273.15
    if (name === "f")
        return (v - 273.15) * 9 / 5 + 32
    return v
}

// Up to 12 significant digits, no trailing zeros, no exponent for ordinary
// sizes.
function format(v) {
    if (!isFinite(v))
        return null
    if (v === 0)
        return "0"
    const a = Math.abs(v)
    if (a >= 1e15 || a < 1e-9)
        return v.toPrecision(12).replace(/\.?0+e/, "e")
    let s = v.toPrecision(12)
    if (s.indexOf("e") >= 0)
        s = Number(s).toString()
    if (s.indexOf(".") >= 0)
        s = s.replace(/0+$/, "").replace(/\.$/, "")
    return s
}

// --- the tokens ---

function tokenize(text) {
    const out = []
    let i = 0
    while (i < text.length) {
        const c = text[i]
        if (c === " " || c === "\t") {
            ++i
            continue
        }
        const num = /^(\d+(\.\d*)?|\.\d+)([eE][+-]?\d+)?/.exec(text.slice(i))
        if (num) {
            out.push({ t: "num", v: Number(num[0]) })
            i += num[0].length
            continue
        }
        const word = /^[A-Za-zµ°π][A-Za-z°/]*/.exec(text.slice(i))
        if (word) {
            out.push({ t: "word", v: word[0].toLowerCase() })
            i += word[0].length
            continue
        }
        const op = { "+": "+", "-": "-", "−": "-", "*": "*", "×": "*", "/": "/", "÷": "/", "^": "^", "%": "%",
                     "(": "(", ")": ")", ",": "," }[c]
        if (!op)
            throw new Error("unexpected \"" + c + "\"")
        out.push({ t: op })
        ++i
    }
    return out
}

// --- the parser ---

var FUNCTIONS = {
    sqrt: Math.sqrt, abs: Math.abs, round: Math.round, floor: Math.floor, ceil: Math.ceil,
    ln: Math.log, log: Math.log10 ? Math.log10 : (x => Math.log(x) / Math.LN10),
    sin: Math.sin, cos: Math.cos, tan: Math.tan
}
var CONSTANTS = { pi: Math.PI, "π": Math.PI, e: Math.E }

// Own names only: "constructor", "toString" or "__proto__" typed are words
// like any other, never something an object inherits.
function own(table, name) {
    return Object.prototype.hasOwnProperty.call(table, name) ? table[name] : undefined
}

function Parser(tokens) {
    this.tokens = tokens
    this.pos = 0
    this.operators = 0 // how many operators or functions it met: a bare number is not a sum
}
Parser.prototype.peek = function () { return this.tokens[this.pos] }
Parser.prototype.next = function () { return this.tokens[this.pos++] }
Parser.prototype.expect = function (t) {
    const tok = this.next()
    if (!tok || tok.t !== t)
        throw new Error("expected \"" + t + "\"")
}
// sum := product (("+" | "-") product)*
Parser.prototype.sum = function () {
    let v = this.product()
    for (;;) {
        const tok = this.peek()
        if (tok && (tok.t === "+" || tok.t === "-")) {
            this.next()
            ++this.operators
            const r = this.product()
            v = tok.t === "+" ? v + r : v - r
        } else {
            return v
        }
    }
}
// product := unary (("*" | "/" | "x" | "%" value) unary)*
Parser.prototype.product = function () {
    let v = this.unary()
    for (;;) {
        const tok = this.peek()
        if (!tok)
            return v
        if (tok.t === "*" || tok.t === "/" || (tok.t === "word" && tok.v === "x" && this.startsValue(this.pos + 1))) {
            this.next()
            ++this.operators
            const r = this.unary()
            if (tok.t === "/" && r === 0)
                throw new Error("division by zero")
            v = tok.t === "/" ? v / r : v * r
        } else if (tok.t === "%" && this.startsValue(this.pos + 1)) {
            this.next()
            ++this.operators
            const r = this.unary()
            if (r === 0)
                throw new Error("division by zero")
            v = v % r
        } else {
            return v
        }
    }
}
Parser.prototype.startsValue = function (at) {
    const tok = this.tokens[at]
    // Not + or -: "50% + 10" is fifty percent plus ten, not a remainder.
    return !!tok && (tok.t === "num" || tok.t === "("
                     || (tok.t === "word" && (own(FUNCTIONS, tok.v) !== undefined || own(CONSTANTS, tok.v) !== undefined)))
}
// unary := ("-" | "+") unary | power
Parser.prototype.unary = function () {
    const tok = this.peek()
    if (tok && (tok.t === "-" || tok.t === "+")) {
        this.next() // a sign alone does not make "-5" a sum to work out
        const v = this.unary()
        return tok.t === "-" ? -v : v
    }
    return this.power()
}
// power := postfix ("^" unary)?   (right associative: 2^3^2 = 2^9)
Parser.prototype.power = function () {
    const base = this.postfix()
    const tok = this.peek()
    if (tok && tok.t === "^") {
        this.next()
        ++this.operators
        return Math.pow(base, this.unary())
    }
    return base
}
// postfix := atom "%"*   (percent: nothing that starts a value follows)
Parser.prototype.postfix = function () {
    let v = this.atom()
    while (this.peek() && this.peek().t === "%" && !this.startsValue(this.pos + 1)) {
        this.next()
        ++this.operators
        v = v / 100
    }
    return v
}
// atom := number | constant | function "(" sum ")" | "(" sum ")"
Parser.prototype.atom = function () {
    const tok = this.next()
    if (!tok)
        throw new Error("unexpected end")
    if (tok.t === "num")
        return tok.v
    if (tok.t === "(") {
        const v = this.sum()
        this.expect(")")
        return v
    }
    if (tok.t === "word") {
        const c = own(CONSTANTS, tok.v)
        if (c !== undefined)
            return c
        const f = own(FUNCTIONS, tok.v)
        if (f) {
            ++this.operators
            this.expect("(")
            const v = this.sum()
            this.expect(")")
            return f(v)
        }
    }
    throw new Error("unexpected " + (tok.t === "word" ? "\"" + tok.v + "\"" : tok.t))
}

function evaluate(text) {
    const p = new Parser(tokenize(text))
    const v = p.sum()
    if (p.pos !== p.tokens.length)
        throw new Error("unexpected " + (p.peek().t === "word" ? "\"" + p.peek().v + "\"" : p.peek().t))
    return { value: v, operators: p.operators }
}

// "<expression> <unit> in|to <unit>": the units, or null.
function conversion(text) {
    const m = /^(.+?)\s*([A-Za-zµ°][A-Za-z°/]*)\s+(?:in|to|as|=)\s+([A-Za-zµ°][A-Za-z°/]*)\s*$/i.exec(text)
    if (!m)
        return null
    const from = unitOf(m[2])
    const to = unitOf(m[3])
    if (!from || !to)
        return null
    return { amount: m[1], from: from, to: to }
}

function answer(input) {
    try {
        const text = String(input === undefined || input === null ? "" : input).trim().replace(/^=\s*/, "")
        if (!text || text.length > MAX_LENGTH)
            return { ok: false, error: "empty" }
        // A date is no sum: 2027-03-01 is not 2023 (ushellnt.command.dates
        // answers it).
        if (/(^|[^\d.])\d{4}-\d{2}-\d{2}(?![\d.])/.test(text))
            return { ok: false, error: "a date" }
        const conv = conversion(text)
        if (conv) {
            if (conv.from.kind !== conv.to.kind)
                return { ok: false, error: "cannot convert " + conv.from.kind + " to " + conv.to.kind }
            const amount = evaluate(conv.amount).value
            const v = fromBase(conv.to.kind, conv.to.name, toBase(conv.from.kind, conv.from.name, amount))
            const shown = format(v)
            if (shown === null)
                return { ok: false, error: "not a number" }
            return { ok: true, value: v, text: shown + " " + conv.to.name }
        }
        const r = evaluate(text)
        if (r.operators === 0)
            return { ok: false, error: "nothing to work out" }
        const shown = format(r.value)
        if (shown === null)
            return { ok: false, error: "not a number" }
        return { ok: true, value: r.value, text: shown }
    } catch (e) {
        return { ok: false, error: String(e && e.message ? e.message : e) }
    }
}
