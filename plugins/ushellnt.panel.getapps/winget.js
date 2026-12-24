// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Reading winget's text output (it has no JSON for search or show).
.pragma library

// winget redraws a spinner and progress bars with carriage returns: keep
// what is left on each line at the end.
function lines(out) {
    return out.replace(/\r\n/g, "\n").split("\n").map(l => {
        const cr = l.lastIndexOf("\r")
        return (cr >= 0 ? l.slice(cr + 1) : l).replace(/\s+$/, "")
    })
}

// A table whose header is followed by a line of dashes; the header's words
// give the column starts, so it reads in any language.
function table(out) {
    const ls = lines(out)
    const dash = ls.findIndex(l => /^-{10,}$/.test(l.trim()))
    if (dash < 1)
        return []
    const header = ls[dash - 1]
    const starts = []
    for (let i = 0; i < header.length; ++i)
        if (header[i] !== " " && (i === 0 || header[i - 1] === " "))
            starts.push(i)
    const rows = []
    for (let k = dash + 1; k < ls.length; ++k) {
        const l = ls[k]
        if (l.trim() === "")
            break
        rows.push(starts.map((s, j) => l.slice(s, j + 1 < starts.length ? starts[j + 1] : undefined).trim()))
    }
    return rows
}

// `winget search`: { name, id, version } for each app. An id cut short
// with "…" cannot be installed by id and is left out.
function searchResults(out) {
    return table(out).filter(c => c.length >= 3 && c[1] && c[1].indexOf(" ") < 0 && c[1].indexOf("…") < 0)
        .map(c => ({ name: c[0].replace(/…$/, ""), id: c[1], version: c[2] }))
}

// `winget show`: "Found <name> [<id>]" then "Key: value" lines (keys are
// translated, so the English ones are read and the rest kept as text).
function details(out) {
    const d = { name: "", id: "", publisher: "", description: "", homepage: "", license: "", licenseUrl: "", version: "",
                moniker: "", tags: [], lines: [] }
    const ls = lines(out).filter(l => l.trim().length > 0)
    let key = ""
    for (const l of ls) {
        const found = /^\S.*\s\[([^\]]+)\]$/.exec(l)
        if (found && !d.id) {
            d.id = found[1]
            d.name = l.slice(l.indexOf(" ") + 1, l.lastIndexOf("[")).trim()
            continue
        }
        const kv = /^([A-Za-z][A-Za-z ]*):\s*(.*)$/.exec(l)
        if (kv && !/^\s/.test(l)) {
            key = kv[1].trim().toLowerCase()
            const v = kv[2].trim()
            if (key === "publisher") d.publisher = v
            else if (key === "description") d.description = v
            else if (key === "homepage") d.homepage = v
            else if (key === "license") d.license = v
            else if (key === "license url") d.licenseUrl = v
            else if (key === "version") d.version = v
            else if (key === "moniker") d.moniker = v
            else if (key === "tags" && v) d.tags.push(v.toLowerCase())
            d.lines.push(l)
        } else if (/^\s/.test(l) && key === "description") {
            d.description += (d.description ? " " : "") + l.trim() // a description over several lines
            d.lines.push(l)
        } else if (/^\s/.test(l) && key === "tags") {
            d.tags.push(l.trim().toLowerCase()) // one tag a line, indented under "Tags:"
            d.lines.push(l)
        } else {
            d.lines.push(l)
        }
    }
    return d
}

// Does the output ask for a source's terms? Only the user accepts them.
function asksForTerms(out) {
    return /source agreement|agreements? terms|Do you agree/i.test(out)
}

// A string for PowerShell, in single quotes.
function quote(s) {
    // PowerShell ends a '...' string at any single quote, the typographic
    // ones too (‘ ’ ‚ ‛): each is doubled, so what was typed in the search
    // field stays one argument and never runs as a command.
    return "'" + String(s).replace(/['‘’‚‛]/g, "$&$&") + "'"
}

// `winget list`: what is installed, by id (lower case) - { name, id,
// version, available }. "Available" is a column only when some app has an
// update; a last column that only names a source is the source.
function installed(out) {
    const map = {}
    for (const c of table(out)) {
        if (c.length < 3 || !c[1] || c[1].indexOf(" ") >= 0 || c[1].indexOf("…") >= 0)
            continue
        let available = c.length >= 4 ? c[3] : ""
        if (available === "winget" || available === "msstore")
            available = ""
        map[c[1].toLowerCase()] = { name: c[0].replace(/…$/, ""), id: c[1], version: c[2], available: available }
    }
    return map
}

// Categories, from the tags winget's manifests carry (`winget show`), else
// from words in the app's name and id. A local table: nothing is looked up
// anywhere. The order is the order shown.
const categories = ["browsers", "communication", "development", "games", "graphics", "media", "office", "security", "utilities"]

const keywords = {
    browsers: ["browser", "web-browser", "webbrowser", "chromium", "firefox", "gecko"],
    communication: ["chat", "messaging", "messenger", "email", "e-mail", "mail", "communication", "voip", "video-call",
                    "videoconferencing", "meeting", "conference", "social", "irc"],
    development: ["development", "developer", "developer-tools", "programming", "ide", "code", "git", "compiler", "sdk",
                  "terminal", "python", "nodejs", "node", "java", "jdk", "devops", "database", "container", "docker",
                  "debugger", "text-editor", "editor", "powershell", "shell", "api"],
    games: ["game", "games", "gaming", "emulator"],
    graphics: ["graphics", "image", "images", "photo", "photos", "drawing", "design", "3d", "paint", "vector", "raster",
               "illustration", "photography", "cad", "modeling", "modelling", "svg", "image-editor"],
    media: ["media", "video", "audio", "music", "player", "media-player", "streaming", "podcast", "recording",
            "codec", "dvd", "mp3", "video-editor", "audio-editor", "screen-recorder"],
    office: ["office", "productivity", "pdf", "document", "documents", "spreadsheet", "notes", "note-taking",
             "writing", "word-processor", "presentation", "markdown", "calendar", "ebook", "reader"],
    security: ["security", "password", "password-manager", "passwords", "vpn", "encryption", "antivirus", "firewall",
               "privacy", "2fa", "authenticator", "malware"],
    utilities: ["utility", "utilities", "tool", "tools", "archive", "archiver", "compression", "zip", "7z",
                "file-manager", "backup", "search", "screenshot", "clipboard", "system", "disk", "monitoring",
                "cleanup", "automation", "launcher"]
}

// A short list of well-known winget packages per category, for the start
// page - ids only; the rest (publisher, version, licence) comes from winget
// when one is picked.
const popular = [
    { id: "Mozilla.Firefox", name: "Firefox", category: "browsers" },
    { id: "Google.Chrome", name: "Chrome", category: "browsers" },
    { id: "Brave.Brave", name: "Brave", category: "browsers" },
    { id: "Vivaldi.Vivaldi", name: "Vivaldi", category: "browsers" },
    { id: "Mozilla.Thunderbird", name: "Thunderbird", category: "communication" },
    { id: "Telegram.TelegramDesktop", name: "Telegram", category: "communication" },
    { id: "OpenWhisperSystems.Signal", name: "Signal", category: "communication" },
    { id: "Discord.Discord", name: "Discord", category: "communication" },
    { id: "Zoom.Zoom", name: "Zoom", category: "communication" },
    { id: "Microsoft.VisualStudioCode", name: "Visual Studio Code", category: "development" },
    { id: "Git.Git", name: "Git", category: "development" },
    { id: "Microsoft.PowerShell", name: "PowerShell", category: "development" },
    { id: "Notepad++.Notepad++", name: "Notepad++", category: "development" },
    { id: "OpenJS.NodeJS.LTS", name: "Node.js LTS", category: "development" },
    { id: "Valve.Steam", name: "Steam", category: "games" },
    { id: "EpicGames.EpicGamesLauncher", name: "Epic Games Launcher", category: "games" },
    { id: "GOG.Galaxy", name: "GOG Galaxy", category: "games" },
    { id: "GIMP.GIMP", name: "GIMP", category: "graphics" },
    { id: "Inkscape.Inkscape", name: "Inkscape", category: "graphics" },
    { id: "KDE.Krita", name: "Krita", category: "graphics" },
    { id: "BlenderFoundation.Blender", name: "Blender", category: "graphics" },
    { id: "dotPDN.PaintDotNet", name: "Paint.NET", category: "graphics" },
    { id: "VideoLAN.VLC", name: "VLC", category: "media" },
    { id: "Audacity.Audacity", name: "Audacity", category: "media" },
    { id: "OBSProject.OBSStudio", name: "OBS Studio", category: "media" },
    { id: "HandBrake.HandBrake", name: "HandBrake", category: "media" },
    { id: "Spotify.Spotify", name: "Spotify", category: "media" },
    { id: "TheDocumentFoundation.LibreOffice", name: "LibreOffice", category: "office" },
    { id: "ONLYOFFICE.DesktopEditors", name: "ONLYOFFICE", category: "office" },
    { id: "Obsidian.Obsidian", name: "Obsidian", category: "office" },
    { id: "SumatraPDF.SumatraPDF", name: "SumatraPDF", category: "office" },
    { id: "KeePassXCTeam.KeePassXC", name: "KeePassXC", category: "security" },
    { id: "Bitwarden.Bitwarden", name: "Bitwarden", category: "security" },
    { id: "WireGuard.WireGuard", name: "WireGuard", category: "security" },
    { id: "7zip.7zip", name: "7-Zip", category: "utilities" },
    { id: "voidtools.Everything", name: "Everything", category: "utilities" },
    { id: "Microsoft.PowerToys", name: "PowerToys", category: "utilities" },
    { id: "ShareX.ShareX", name: "ShareX", category: "utilities" },
    { id: "WinDirStat.WinDirStat", name: "WinDirStat", category: "utilities" }
]

function popularIn(category) {
    return popular.filter(p => p.category === category)
}

// The category whose words match the most: a tag counts twice, a word of
// the name or id once; a package of the start page list is known. "" when
// nothing matches.
function categoryOf(app, tags) {
    const id = String(app && app.id || "").toLowerCase()
    const known = popular.find(p => p.id.toLowerCase() === id)
    if (known)
        return known.category
    const words = String((app && app.name || "") + " " + id).toLowerCase().split(/[^a-z0-9+#]+/).filter(w => w)
    const tagged = (tags || []).map(t => String(t).toLowerCase())
    let best = ""
    let bestScore = 0
    for (const c of categories) {
        let score = 0
        for (const k of keywords[c]) {
            if (tagged.indexOf(k) >= 0)
                score += 2
            if (words.indexOf(k) >= 0)
                score += 1
        }
        if (score > bestScore) {
            best = c
            bestScore = score
        }
    }
    return best
}

// The letter on an app's tile when the app has no icon of its own.
function letterOf(app) {
    const m = /[A-Za-z0-9]/.exec(String(app && (app.name || app.id) || ""))
    return m ? m[0].toUpperCase() : "?"
}

// Two version strings compared part by part: -1, 0 or 1. Numbers as numbers
// ("1.10" is newer than "1.9"), other parts as text; a missing part counts
// as 0 ("2.0" equals "2"). winget's "< 1.2" and "> 1.2" marks are dropped.
function compareVersions(a, b) {
    const parts = v => String(v || "").replace(/^[<>=\s]+/, "").trim().split(/[.\-+_ ]+/).filter(p => p !== "")
    const pa = parts(a)
    const pb = parts(b)
    for (let i = 0; i < Math.max(pa.length, pb.length); ++i) {
        const x = i < pa.length ? pa[i] : "0"
        const y = i < pb.length ? pb[i] : "0"
        const nx = /^\d+$/.test(x)
        const ny = /^\d+$/.test(y)
        if (nx && ny) {
            const d = parseInt(x, 10) - parseInt(y, 10)
            if (d !== 0)
                return d < 0 ? -1 : 1
        } else if (x !== y) {
            if (nx !== ny)
                return nx ? 1 : -1 // 1.0 is newer than 1.0-beta
            return x < y ? -1 : 1
        }
    }
    return 0
}

// Is `candidate` a known version newer than `have`? Unknown ones never are.
function isNewer(candidate, have) {
    const c = String(candidate || "").trim()
    const h = String(have || "").trim()
    if (!c || !h || /unknown/i.test(c) || /unknown/i.test(h))
        return false
    return compareVersions(c, h) > 0
}

// An app's name to compare with the Start menu's: lower case, without what
// is in brackets, version numbers, "x64" or "64-bit" and punctuation.
function normName(s) {
    return String(s || "").toLowerCase()
        .replace(/\(.*?\)|\[.*?\]/g, " ")
        .replace(/\bv?\d+(\.\d+)+\b/g, " ")
        .replace(/\b(x64|x86|arm64|64-bit|32-bit|64bit|32bit)\b/g, " ")
        .replace(/[^a-z0-9+#]+/g, " ")
        .trim()
}

// An app installed outside winget, found in the Start menu's list
// ([{ appId, name, iconUrl }]) by its name: the same name, or the name with
// the publisher's first word before it ("Mozilla Firefox" for Firefox by
// Mozilla) or left out. More than one match: the one that names the
// publisher. null when none matches.
function matchStart(startApps, app, publisher) {
    const name = normName(app && app.name)
    if (!name || !startApps || !startApps.length)
        return null
    const pub = normName(publisher).split(" ")[0] || ""
    const names = [name]
    if (pub && name.indexOf(pub + " ") !== 0)
        names.push(pub + " " + name)
    if (pub && name.indexOf(pub + " ") === 0)
        names.push(name.slice(pub.length + 1))
    const found = startApps.filter(s => names.indexOf(normName(s && s.name)) >= 0)
    if (!found.length)
        return null
    return found.find(s => pub && normName(s.name).indexOf(pub) >= 0) || found[0]
}
