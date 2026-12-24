// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import UShellNT
import UShellNT.Theme
import "rank.js" as Rank
import "searchguard.js" as Guard

// The shell's search (docs/design/2026-12/11-search.svg, A): type, pick,
// Enter. One best result, then groups under their names: apps (apps/1
// "installed"), open windows (windows/1), files by name from Windows' own
// index (files/1), pages of Windows' Settings, remote hosts (remotes/1: SSH
// config hosts, saved .rdp files, WSL, Docker containers) and commands -
// the shell's own, the same ones as `ushellnt msg`, its panels, and those
// of the command plugins (kind "command"): a QtObject with `commands` -
// each { id, title, subtitle, keywords, iconUrl } and either `run` (a
// function) or `job` ({ program, arguments } or { script }: a background
// job that ends in one of the shell's own notifications) - and, if it
// likes, `search(query)` for entries made from what is typed (quick and
// local: an answer later than 50 ms is dropped, and a plugin late or
// failing 5 times in a row is not asked again this session -
// searchguard.js). Last, under a line, the web - only on Enter, in the
// user's own browser.
//
// A first sign narrows it: ? files, = sums (what the plugins make of the
// text), > commands. The files come a moment after the rest and never take
// the first place from it, nor the choice from where the user put it. With
// nothing typed: what was used last (uses kept in the state dir, aged and
// capped: rank.js), which also ranks what is typed ("frecency"). Beside the
// chosen result its actions: Tab goes through them, the keyboard stays in
// the field; the right arrow at the end of the text shows a file's preview.
//
// Opened by Alt+Space on Windows (the Keyboard shortcuts panel changes it),
// the lens on the bar, `ushellnt msg palette` and the bars' menu; Esc or a
// click elsewhere closes it. The window is kept between uses ("keep" in
// plugin.json), so it opens again at once; reopened() makes it as fresh as
// a new one. The command plugins are made once, just after the search, not
// on each open - and again only for what changed when one is turned off or
// on in the plugin index (Shell.pluginsChanged): its entries go or come at
// once, without a restart. The id is still "palette", from when it was one:
// layouts, keys and scripts name it so.
Item {
    id: root

    property string pluginId
    property var settings: ({})

    readonly property var win: Services.get("windows", 1, [], root)
    readonly property var apps: Services.get("apps", 1, ["installed"], root)
    readonly property var remotes: Services.get("remotes", 1, [], root)
    readonly property bool remotesReady: remotes !== null && remotes.available
    readonly property var remoteHosts: remotesReady && remotes.hosts ? remotes.hosts : []
    onRemotesReadyChanged: if (remotesReady) remotes.refresh() // fresh states each time it opens
    onRemoteHostsChanged: Qt.callLater(refresh)

    // Settings, "Start & search".
    function wants(key) { return String(Shell.stateRevision >= 0 ? Shell.state("search", key, true) : true) !== "false" }
    readonly property bool filesOn: wants("files")
    readonly property bool recentOn: wants("recent")
    readonly property bool webOn: wants("web") && !Shell.kiosk
    // Asked for only while it is wanted: nobody asks, no provider runs.
    // Taken in a turn of its own: opened by the lens on the bar, or switched
    // on in Settings, this code runs inside that plugin's click, and the core
    // asks every plugin on the way for the permission (docs/plugin-api.md).
    property var files: null
    onFilesOnChanged: Qt.callLater(root.takeFiles)
    function takeFiles() {
        files = filesOn ? Services.get("files", 1, [], root) : null
    }
    readonly property bool filesReady: files !== null && files.available
    onFilesReadyChanged: askFiles()

    readonly property color line: Theme.highContrast ? Theme.colors.text : Qt.alpha(Theme.colors.text, 0.12)
    readonly property color chosen: Theme.highContrast ? Theme.colors.highlight : Qt.alpha(Theme.colors.accent, 0.14)
    function px(size) { return Math.round(size * Theme.textScale) }

    // Around the card, for its shadow: over a light window nothing else
    // would say where the card ends. The window is this much larger.
    readonly property int room: 20
    MouseArea { // a11y: a click beside the card, as on another window; Esc closes too
        anchors.fill: parent
        onClicked: mouse => {
            if (!card.contains(mapToItem(card, mouse.x, mouse.y)))
                Shell.closePanel(root.pluginId)
        }
    }
    Repeater { // soft with no effect layer: a few, each a little larger
        model: Theme.highContrast ? 0 : 8
        Rectangle {
            required property int index
            readonly property int grown: index * 2 + 1
            anchors.fill: card
            anchors.margins: -grown
            anchors.topMargin: 4 - grown
            anchors.bottomMargin: -4 - grown
            radius: card.radius + grown
            color: Theme.colors.shadow
            opacity: 0.2
        }
    }
    Rectangle {
        id: card
        objectName: "card"
        anchors.fill: parent
        anchors.margins: root.room
        color: Theme.colors.card
        radius: Theme.metrics.radius
        border.color: Theme.colors.surfaceBorder
        border.width: Theme.metrics.borderWidth
    }

    // Uses: key -> { n, t } (<state>/palette.ini).
    readonly property var uses: Rank.parse(Shell.stateRevision >= 0 ? String(Shell.state("palette", "uses", "{}")) : "{}")
    // The files among them, as they were shown: path -> { name, folder,
    // iconUrl, isFolder }. No index is asked for these.
    readonly property var knownFiles: Rank.parse(Shell.stateRevision >= 0 ? String(Shell.state("palette", "files", "{}")) : "{}")

    // The command plugins, made once (the window is kept):
    // [{ object, id, name, processes, url }]. Made again only for what
    // changed (Shell.pluginsChanged): one turned off is destroyed - its
    // entries leave the list - one turned on is made, the rest stay as
    // they are (their state, the search guard's count).
    property var sources: []
    function loadCommandPlugins() {
        const wanted = Shell.commandPlugins()
        const made = []
        let changed = false
        for (const p of wanted) {
            const url = String(p.url)
            const kept = sources.find(s => s.id === p.id && s.url === url)
            if (kept) {
                kept.name = p.name // in the shell's language now
                made.push(kept)
                continue
            }
            changed = true
            const component = Qt.createComponent(p.url)
            if (component.status !== Component.Ready) {
                console.warn("palette: command plugin", p.id, component.errorString())
                continue
            }
            const object = component.createObject(root, { pluginId: p.id })
            if (!object)
                continue
            if (object.commandsChanged)
                object.commandsChanged.connect(root.refresh)
            made.push({ object: object, id: p.id, name: p.name, processes: p.processes, url: url })
        }
        for (const old of sources) {
            if (made.indexOf(old) < 0) {
                changed = true
                old.object.destroy() // turned off, removed or changed: its entries go with it
            }
        }
        sources = made
        if (changed)
            refresh()
    }
    Connections {
        target: Shell
        function onPluginsChanged() { root.loadCommandPlugins() }
        function onLanguageChanged() {
            root.loadCommandPlugins()
            root.refresh()
        }
        // A job or timer that ended or began while the palette is open; a
        // download's progress says so too, many times a second: no rebuild.
        function onWorkChanged() {
            if (Shell.jobs().map(j => j.id).join() !== root.jobIds)
                root.refresh()
        }
    }
    // A plugin's entry as an item, or null when it does nothing.
    function pluginItem(p, c) {
        if (!c || c.id === undefined || !c.title)
            return null
        let run = null
        if (c.job)
            run = () => root.startJob(p, c)
        else if (typeof c.run === "function")
            run = () => c.run()
        if (!run)
            return null
        // A plugin may place an entry lower than its match would, never higher.
        return { key: "plugin:" + p.id + ":" + c.id, section: p.id === "ushellnt.command.settings" ? "settings" : "commands",
                 boost: Math.min(0, Number(c.boost) || 0), kind: c.kind || p.name, title: String(c.title),
                 subtitle: c.subtitle || (c.job && c.job.timer === undefined ? qsTr("Runs in the background, tells you when it is done") : ""),
                 keywords: c.keywords || "", iconUrl: c.iconUrl || "", run: run, remember: c.remember }
    }
    // A plugin's background job: through the core, so it runs on when the
    // palette hides; its end is a notification.
    function startJob(p, c) {
        const title = String(c.title)
        if (!p.processes && c.job.timer === undefined) { // a timer runs nothing
            Shell.notify(title, qsTr("%1 may not run programs (no \"processes\" permission)").arg(p.name), "failed")
            return
        }
        const id = Shell.startJob(title, Object.assign({}, c.job, { plugin: p.id, elevated: !!(c.elevated || c.job.elevated) }))
        if (!id)
            Shell.notify(title, qsTr("Could not start"), "failed")
    }
    // Entries made from what is typed by the plugins that search, each
    // answer timed (searchguard.js): late ones are dropped, a plugin late or
    // failing five times in a row is paused until the shell starts again.
    property var searchState: Guard.newState()
    // A late answer is dropped for that pass, and the query may not change
    // again (VM run 26: one hiccup on a starved machine and "=42" never
    // showed its entry): asked again a moment later, up to three times per
    // query, each wait longer (VM run 28: asked once more at once, the
    // machine was still starved and the entry stayed away).
    property int searchPass: 0
    property string retriedQuery: ""
    property int retries: 0
    readonly property var retryWaits: [100, 400, 1000]
    function retryLater(q) {
        if (retriedQuery !== q) {
            retriedQuery = q
            retries = 0
        }
        if (retries >= retryWaits.length || retryTimer.running)
            return
        retryTimer.interval = retryWaits[retries++]
        retryTimer.start()
    }
    Timer {
        id: retryTimer
        onTriggered: root.searchPass++
    }
    function searched(query, pass) {
        const out = []
        if (!query)
            return out
        const q = String(query).slice(0, Rank.MAX_QUERY)
        for (const source of sources) {
            if (typeof source.object.search !== "function")
                continue
            const answer = Guard.ask(searchState, source.id, () => source.object.search(q), () => Date.now())
            if (answer.failed)
                console.warn("palette:", source.id, "search failed:", answer.failed)
            else if (answer.late) {
                console.warn("palette:", source.id, "search took", answer.took, "ms: its answer is dropped")
                if (!answer.pausedNow)
                    retryLater(q)
            }
            if (answer.pausedNow) {
                console.warn("palette:", source.id, "search paused for this session")
                Shell.notify(qsTr("%1: search paused").arg(source.name),
                             qsTr("Its answers were too slow or failed five times in a row. It is asked again after the shell restarts."),
                             "info")
            }
            for (const found of answer.items) {
                const item = pluginItem(source, found)
                if (item) {
                    item.found = true // matches whatever its letters (rank.js)
                    out.push(item)
                }
            }
        }
        return out
    }

    // Kept hidden between uses: then a change only marks the list stale,
    // and it is rebuilt when the palette shows again.
    readonly property bool shown: Window.window !== null && Window.window.visible
    property bool stale: false
    property string jobIds: "" // the jobs in the list now
    function refresh() {
        if (shown)
            rebuild()
        else
            stale = true
    }
    onShownChanged: if (shown && stale) rebuild()
    // Shown again (Panels calls this before the window shows): empty, the
    // list fresh, the field focused - as if just made.
    function reopened() {
        field.text = ""
        syncQuery()
        preview = false
        choose(0, false)
        lastPointer = null
        if (remotesReady)
            remotes.refresh()
        rebuild()
        field.forceActiveFocus()
    }

    // The sign of a result that has no picture of its own.
    function signOf(result) {
        const section = result ? (result.section === "web" ? "web" : result.item.section || "") : ""
        return ({ web: "globe", settings: "gear", windows: "window", files: "file", remotes: "remote", apps: "app" })[section] || "command"
    }

    // Everything the palette knows, rebuilt when a source changes.
    property var items: []
    function rebuild() {
        const list = []
        const add = (key, kind, title, subtitle, run, extra) => list.push(Object.assign({ key, kind, title, subtitle, run }, extra || {}))
        // The shell's own commands.
        add("cmd:edit", qsTr("Command"), qsTr("Edit bars"), qsTr("Move, remove and add widgets"), () => Shell.editMode = true, { keywords: "layout widgets customize" })
        add("cmd:undo", qsTr("Command"), qsTr("Undo the last change to the bars"), "", () => Shell.undo())
        add("cmd:redo", qsTr("Command"), qsTr("Redo"), "", () => Shell.redo())
        add("cmd:report", qsTr("Command"), qsTr("Report a problem…"), qsTr("A folder with what a bug report needs"), () => Shell.reportProblem(), { keywords: "bug crash logs" })
        add("cmd:reload", qsTr("Command"), qsTr("Reload the layout"), qsTr("Read the layout file again"), () => Shell.command(["reload"]))
        add("cmd:colors:theme", qsTr("Colours"), qsTr("Colours: the theme's own"), "", () => Shell.command(["colors", "theme"]), { keywords: "scheme palette" })
        for (const name of String(Shell.command(["schemes"]).output || "").split("\n").filter(n => n))
            add("cmd:colors:" + name, qsTr("Colours"), qsTr("Colours: %1").arg(name), qsTr("Colour scheme"), () => Shell.command(["colors", name]), { keywords: "scheme palette" })
        for (const line of String(Shell.command(["themes"]).output || "").split("\n").filter(l => l)) {
            const [id, name] = line.split("\t")
            add("cmd:theme:" + id, qsTr("Theme"), qsTr("Theme: %1").arg(name), id, () => Shell.command(["theme", id]))
        }
        for (const line of String(Shell.command(["panels"]).output || "").split("\n").filter(l => l)) {
            const [id, name] = line.split("\t")
            if (id !== root.pluginId)
                add("panel:" + id, qsTr("Panel"), name, "", () => Shell.openPanel(id))
        }
        // Background jobs still running: stop one.
        jobIds = Shell.jobs().map(j => j.id).join()
        for (const j of Shell.jobs())
            add("job:" + j.id, qsTr("Job"), qsTr("Stop: %1").arg(j.title),
                j.until ? qsTr("Ends at %1").arg(j.until.toLocaleTimeString(Qt.locale(), Locale.ShortFormat))
                        : qsTr("Running since %1").arg(j.since.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)), () => Shell.stopJob(j.id),
                { keywords: "job running background stop", remember: false, always: true, boost: 3 })
        // The command plugins' entries.
        for (const source of sources) {
            const commands = source.object.commands || []
            for (let i = 0; i < commands.length; ++i) {
                const item = pluginItem(source, commands[i])
                if (item)
                    list.push(item)
            }
        }
        // Open windows: bring one up.
        for (let i = 0; i < windowRows.count; ++i) {
            const w = windowRows.objectAt(i)
            if (w && w.windowId !== undefined)
                add("window:" + w.windowId, qsTr("Window"), w.title || w.appName, w.appName, () => root.win.activate(w.windowId),
                    { section: "windows", iconUrl: w.iconUrl, appId: w.appId, keywords: w.appName, boost: w.active ? -5 : 2,
                      remember: false, windowId: w.windowId })
        }
        // Remote hosts: connect.
        const remoteKinds = { ssh: qsTr("SSH"), rdp: qsTr("Remote Desktop"), wsl: qsTr("WSL"), docker: qsTr("Docker"), hyperv: qsTr("Hyper-V") }
        const states = { running: qsTr("running"), stopped: qsTr("stopped") }
        for (const h of root.remoteHosts) {
            const subtitle = [h.detail, states[h.state] || ""].filter(s => s).join(" · ")
            add("remote:" + h.id, remoteKinds[h.kind] || h.kind, h.name, subtitle, () => root.remotes.open(h.id),
                { section: "remotes", keywords: "remote connect " + h.kind + " " + h.detail, boost: h.state === "running" ? 1 : 0 })
        }
        // Installed apps: start one (keyed by app, so it learns across runs).
        for (let i = 0; i < appRows.count; ++i) {
            const a = appRows.objectAt(i)
            if (a && a.appId)
                add("app:" + a.appId, qsTr("App"), a.name || a.appId, "", () => root.win && root.win.launch(a.appId),
                    { section: "apps", iconUrl: a.iconUrl, appId: a.appId, boost: 1, elevate: () => root.win.launchElevated(a.appId),
                      path: /^[A-Za-z]:[\\\/]/.test(a.appId) ? a.appId : "" })
        }
        items = Rank.prepare(list) // folded once here, not on every letter typed
        stale = false
    }
    // What is ranked: the field's text, taken once the letters waiting in
    // the event queue are in (Qt.callLater), so fast typing or a paste
    // ranks once, not once per letter, and a stale search never runs.
    // Enter takes it at once (syncQuery), so it runs what was typed.
    property string query: ""
    function syncQuery() {
        query = field.text.trim()
    }
    // The first sign: which part is searched, and for what.
    readonly property var signs: ({ "?": "files", "=": "sums", ">": "commands" })
    readonly property string mode: signs[query.charAt(0)] || ""
    readonly property string words: mode ? query.slice(1).trim() : query

    readonly property var results: {
        const now = Date.now()
        if (!query)
            return recentOn ? Rank.recent(items.concat(fileItems(knownFiles)), uses, 8) : Rank.recent(items, {}, 0)
        if (mode === "files")
            return found.map((r, i) => Object.assign({ section: "files", head: i === 0 ? "files" : "" }, r))
        if (mode === "sums") // the plugins get it as it was typed
            return Rank.rank(searched(query, searchPass), query, uses, now, 50)
                       .map((r, i) => Object.assign({ section: "commands", head: "" }, r))
        if (mode === "commands") {
            const commands = items.filter(item => (item.section || "commands") === "commands")
            return (words ? Rank.rank(commands, words, uses, now, 100) : Rank.every(commands, uses, now))
                       .map((r, i) => Object.assign({ section: "commands", head: i === 0 ? "commands" : "" }, r))
        }
        const out = Rank.arrange(Rank.rank(items.concat(searched(query, searchPass)), query, uses, now, 200), found)
        const text = query
        if (webOn)
            out.push({ item: { key: "web", title: qsTr("Search for “%1” on the web").arg(shortened(text)), subtitle: "", kind: "",
                               remember: false, run: () => Shell.searchWeb(text) },
                       score: 0, match: 0, section: "web", head: out.length > 0 ? "line" : "" })
        return out
    }
    function shortened(text) { return text.length > 60 ? text.slice(0, 59) + "…" : text }
    readonly property var headings: ({
        apps: qsTr("Apps"), windows: qsTr("Open windows"), files: qsTr("Files"), settings: qsTr("Windows settings"),
        remotes: qsTr("Remote computers"), commands: qsTr("Commands"), recent: qsTr("Recent")
    })

    // --- files ---
    // Asked for once typing pauses for a moment, and only for the text as it
    // is then; what was found before stays, narrowed to what still answers,
    // until the new answer is there. A file opened from here before is found
    // at once.
    property int fileTicket: 0
    property var fileRows: []
    property string fileText: "" // what fileRows answers
    property bool filesPending: false
    readonly property string fileQuery: filesOn && (mode === "files" || mode === "") && words.length >= (mode ? 1 : 2) ? words : ""
    onFileQueryChanged: askFiles()
    function askFiles() {
        filesPending = fileQuery !== "" && files !== null
        if (filesPending)
            patience.restart()
        if (filesPending && filesReady) // else once it is: onFilesReadyChanged
            fileTimer.restart()
        else
            fileTimer.stop()
        if (fileQuery === "") {
            ++fileTicket // what is on its way answers nothing any more
            fileRows = []
            fileText = ""
        }
    }
    Timer {
        id: fileTimer
        interval: 60
        onTriggered: root.files.search(++root.fileTicket, root.fileQuery, root.mode === "files" ? 40 : 20)
    }
    Timer { // no provider, or none that answers: "No results" is said then
        id: patience
        interval: 3000
        onTriggered: root.filesPending = false
    }
    Connections {
        target: root.files
        function onFound(ticket, rows) {
            if (ticket !== root.fileTicket)
                return
            root.fileText = root.fileQuery
            root.fileRows = rows
            root.filesPending = false
            if (root.enterWaits)
                root.runWaiting()
        }
        function onDescribed(ticket, file) {
            if (ticket === root.describeTicket)
                root.described = file
        }
        function onOpenFailed(path, reason) {
            const name = String(path).split(/[\\\/]/).pop()
            if (reason === "gone")
                root.forgetFile(path)
            Shell.notify(name, reason === "gone" ? qsTr("It is not there any more") : qsTr("Windows could not open it"), "failed")
        }
    }
    // A file as a result; `file` is a row of files/1 or one of knownFiles.
    function fileItem(path, file) {
        return { key: "file:" + path, section: "files", kind: file.isFolder ? qsTr("Folder") : qsTr("File"), title: file.name || path,
                 subtitle: file.folder || "", iconUrl: String(file.iconUrl || ""), path: path, file: file, time: Number(file.time) || 0,
                 run: () => root.files.open(path) }
    }
    function fileItems(known) {
        return Object.keys(known).map(path => fileItem(path, known[path]))
    }
    readonly property var found: {
        if (fileQuery === "")
            return []
        const all = fileRows.filter(f => fileText === fileQuery || Rank.nameMatches(f.name, fileQuery)).map(f => fileItem(f.path, f))
        const have = new Set(all.map(item => item.key))
        for (const item of fileItems(knownFiles))
            if (!have.has(item.key) && Rank.nameMatches(item.title, fileQuery))
                all.push(item)
        return Rank.orderFiles(all, fileQuery, uses, Date.now())
    }
    function remember(item) {
        const used = Rank.record(uses, item.key, Date.now())
        const known = {}
        for (const path in knownFiles)
            if (used["file:" + path])
                known[path] = knownFiles[path]
        if (item.file) {
            if (!recentOn)
                return // no list of files is kept, then
            known[item.path] = { name: item.title, folder: item.subtitle, iconUrl: item.iconUrl, isFolder: !!item.file.isFolder }
        }
        Shell.setState("palette", "files", JSON.stringify(known))
        Shell.setState("palette", "uses", JSON.stringify(used))
    }
    function forgetFile(path) {
        const known = Object.assign({}, knownFiles), used = Object.assign({}, uses)
        delete known[path]
        delete used["file:" + path]
        Shell.setState("palette", "files", JSON.stringify(known))
        Shell.setState("palette", "uses", JSON.stringify(used))
    }
    function forgetAll() {
        Shell.setState("palette", "files", "{}")
        Shell.setState("palette", "uses", "{}")
        field.forceActiveFocus()
    }

    // --- the chosen row ---
    // The first one, until the user moves: then the result they are on, by
    // its key, wherever a late answer puts it.
    property string pickedKey: ""
    property int actionIndex: -1 // the action the keyboard is on, -1: the result itself
    readonly property var current: results[list.currentIndex] || null
    readonly property var currentActions: actionsFor(current ? current.item : null)
    function choose(index, byUser) {
        const i = Math.max(0, Math.min(index, results.length - 1))
        actionIndex = -1
        pickedKey = byUser && results[i] ? results[i].item.key : ""
        list.currentIndex = results.length > 0 ? i : -1
        if (i === 0)
            list.positionViewAtBeginning() // its heading too
    }
    // The model again after a change: what was chosen stays chosen, and the
    // list does not jump.
    function place() {
        const y = list.contentY
        const kept = pickedKey ? results.findIndex(r => r.item.key === pickedKey) : -1
        list.model = results
        list.currentIndex = results.length === 0 ? -1 : Math.max(0, kept)
        if (kept > 0) {
            list.forceLayout()
            list.contentY = Math.max(list.originY, Math.min(y, list.originY + list.contentHeight - list.height))
            list.positionViewAtIndex(kept, ListView.Contain)
        } else {
            list.positionViewAtBeginning()
        }
        if (actionIndex >= currentActions.length)
            actionIndex = -1
    }
    // The pointer chooses only when it moves: a list that opens or changes
    // under a still pointer is not the user pointing.
    property var lastPointer: null
    function pointerAt(index, at) {
        const moved = lastPointer !== null && (Math.abs(at.x - lastPointer.x) > 1 || Math.abs(at.y - lastPointer.y) > 1)
        lastPointer = Qt.point(at.x, at.y)
        if (moved && index !== list.currentIndex)
            choose(index, true)
    }

    // What else can be done with a result: { id, text, glyph, run }.
    function actionsFor(item) {
        const out = []
        if (!item)
            return out
        if (item.path) {
            if (filesReady)
                out.push({ id: "reveal", text: qsTr("Show in folder"), glyph: "folder", closes: true, run: () => root.files.reveal(item.path) })
            out.push({ id: "copy", text: qsTr("Copy path"), glyph: "copy", closes: true, run: () => root.copyText(item.path) })
        }
        if (item.windowId !== undefined && !Shell.kiosk)
            out.push({ id: "close", text: qsTr("Close window"), glyph: "close", closes: false, run: () => root.win.close(item.windowId) })
        if (canElevate(item))
            out.push({ id: "admin", text: qsTr("Run as administrator"), glyph: "shield", closes: true, admin: true })
        return out
    }
    function runAction(id) {
        const action = currentActions.find(a => a.id === id)
        if (!action)
            return
        actionIndex = -1
        if (action.admin) {
            runAsAdmin(list.currentIndex)
            return
        }
        if (action.closes)
            Shell.closePanel(root.pluginId)
        action.run()
    }
    TextEdit { id: copier; visible: false }
    function copyText(text) {
        copier.text = text
        copier.selectAll()
        copier.copy()
        Shell.notify(qsTr("Copied"), text, "done")
    }

    // --- the preview ---
    property bool preview: false
    property int describeTicket: 0
    property var described: ({})
    readonly property string previewPath: preview && current && current.item.file ? current.item.path : ""
    onPreviewPathChanged: {
        described = ({})
        if (previewPath !== "")
            describeTimer.restart()
    }
    Timer {
        id: describeTimer
        interval: 80 // the arrow held down asks for the last one only
        onTriggered: if (root.previewPath !== "" && root.filesReady) root.files.describe(++root.describeTicket, root.previewPath)
    }
    // "yesterday", "12 Dec", "12 Dec 2024"; `full`: with the time of day.
    function when(ms, full) {
        if (!(ms > 0))
            return ""
        const at = new Date(ms), now = new Date()
        const day = d => new Date(d.getFullYear(), d.getMonth(), d.getDate()).getTime()
        const days = Math.round((day(now) - day(at)) / 86400000)
        const clock = at.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
        if (days === 0)
            return clock
        const date = days === 1 ? qsTr("yesterday")
                                : at.toLocaleDateString(Qt.locale(), at.getFullYear() === now.getFullYear() ? "d MMM" : "d MMM yyyy")
        return full ? date + ", " + clock : date
    }

    // Enter before the files are there, with nothing but the web to run: it
    // waits for them a moment - someone who types a file's name and Enter
    // at once wants the file.
    property bool enterWaits: false
    Timer {
        id: enterTimer
        interval: 600
        onTriggered: root.runWaiting()
    }
    function runWaiting() {
        enterTimer.stop()
        if (!enterWaits)
            return
        enterWaits = false
        run(Math.max(0, list.currentIndex))
    }
    function enter(modifiers) {
        syncQuery()
        if (actionIndex >= 0 && currentActions[actionIndex]) {
            runAction(currentActions[actionIndex].id)
        } else if (modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) {
            runAsAdmin(list.currentIndex)
        } else if (filesPending && results.length > 0 && results[0].section === "web") {
            enterWaits = true
            enterTimer.restart()
        } else {
            run(list.currentIndex)
        }
    }

    // "Run as administrator" (Shift+Enter or Ctrl+Enter): an installed
    // desktop app only - never in kiosk mode, never a packaged (Store) app
    // (an AUMID with "!" cannot run elevated), and only with a provider that
    // has the call (windows/1.7). The same rule as the apps widget's.
    function canElevate(item) {
        return !!item && typeof item.elevate === "function" && !Shell.kiosk && !!root.win
            && typeof root.win.launchElevated === "function" && !!item.appId
            && !(item.appId.indexOf("!") >= 0 && !/^([A-Za-z]:[\\\/]|\/)/.test(item.appId))
    }
    function run(index) {
        runResult(index, false)
    }
    function runAsAdmin(index) {
        runResult(index, true)
    }
    function runResult(index, elevated) {
        const r = results[index]
        if (!r)
            return
        // Not for this entry (a command, a Store app, kiosk mode, the
        // Store edition's provider): said, and nothing runs.
        if (elevated && !canElevate(r.item)) {
            Shell.notify(r.item.title, qsTr("This cannot run as administrator"), "info")
            return
        }
        // Learnt: aged and capped (rank.js record()), so the file stays small.
        if (r.item.remember !== false)
            remember(r.item)
        Shell.closePanel(root.pluginId)
        if (elevated)
            r.item.elevate()
        else
            r.item.run()
    }
    // How many results one page of the list holds (PageUp / PageDown).
    function pageRows() {
        const row = list.currentItem ? list.currentItem.rowHeight : 44
        return Math.max(1, Math.floor(list.height / Math.max(1, row)))
    }

    // The number of results is read out once typing pauses (Narrator; Qt
    // 6.8's Accessible.announce), not on every letter.
    Timer {
        id: announceCount
        interval: 700
        onTriggered: {
            if (root.query === "" || !field.activeFocus)
                return
            const count = root.results.filter(r => r.section !== "web").length
            const text = count === 0 ? qsTr("No results") : qsTr("%n result(s)", "", count)
            if (typeof field.Accessible.announce === "function")
                field.Accessible.announce(text)
        }
    }
    onResultsChanged: {
        place()
        announceCount.restart()
    }

    Instantiator {
        id: windowRows
        model: root.win ? root.win.windows : null
        delegate: QtObject {
            required property var windowId
            required property var appId
            required property var title
            required property var appName
            required property var iconUrl
            required property var active
            // A replica's rows arrive empty and fill in later: rebuild then too.
            readonly property var signature: [windowId, title, appName, active]
            onSignatureChanged: Qt.callLater(root.refresh)
        }
        onObjectAdded: Qt.callLater(root.refresh)
        onObjectRemoved: Qt.callLater(root.refresh)
    }
    Instantiator {
        id: appRows
        model: root.apps ? root.apps.installed : null
        delegate: QtObject {
            required property var appId
            required property var name
            required property var iconUrl
            readonly property var signature: [appId, name, iconUrl]
            onSignatureChanged: Qt.callLater(root.refresh)
        }
        onObjectAdded: Qt.callLater(root.refresh)
        onObjectRemoved: Qt.callLater(root.refresh)
    }
    Component.onCompleted: {
        place()
        if (remotesReady)
            remotes.refresh()
        rebuild()
        field.forceActiveFocus()
        Qt.callLater(takeFiles)
        // The command plugins a moment later, once: no open waits for them.
        Qt.callLater(loadCommandPlugins)
    }

    // One key, as on a keyboard.
    component KeyCap: Rectangle {
        property string key
        implicitWidth: Math.max(implicitHeight, capText.implicitWidth + 12)
        implicitHeight: capText.implicitHeight + 6
        radius: 4
        color: "transparent"
        border.width: 1
        border.color: Theme.highContrast ? Theme.colors.text : Qt.alpha(Theme.colors.text, 0.25)
        Text {
            id: capText
            anchors.centerIn: parent
            text: Shell.keyNames(parent.key)
            color: Theme.colors.text
            font.family: Theme.fonts.ui
            font.pixelSize: root.px(11)
        }
    }
    component Line: Rectangle {
        implicitHeight: 1
        color: root.line
    }

    ColumnLayout {
        anchors.fill: card
        anchors.margins: Math.max(1, Theme.metrics.borderWidth)
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 20
            Layout.rightMargin: 16
            Layout.preferredHeight: Math.max(54, field.implicitHeight + 16)
            spacing: 12
            SearchGlyph {
                Layout.preferredWidth: root.px(20)
                Layout.preferredHeight: root.px(20)
                kind: "lens"
                line: 1.8
            }
            TextField {
                id: field
                objectName: "query"
                Layout.fillWidth: true
                leftPadding: 0
                rightPadding: 0
                background: null
                placeholderText: qsTr("Search")
                placeholderTextColor: Theme.colors.textSecondary
                color: Theme.colors.text
                Accessible.name: qsTr("Search")
                // A pasted page is cut here; the ranking looks at its start only.
                maximumLength: 1000
                // The keyboard stays in the field while ↑ ↓ move through the
                // results and Tab through a result's actions: the chosen one
                // is read out from here.
                Accessible.description: {
                    if (!root.current)
                        return ""
                    if (root.actionIndex >= 0 && root.currentActions[root.actionIndex])
                        return root.currentActions[root.actionIndex].text
                    return qsTr("%1 of %2: %3").arg(list.currentIndex + 1).arg(root.results.length).arg(root.current.item.title)
                }
                font.family: Theme.fonts.ui
                font.pixelSize: root.px(20)
                onTextChanged: {
                    root.enterWaits = false
                    root.choose(0, false)
                    Qt.callLater(root.syncQuery)
                }
                // ↑ ↓ one result, PageUp / PageDown a page, Ctrl+Home / Ctrl+End
                // the first and the last (plain Home / End stay the field's);
                // Tab the actions of the chosen one, then on to the list; →
                // at the end of the text a file's preview; Enter runs,
                // Shift+Enter or Ctrl+Enter runs an app as administrator; Esc
                // steps back: the action, the preview, the text, the search.
                Keys.onPressed: event => {
                    const last = root.results.length - 1
                    const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
                    const plain = !(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier | Qt.AltModifier))
                    const at = list.currentIndex
                    if (event.key === Qt.Key_Down) {
                        root.choose(at + 1, true)
                    } else if (event.key === Qt.Key_Up) {
                        root.choose(at - 1, true)
                    } else if (event.key === Qt.Key_PageDown) {
                        root.choose(at + root.pageRows(), true)
                    } else if (event.key === Qt.Key_PageUp) {
                        root.choose(at - root.pageRows(), true)
                    } else if (ctrl && event.key === Qt.Key_Home) {
                        root.choose(0, true)
                    } else if (ctrl && event.key === Qt.Key_End) {
                        root.choose(last, true)
                    } else if (event.key === Qt.Key_Tab && root.actionIndex < root.currentActions.length - 1) {
                        root.actionIndex++
                    } else if ((event.key === Qt.Key_Backtab || (event.key === Qt.Key_Left && plain)) && root.actionIndex >= 0) {
                        root.actionIndex--
                    } else if (event.key === Qt.Key_Right && plain && root.actionIndex >= 0) {
                        root.actionIndex = Math.min(root.actionIndex + 1, root.currentActions.length - 1)
                    } else if (event.key === Qt.Key_Right && plain && !root.preview && field.selectedText === ""
                               && field.cursorPosition === field.length && root.current && root.current.item.file) {
                        root.preview = true
                    } else if (event.key === Qt.Key_Left && plain && root.preview) {
                        root.preview = false
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        root.enter(event.modifiers)
                    } else if (event.key === Qt.Key_Escape) {
                        if (root.actionIndex >= 0)
                            root.actionIndex = -1
                        else if (root.preview)
                            root.preview = false
                        else if (field.text !== "")
                            field.text = ""
                        else
                            Shell.closePanel(root.pluginId)
                    } else {
                        if (event.key === Qt.Key_Tab)
                            root.actionIndex = -1
                        return // the field's own
                    }
                    event.accepted = true
                }
            }
        }
        Line { Layout.fillWidth: true }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            ListView {
                id: list
                objectName: "results"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 8
                Layout.bottomMargin: 4
                clip: true
                currentIndex: 0
                highlightFollowsCurrentItem: true
                highlightMoveDuration: 0
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: list.contentHeight > list.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
                // Tab from the field ends up here (↑ ↓ PageUp PageDown Home
                // End, → ← as there); Enter runs, Esc or a letter goes back
                // to typing.
                activeFocusOnTab: true
                Accessible.role: Accessible.List
                Accessible.name: qsTr("Results")
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        root.enter(event.modifiers)
                    else if (event.key === Qt.Key_Down)
                        root.choose(list.currentIndex + 1, true)
                    else if (event.key === Qt.Key_Up)
                        root.choose(list.currentIndex - 1, true)
                    else if (event.key === Qt.Key_Home)
                        root.choose(0, true)
                    else if (event.key === Qt.Key_End)
                        root.choose(list.count - 1, true)
                    else if (event.key === Qt.Key_PageDown)
                        root.choose(list.currentIndex + root.pageRows(), true)
                    else if (event.key === Qt.Key_PageUp)
                        root.choose(list.currentIndex - root.pageRows(), true)
                    else if (event.key === Qt.Key_Right && !root.preview && root.current && root.current.item.file)
                        root.preview = true
                    else if (event.key === Qt.Key_Left && root.preview)
                        root.preview = false
                    else if (event.key === Qt.Key_Escape)
                        field.forceActiveFocus()
                    else if (/^[^\x00-\x1f\x7f]+$/.test(event.text) && (event.modifiers & ~(Qt.ShiftModifier | Qt.KeypadModifier)) === 0) {
                        field.forceActiveFocus()
                        field.insert(field.length, event.text)
                    } else
                        return
                    event.accepted = true
                }

                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property var item: modelData.item
                    readonly property bool chosen: ListView.isCurrentItem
                    readonly property real rowHeight: body.height
                    width: ListView.view.width
                    height: head.height + body.height
                    Accessible.role: Accessible.ListItem
                    Accessible.name: row.item.title
                    Accessible.description: [row.item.subtitle || "", row.item.kind || ""].filter(s => s !== "").join(", ")
                    Accessible.selected: row.chosen
                    Accessible.onPressAction: root.run(row.index)

                    // Above the group's first row its name; above the web a line.
                    Item {
                        id: head
                        width: parent.width
                        height: row.modelData.head === "" ? 0
                                : row.modelData.head === "line" ? 13 : headText.implicitHeight + (row.index === 0 ? 8 : 16)
                        Line {
                            visible: row.modelData.head === "line"
                            x: 20
                            width: parent.width - 40
                            y: 6
                        }
                        Text {
                            id: headText
                            x: 20
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 4
                            text: root.headings[row.modelData.head] || ""
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(11)
                            font.weight: Font.DemiBold
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: 0.8
                        }
                        AbstractButton {
                            id: clear
                            objectName: "clearRecent"
                            visible: row.modelData.head === "recent" && Object.keys(root.uses).length > 0
                            anchors.right: parent.right
                            anchors.rightMargin: 20
                            anchors.verticalCenter: headText.verticalCenter
                            text: qsTr("Clear")
                            Accessible.name: qsTr("Clear the recent list")
                            Keys.onReturnPressed: click()
                            Keys.onEnterPressed: click()
                            onClicked: root.forgetAll()
                            contentItem: Text {
                                text: clear.text
                                color: Theme.colors.link
                                font.family: Theme.fonts.ui
                                font.pixelSize: root.px(12)
                                font.underline: clear.hovered || clear.visualFocus
                            }
                        }
                    }
                    Rectangle {
                        id: body
                        anchors.top: head.bottom
                        x: 8
                        width: parent.width - 16
                        // Grows with larger text (Windows' text size) instead of clipping.
                        height: Math.max(44, words.implicitHeight + 10)
                        radius: Theme.metrics.radiusSmall * 0.6
                        color: row.chosen ? root.chosen : "transparent"
                        Rectangle { // the chosen one said with more than a tint
                            visible: row.chosen
                            anchors.verticalCenter: parent.verticalCenter
                            width: 3
                            height: parent.height * 0.42
                            radius: 1.5
                            color: Theme.colors.accent
                        }
                        Item {
                            id: picture
                            x: 14
                            anchors.verticalCenter: parent.verticalCenter
                            width: 24
                            height: 24
                            Image {
                                id: icon
                                anchors.fill: parent
                                source: row.item.iconUrl || ""
                                sourceSize: Qt.size(48, 48)
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                            }
                            SearchGlyph {
                                visible: icon.status !== Image.Ready && icon.status !== Image.Loading
                                anchors.centerIn: parent
                                width: 20
                                height: 20
                                color: Theme.colors.textSecondary
                                kind: root.signOf(row.modelData)
                            }
                            // An open window, not the app: a small window on its icon.
                            Rectangle {
                                visible: row.item.windowId !== undefined && icon.status === Image.Ready
                                x: 12
                                y: 13
                                width: 15
                                height: 12
                                radius: 3
                                color: Theme.colors.card
                                border.width: 1
                                border.color: Theme.colors.text
                                Rectangle { x: 1; y: 3; width: parent.width - 2; height: 1; color: Theme.colors.text }
                            }
                        }
                        Column {
                            id: words
                            anchors.left: picture.right
                            anchors.leftMargin: 12
                            anchors.right: actions.visible ? actions.left : time.visible ? time.left : parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            readonly property string typed: row.item.found || row.modelData.section === "web" ? "" : root.words
                            readonly property string bold: Rank.marked(row.item.title, typed)
                            Text {
                                width: parent.width
                                textFormat: Text.StyledText
                                text: words.bold
                                elide: Text.ElideRight
                                maximumLineCount: 1
                                color: Theme.colors.text
                                font.family: Theme.fonts.ui
                                font.pixelSize: root.px(14)
                            }
                            Text {
                                width: parent.width
                                visible: text !== ""
                                textFormat: Text.StyledText
                                // The app's name may be what matched, for a window.
                                text: Rank.marked(row.item.section === "remotes" ? [row.item.kind, row.item.subtitle].filter(t => t).join(" · ")
                                                                                 : row.item.subtitle || row.item.kind || "",
                                                  row.item.windowId !== undefined && words.bold.indexOf("<b>") < 0 ? words.typed : "")
                                elide: Text.ElideRight
                                maximumLineCount: 1
                                color: Theme.colors.textSecondary
                                font.family: Theme.fonts.ui
                                font.pixelSize: root.px(12)
                            }
                        }
                        Text {
                            id: time
                            visible: text !== "" && !actions.visible
                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.when(row.item.time || 0, false)
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(12)
                        }
                        // Under the actions: a click on one is not a click on the row.
                        MouseArea { // a11y: the row is the list's item with a press action, Enter runs it from the field and the list
                            anchors.fill: parent
                            onClicked: root.run(row.index)
                        }
                        HoverHandler {
                            onPointChanged: if (hovered) root.pointerAt(row.index, point.scenePosition)
                        }
                        // Beside the chosen one only.
                        Row {
                            id: actions
                            visible: row.chosen && root.currentActions.length > 0
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 6
                            Repeater {
                                model: row.chosen ? root.currentActions : []
                                AbstractButton {
                                    id: action
                                    required property var modelData
                                    required property int index
                                    readonly property bool on: root.actionIndex === index
                                    objectName: "action:" + modelData.id
                                    focusPolicy: Qt.NoFocus // the keyboard stays in the field
                                    width: 28
                                    height: 28
                                    Accessible.name: modelData.text
                                    ToolTip.visible: hovered || on
                                    ToolTip.delay: on ? 0 : 400
                                    ToolTip.text: modelData.text
                                    onClicked: root.runAction(modelData.id)
                                    background: Rectangle {
                                        radius: 6
                                        color: action.pressed ? root.chosen : Theme.colors.card
                                        border.width: action.on ? Theme.metrics.focusWidth : 1
                                        border.color: action.on ? Theme.colors.focus : action.hovered ? Theme.colors.accent : root.line
                                    }
                                    contentItem: Item {
                                        SearchGlyph { anchors.centerIn: parent; width: 16; height: 16; kind: action.modelData.glyph }
                                    }
                                }
                            }
                        }
                    }
                }

                // Nothing typed: what a first sign does.
                footer: Item {
                    width: list.width
                    height: visible ? signsColumn.implicitHeight + 24 : 0
                    visible: root.query === ""
                    Column {
                        id: signsColumn
                        x: 20
                        y: 16
                        width: parent.width - 40
                        spacing: 10
                        Text {
                            width: parent.width
                            text: qsTr("The first sign narrows it")
                            elide: Text.ElideRight
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(11)
                            font.weight: Font.DemiBold
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: 0.8
                        }
                        Flow {
                            width: parent.width
                            spacing: 28
                            Repeater {
                                model: [{ sign: "?", text: qsTr("files"), on: root.filesOn }, { sign: "=", text: qsTr("sums"), on: true },
                                        { sign: ">", text: qsTr("commands"), on: true }].filter(s => s.on)
                                AbstractButton {
                                    id: sign
                                    required property var modelData
                                    objectName: "sign:" + modelData.sign
                                    Accessible.name: modelData.sign + " " + modelData.text
                                    Keys.onReturnPressed: click()
                                    Keys.onEnterPressed: click()
                                    onClicked: {
                                        field.forceActiveFocus()
                                        field.text = modelData.sign
                                        field.cursorPosition = field.length
                                    }
                                    contentItem: Row {
                                        spacing: 8
                                        KeyCap { key: sign.modelData.sign }
                                        Text {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: sign.modelData.text
                                            color: Theme.colors.text
                                            font.family: Theme.fonts.ui
                                            font.pixelSize: root.px(13)
                                            font.underline: sign.hovered || sign.visualFocus
                                        }
                                    }
                                }
                            }
                        }
                        Text {
                            width: parent.width
                            text: qsTr("Without a sign it searches everything at once, and works out “12*7” anyway.")
                            wrapMode: Text.WordWrap
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(12)
                        }
                    }
                }

                // Nothing found, and why.
                Text {
                    objectName: "nothing"
                    visible: root.query !== "" && root.results.length === 0 && !root.filesPending
                    x: 20
                    y: 14
                    width: parent.width - 40
                    wrapMode: Text.WordWrap
                    text: root.mode === "files" && !root.filesOn ? qsTr("Files are turned off in Settings, Start & search.")
                        : root.mode === "files" && root.filesReady && root.files.indexState === "off"
                          ? qsTr("Windows' index does not answer, so files cannot be found now. The Windows Search service may be turned off.")
                        : root.mode && root.words === "" ? ""
                        : qsTr("No results")
                    color: Theme.colors.textSecondary
                    font.family: Theme.fonts.ui
                    font.pixelSize: root.px(13)
                }
            }

            // The preview: what Windows itself shows for the file.
            Line {
                visible: root.preview
                Layout.preferredWidth: 1
                Layout.fillHeight: true
            }
            Item {
                id: pane
                objectName: "preview"
                visible: root.preview
                Layout.preferredWidth: Math.min(240, card.width * 0.42)
                Layout.fillHeight: true
                clip: true
                readonly property var item: root.current ? root.current.item : null
                readonly property string pictureUrl: String(root.described.pictureUrl || "")
                Column {
                    x: 16
                    y: 16
                    width: parent.width - 32
                    spacing: 6
                    Item {
                        width: parent.width
                        // As tall as the picture is, never pushing the words out.
                        height: shot.status !== Image.Ready ? 96
                              : Math.max(32, Math.min(width * shot.implicitHeight / Math.max(1, shot.implicitWidth), pane.height - 170))
                        Image {
                            id: shot
                            anchors.fill: parent
                            source: pane.pictureUrl
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            cache: false
                        }
                        SearchGlyph {
                            visible: shot.status !== Image.Ready && sample.status !== Image.Ready && sample.status !== Image.Loading
                            anchors.centerIn: parent
                            width: 48
                            height: 48
                            color: Theme.colors.textSecondary
                            kind: root.signOf(root.current)
                        }
                        Image {
                            id: sample
                            visible: shot.status !== Image.Ready
                            anchors.centerIn: parent
                            width: 64
                            height: 64
                            source: pane.item ? pane.item.iconUrl || "" : ""
                            sourceSize: Qt.size(128, 128)
                            fillMode: Image.PreserveAspectFit
                        }
                    }
                    Text {
                        width: parent.width
                        topPadding: 6
                        text: pane.item ? pane.item.title : ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        color: Theme.colors.text
                        font.family: Theme.fonts.ui
                        font.pixelSize: root.px(14)
                        font.weight: Font.DemiBold
                    }
                    Repeater {
                        model: {
                            const d = root.described, item = pane.item
                            if (!item)
                                return []
                            if (!d.path)
                                return [item.subtitle || item.kind || ""]
                            const size = Number(d.size) >= 0 ? Qt.locale().formattedDataSize(Number(d.size), 1, Locale.DataSizeTraditionalFormat) : ""
                            return [[d.type, size].filter(t => t).join(" · "),
                                    d.time > 0 ? qsTr("changed %1").arg(root.when(Number(d.time), true)) : "", d.folder || ""]
                        }
                        Text {
                            required property string modelData
                            width: parent.width
                            visible: modelData !== ""
                            text: modelData
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(12)
                        }
                    }
                }
            }
        }

        Line { Layout.fillWidth: true }
        // What the keys do with the chosen one; what does not fit is left out.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(36, hints.implicitHeight + 12)
            clip: true
            Row {
                id: hints
                x: 20
                anchors.verticalCenter: parent.verticalCenter
                spacing: 16
                Repeater {
                    model: {
                        const out = []
                        const item = root.current ? root.current.item : null
                        if (item)
                            out.push({ key: "Enter", text: root.actionIndex >= 0 && root.currentActions[root.actionIndex]
                                                           ? root.currentActions[root.actionIndex].text : qsTr("open") })
                        if (item && root.actionIndex < 0 && root.canElevate(item))
                            out.push({ key: "Ctrl+Enter", text: qsTr("as administrator") })
                        if (item && item.file && !root.preview && root.actionIndex < 0)
                            out.push({ key: "→", text: qsTr("preview") })
                        if (root.currentActions.length > 0 && root.actionIndex < 0)
                            out.push({ key: "Tab", text: qsTr("actions beside it") })
                        if (out.length < 3)
                            out.push({ key: "Esc", text: root.actionIndex >= 0 || root.preview || root.query ? qsTr("back") : qsTr("close") })
                        return out
                    }
                    Row {
                        required property var modelData
                        spacing: 8
                        opacity: x + width <= card.width - 40 ? 1 : 0
                        KeyCap { key: parent.modelData.key }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: parent.modelData.text
                            color: Theme.colors.textSecondary
                            font.family: Theme.fonts.ui
                            font.pixelSize: root.px(12)
                        }
                    }
                }
            }
        }
    }
}
