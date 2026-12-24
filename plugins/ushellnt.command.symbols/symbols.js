// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Characters keyboards lack, found by name in the palette. Plain functions
// (no Qt), so the test runs them in a bare QJSEngine.
//
// find(query, language) -> up to 6 { id, character, name, shown }. Every
// typed word must start a word of one entry's names or search words, and one
// word alone must be a whole one that says enough (TOO_COMMON): the palette
// puts an answer above most apps, and "sto" is the start of Store before it
// is that of the Polish degree.
.pragma library

var LANGUAGES = ["en", "pl", "de", "da", "ru"]
var MAX_RESULTS = 6

// [character, names in the order of LANGUAGES, more search words, what to
// show instead of a character that cannot be seen]. Words that start like
// an app's name are left out on purpose.
var SYMBOLS = [
    ["\u2013", ["en dash", "półpauza", "Halbgeviertstrich", "kort tankestreg", "короткое тире"],
     "myślnik gedankenstrich"],
    ["\u2014", ["em dash", "myślnik (pauza)", "Geviertstrich", "lang tankestreg", "длинное тире"],
     "gedankenstrich"],
    ["\u00A0", ["non-breaking space", "twarda spacja", "geschütztes Leerzeichen", "hårdt mellemrum", "неразрывный пробел"],
     "nbsp niełamliwa", "[ ]"],
    ["\u2009", ["thin space", "wąska spacja", "schmales Leerzeichen", "smalt mellemrum", "тонкая шпация"],
     "cienka пробел", "[ ]"],
    ["\u2011", ["non-breaking hyphen", "twardy łącznik", "geschützter Bindestrich", "hård bindestreg", "неразрывный дефис"],
     "dywiz niełamliwy"],
    ["\u201E", ["low double quote", "cudzysłów otwierający dolny", "Anführungszeichen unten", "nederste anførselstegn", "нижние кавычки лапки"],
     "quotation mark polish german polski niemiecki deutsch"],
    ["\u201C", ["left double quote", "cudzysłów górny lewy", "Anführungszeichen oben", "venstre dobbelt anførselstegn", "левые двойные кавычки"],
     "quotation mark english angielski german schließend"],
    ["\u201D", ["right double quote", "cudzysłów zamykający górny", "englisches Schlusszeichen", "højre dobbelt anførselstegn", "правые двойные кавычки"],
     "quotation mark english angielski polish polski anführungszeichen"],
    ["\u2018", ["left single quote", "pojedynczy cudzysłów lewy", "einfaches Anführungszeichen links", "venstre enkelt anførselstegn", "левая одинарная кавычка"],
     "quotation mark english"],
    ["\u2019", ["right single quote", "apostrof", "Apostroph", "apostrof", "апостроф"],
     "quotation mark single pojedynczy cudzysłów einfaches anführungszeichen enkelt anførselstegn одинарная кавычка"],
    ["\u201A", ["low single quote", "pojedynczy cudzysłów dolny", "einfaches Anführungszeichen unten", "nederste enkelt anførselstegn", "нижняя одинарная кавычка"],
     "quotation mark german polish"],
    ["\u00AB", ["left angle quote", "cudzysłów ostrokątny lewy", "Guillemet links", "venstre gåseøjne", "левая кавычка ёлочка"],
     "quotation mark french danish guillemet francuski französisch anführungszeichen anførselstegn кавычки елочки"],
    ["\u00BB", ["right angle quote", "cudzysłów ostrokątny prawy", "Guillemet rechts", "højre gåseøjne", "правая кавычка ёлочка"],
     "quotation mark french danish guillemet francuski französisch anführungszeichen anførselstegn кавычки елочки"],
    ["\u2026", ["ellipsis", "wielokropek", "Auslassungspunkte", "udeladelsesprikker", "многоточие"],
     "three dots trzy kropki drei punkte tre prikker"],
    ["\u2022", ["bullet", "punktor", "Aufzählungszeichen", "punkttegn", "маркер списка"],
     "kropka listy"],
    ["\u00B7", ["middle dot", "kropka środkowa", "Mittelpunkt", "midterprik", "средняя точка"],
     "interpunct"],
    ["\u00A7", ["section sign", "paragraf", "Paragraphenzeichen", "paragraftegn", "знак параграфа"],
     ""],
    ["\u00B6", ["paragraph sign", "znak akapitu", "Absatzzeichen", "afsnitstegn", "знак абзаца"],
     "pilcrow"],
    ["\u2020", ["dagger", "krzyżyk (obelisk)", "Kreuzzeichen", "korstegn", "крестик даггер"],
     "sztylet"],
    ["\u2021", ["double dagger", "podwójny krzyżyk", "Doppelkreuzzeichen", "dobbelt korstegn", "двойной крестик"],
     ""],
    ["\u00B0", ["degree", "stopień", "Grad", "grad", "градус"],
     "stopnie"],
    ["\u2032", ["prime", "prim (minuta)", "Prime (Minutenzeichen)", "mærke (minuttegn)", "штрих"],
     "foot stopa"],
    ["\u2033", ["double prime", "bis (sekunda)", "Doppelprime (Sekundenzeichen)", "dobbeltmærke (sekundtegn)", "двойной штрих"],
     "inch"],
    ["\u2030", ["per mille", "promil", "Promille", "promille", "промилле"],
     ""],
    ["\u00A9", ["copyright sign", "znak praw autorskich", "Urheberrechtszeichen", "ophavsretstegn", "знак авторского права"],
     "copyright копирайт"],
    ["\u00AE", ["registered sign", "znak zastrzeżony", "eingetragene Marke", "registreret varemærke", "зарегистрированный знак"],
     ""],
    ["\u2122", ["trademark sign", "znak towarowy", "unregistrierte Marke", "varemærketegn", "товарный знак"],
     "trade mark"],
    ["\u2192", ["right arrow", "strzałka w prawo", "Pfeil nach rechts", "pil til højre", "стрелка вправо"],
     ""],
    ["\u2190", ["left arrow", "strzałka w lewo", "Pfeil nach links", "pil til venstre", "стрелка влево"],
     ""],
    ["\u2191", ["up arrow", "strzałka w górę", "Pfeil nach oben", "pil op", "стрелка вверх"],
     ""],
    ["\u2193", ["down arrow", "strzałka w dół", "Pfeil nach unten", "pil ned", "стрелка вниз"],
     ""],
    ["\u2194", ["left right arrow", "strzałka w obie strony", "Doppelpfeil waagerecht", "dobbeltpil", "двусторонняя стрелка"],
     "arrow strzałka pfeil pil"],
    ["\u21D2", ["double right arrow", "podwójna strzałka (wynika)", "Folgepfeil (Doppelstrich)", "dobbeltstreget pil (medfører)", "двойная стрелка (следует)"],
     "implies arrow strzałka pfeil pil"],
    ["\u00B1", ["plus-minus", "plus minus", "Plusminus", "plusminus", "плюс-минус"],
     ""],
    ["\u00D7", ["multiplication sign", "znak mnożenia", "Malzeichen", "gangetegn", "знак умножения"],
     "times razy mal gange"],
    ["\u00F7", ["division sign", "znak dzielenia", "Geteiltzeichen", "divisionstegn", "знак деления"],
     "divide"],
    ["\u2212", ["minus sign", "znak minus", "Minuszeichen", "minustegn", "знак минус"],
     ""],
    ["\u2260", ["not equal", "nie równa się", "ungleich", "ikke lig med", "не равно"],
     "różne"],
    ["\u2248", ["approximately equal", "w przybliżeniu równe", "ungefähr gleich", "cirka lig med", "приблизительно равно"],
     "almost około"],
    ["\u2264", ["less than or equal", "mniejsze lub równe", "kleiner oder gleich", "mindre end eller lig med", "меньше или равно"],
     ""],
    ["\u2265", ["greater than or equal", "większe lub równe", "größer oder gleich", "større end eller lig med", "больше или равно"],
     ""],
    ["\u221E", ["infinity", "nieskończoność", "Unendlich", "uendelig", "бесконечность"],
     ""],
    ["\u221A", ["square root", "pierwiastek kwadratowy", "Quadratwurzel", "kvadratrod", "квадратный корень"],
     ""],
    ["\u2211", ["summation", "znak sumy", "Summenzeichen", "sumtegn", "знак суммы"],
     "sum sigma suma"],
    ["\u00B5", ["micro sign", "mikro", "Mikrozeichen", "mikrotegn", "приставка микро"],
     "mju"],
    ["\u03A9", ["ohm", "om (opór)", "Ohm", "ohm", "ом"],
     "omega омега"],
    ["\u03C0", ["greek pi", "liczba pi", "Kreiszahl Pi", "tallet pi", "число пи"],
     ""],
    ["\u0394", ["greek delta", "delta", "Delta", "delta", "дельта"],
     ""],
    ["\u00B2", ["superscript two", "do kwadratu (indeks górny 2)", "hoch zwei", "hævet 2-tal", "верхний индекс два"],
     "2 squared squaremeter"],
    ["\u00B3", ["superscript three", "do sześcianu (indeks górny 3)", "hoch drei", "hævet 3-tal", "верхний индекс три"],
     "3 cubed"],
    ["\u00BD", ["one half", "jedna druga", "ein Halb", "en halv", "одна вторая"],
     "fraction ułamek połowa bruch brøk дробь половина"],
    ["\u00BC", ["one quarter", "jedna czwarta", "ein Viertel", "en fjerdedel", "одна четвертая"],
     "fraction ułamek ćwierć bruch brøk дробь четверть"],
    ["\u00BE", ["three quarters", "trzy czwarte", "drei Viertel", "tre fjerdedele", "три четверти"],
     "fraction ułamek bruch brøk дробь"],
    ["\u20AC", ["euro", "znak euro", "Eurozeichen", "eurotegn", "евро"],
     ""],
    ["\u00A3", ["pound sterling", "funt szterling", "Pfund Sterling", "britiske pund", "фунт стерлингов"],
     ""],
    ["\u00A5", ["yen", "jen", "Yen", "yen", "иена"],
     "yuan"],
    ["\u2713", ["check mark", "ptaszek (zaznaczenie)", "Häkchen", "flueben", "галочка"],
     "tick"],
    ["\u2717", ["cross mark", "krzyżyk (błąd)", "Kreuzchen", "kryds", "крестик ошибки"],
     "ballot"]
]

// Whole words that name no character by themselves.
var TOO_COMMON = ("sign mark check cross double single left right low down one two three not than less "
                  + "english german polish french danish angielski niemiecki polski francuski deutsch "
                  + "znak nie lub lewo prawo lewy prawy nach oben unten oder ein drei til ned lig med "
                  + "знак или вверх вниз").split(" ")

// Without marks, so "myslnik" finds the Polish word with them.
var PLAIN = {
    "ą": "a", "ć": "c", "ę": "e", "ł": "l", "ń": "n", "ó": "o", "ś": "s", "ź": "z", "ż": "z",
    "ä": "a", "ö": "o", "ü": "u", "ß": "ss", "æ": "ae", "ø": "o", "å": "a", "ё": "е"
}

function fold(text) {
    return text.toLowerCase().replace(/[ąćęłńóśźżäöüßæøåё]/g, c => PLAIN[c])
}

var indexed = null

// The words of each entry, worked out once.
function index() {
    if (!indexed)
        indexed = SYMBOLS.map(s => fold(s[1].join(" ") + " " + s[2]).split(/[\s()\-]+/).filter(w => w !== ""))
    return indexed
}

function find(query, language) {
    const text = fold(String(query).trim())
    // Three letters at least: less would answer to almost anything.
    if (text.length > 60 || text.replace(/[^a-zа-я]/g, "").length < 3)
        return []
    const typed = text.split(/[\s\-]+/).filter(w => w !== "")
    if (typed.length === 1 && TOO_COMMON.indexOf(typed[0]) >= 0)
        return []
    const words = index()
    const exact = []
    const begun = []
    for (let i = 0; i < SYMBOLS.length; ++i) {
        const own = words[i]
        if (typed.every(t => own.indexOf(t) >= 0))
            exact.push(SYMBOLS[i])
        else if (typed.length > 1 && typed.every(t => own.some(w => w.indexOf(t) === 0)))
            begun.push(SYMBOLS[i])
    }
    const at = Math.max(0, LANGUAGES.indexOf(language))
    return exact.concat(begun).slice(0, MAX_RESULTS).map(s => ({
        id: "symbol:" + s[1][0].replace(/ /g, "-"),
        character: s[0],
        name: s[1][at],
        shown: s[3] || s[0]
    }))
}

// Every entry, for the test.
function all() {
    return SYMBOLS
}
